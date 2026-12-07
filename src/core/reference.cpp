#include "core/reference.h"

#include "platform/strings.h"

#include <windows.h>

#include <nlohmann/json.hpp>
#include <wil/resource.h>

#include <cwctype>
#include <fstream>
#include <map>
#include <sstream>

namespace md {
namespace {

using nlohmann::json;

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring wstr(const json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? to_wide(it->get<std::string>()) : std::wstring();
}

// Items whose disappearance is a difference: hardware that should still be there.
bool is_hardware(const std::wstring& id)
{
    return id.rfind(L"gpu:", 0) == 0 || id.rfind(L"disk:", 0) == 0 || id.rfind(L"display:", 0) == 0 ||
           id.rfind(L"ram.module:", 0) == 0;
}

} // namespace

Reference make_reference(const SystemSnapshot& s, const std::vector<CheckGroup>& setup)
{
    Reference r;
    r.saved_at = s.taken_at;
    r.app_version = s.app_version;
    r.machine_id = s.machine_id;
    r.manufacturer = s.manufacturer;
    r.model = s.model;
    r.board = s.board_manufacturer + L" " + s.board_model;
    r.computer_name = s.windows.computer_name;
    for (const auto& g : setup)
        for (const auto& i : g.items)
            if (!i.reference.empty())
                r.items.push_back({ i.id, g.title, i.title, i.reference });
    return r;
}

std::string reference_to_json(const Reference& r)
{
    json j;
    j["format"] = "MegaDebloater reference";
    j["version"] = 1;
    j["saved_at"] = r.saved_at;
    j["app_version"] = to_utf8(r.app_version);
    j["pc"] = { { "machine_id", to_utf8(r.machine_id) },
                { "manufacturer", to_utf8(r.manufacturer) },
                { "model", to_utf8(r.model) },
                { "board", to_utf8(r.board) },
                { "computer_name", to_utf8(r.computer_name) } };
    json items = json::array();
    for (const auto& i : r.items)
        items.push_back({ { "id", to_utf8(i.id) }, { "group", to_utf8(i.group) }, { "title", to_utf8(i.title) }, { "value", to_utf8(i.value) } });
    j["items"] = std::move(items);
    return j.dump(2, ' ', false, json::error_handler_t::replace);
}

std::optional<Reference> reference_from_json(const std::string& text)
{
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("format", "") != "MegaDebloater reference")
        return std::nullopt;
    Reference r;
    r.saved_at = j.value("saved_at", int64_t{ 0 });
    r.app_version = wstr(j, "app_version");
    if (const auto pc = j.find("pc"); pc != j.end() && pc->is_object()) {
        r.machine_id = wstr(*pc, "machine_id");
        r.manufacturer = wstr(*pc, "manufacturer");
        r.model = wstr(*pc, "model");
        r.board = wstr(*pc, "board");
        r.computer_name = wstr(*pc, "computer_name");
    }
    if (const auto items = j.find("items"); items != j.end() && items->is_array()) {
        for (const auto& i : *items) {
            if (!i.is_object())
                continue;
            ReferenceItem it{ wstr(i, "id"), wstr(i, "group"), wstr(i, "title"), wstr(i, "value") };
            if (!it.id.empty())
                r.items.push_back(std::move(it));
        }
    }
    return r;
}

bool is_same_pc(const Reference& r, const SystemSnapshot& s)
{
    // Placeholder UUIDs (all zeros or all F) do not identify anything.
    auto usable = [](const std::wstring& id) {
        const std::wstring l = lower(id);
        return !l.empty() && l != L"00000000-0000-0000-0000-000000000000" && l != L"ffffffff-ffff-ffff-ffff-ffffffffffff" &&
               l != L"03000200-0400-0500-0006-000700080009";
    };
    if (usable(r.machine_id) && usable(s.machine_id))
        return lower(r.machine_id) == lower(s.machine_id);
    return lower(r.board) == lower(s.board_manufacturer + L" " + s.board_model) && lower(r.model) == lower(s.model);
}

ReferenceComparison compare_reference(const Reference& r, const SystemSnapshot& s, const std::vector<CheckGroup>& setup)
{
    ReferenceComparison c;
    c.same_pc = is_same_pc(r, s);
    std::map<std::wstring, const CheckItem*> now;
    std::map<std::wstring, std::wstring> group_of;
    for (const auto& g : setup)
        for (const auto& i : g.items) {
            now[i.id] = &i;
            group_of[i.id] = g.title;
        }
    for (const auto& saved : r.items) {
        const auto it = now.find(saved.id);
        if (it == now.end()) {
            if (is_hardware(saved.id))
                c.differences.push_back({ saved.group, saved.title, saved.value, L"" });
            continue;
        }
        const CheckItem& cur = *it->second;
        if (cur.reference.empty())
            continue; // not readable now
        ++c.compared;
        if (cur.reference != saved.value)
            c.differences.push_back({ group_of[saved.id], cur.title, saved.value, cur.reference });
    }
    // New hardware is worth a line too.
    std::map<std::wstring, bool> saved_ids;
    for (const auto& i : r.items)
        saved_ids[i.id] = true;
    for (const auto& g : setup)
        for (const auto& i : g.items)
            if (!i.reference.empty() && is_hardware(i.id) && !saved_ids.count(i.id) && i.id.ends_with(L".model"))
                c.differences.push_back({ g.title, i.title, L"", i.reference });
    return c;
}

std::optional<Reference> load_reference(const std::filesystem::path& file, std::wstring* error)
{
    std::error_code ec;
    if (!std::filesystem::exists(file, ec))
        return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        if (error)
            *error = L"Non riesco ad aprire " + file.wstring();
        return std::nullopt;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    auto r = reference_from_json(ss.str());
    if (!r && error)
        *error = L"Il file " + file.wstring() + L" non è un riferimento valido.";
    return r;
}

bool save_reference(const std::filesystem::path& file, const Reference& r, std::wstring* error)
{
    const std::string text = reference_to_json(r);
    const std::filesystem::path tmp = file.wstring() + L".tmp";
    {
        wil::unique_hfile h(CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h) {
            if (error)
                *error = win32_error_text(GetLastError());
            return false;
        }
        DWORD written = 0;
        if (!WriteFile(h.get(), text.data(), static_cast<DWORD>(text.size()), &written, nullptr) || written != text.size() ||
            !FlushFileBuffers(h.get())) {
            if (error)
                *error = win32_error_text(GetLastError());
            return false;
        }
    }
    if (!MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        if (error)
            *error = win32_error_text(GetLastError());
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

} // namespace md
