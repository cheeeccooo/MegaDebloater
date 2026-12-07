#include "core/history.h"

#include "platform/fileops.h"
#include "platform/strings.h"

#include <windows.h>

#include <nlohmann/json.hpp>

#include <format>

namespace md {
namespace {

using json = nlohmann::json;

std::wstring wstr(const json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? to_wide(it->get<std::string>()) : std::wstring();
}

uint64_t u64(const json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_number_unsigned() ? it->get<uint64_t>() : 0;
}

} // namespace

std::string history_to_json(const std::vector<HistoryEntry>& entries)
{
    json list = json::array();
    for (const auto& e : entries) {
        json items = json::array();
        for (const auto& i : e.items)
            items.push_back({ { "title", to_utf8(i.title) },
                              { "detail", to_utf8(i.detail) },
                              { "freed_bytes", i.freed_bytes },
                              { "ok", i.ok } });
        list.push_back({ { "time", e.time },
                         { "section", to_utf8(e.section) },
                         { "title", to_utf8(e.title) },
                         { "summary", to_utf8(e.summary) },
                         { "freed_bytes", e.freed_bytes },
                         { "skipped_files", e.skipped_files },
                         { "free_before", e.free_before },
                         { "free_after", e.free_after },
                         { "items", std::move(items) } });
    }
    json j;
    j["format"] = "MegaDebloater history";
    j["version"] = 1;
    j["entries"] = std::move(list);
    return j.dump(2, ' ', false, json::error_handler_t::replace);
}

std::optional<std::vector<HistoryEntry>> history_from_json(const std::string& text)
{
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("format", "") != "MegaDebloater history")
        return std::nullopt;
    std::vector<HistoryEntry> out;
    const auto list = j.find("entries");
    if (list == j.end() || !list->is_array())
        return out;
    for (const auto& e : *list) {
        if (!e.is_object())
            continue;
        HistoryEntry h;
        h.time = e.value("time", int64_t{ 0 });
        h.section = wstr(e, "section");
        h.title = wstr(e, "title");
        h.summary = wstr(e, "summary");
        h.freed_bytes = u64(e, "freed_bytes");
        h.skipped_files = u64(e, "skipped_files");
        h.free_before = u64(e, "free_before");
        h.free_after = u64(e, "free_after");
        if (const auto items = e.find("items"); items != e.end() && items->is_array())
            for (const auto& i : *items)
                if (i.is_object())
                    h.items.push_back({ wstr(i, "title"), wstr(i, "detail"), u64(i, "freed_bytes"), i.value("ok", true) });
        out.push_back(std::move(h));
    }
    return out;
}

bool load_history(const std::filesystem::path& file, std::vector<HistoryEntry>& out, std::wstring* error)
{
    out.clear();
    std::error_code ec;
    if (!std::filesystem::exists(file, ec) && !ec)
        return true;
    std::string text;
    std::wstring read_error;
    if (!read_file_bytes(file, text, &read_error)) {
        if (error)
            *error = L"Non riesco a leggere " + file.wstring() + L": " + read_error;
        return false;
    }
    auto entries = history_from_json(text);
    if (!entries) {
        if (error)
            *error = L"Il file " + file.wstring() + L" non è valido.";
        return false;
    }
    out = std::move(*entries);
    return true;
}

bool append_history(const std::filesystem::path& file, const HistoryEntry& entry, std::wstring* error, std::wstring* note)
{
    std::vector<HistoryEntry> entries;
    std::wstring load_error;
    if (!load_history(file, entries, &load_error)) {
        SYSTEMTIME t{};
        GetLocalTime(&t);
        const std::filesystem::path aside =
            file.parent_path() / std::format(L"history.illeggibile-{:04}{:02}{:02}-{:02}{:02}{:02}.json", t.wYear, t.wMonth, t.wDay,
                                             t.wHour, t.wMinute, t.wSecond);
        if (!MoveFileExW(file.c_str(), aside.c_str(), MOVEFILE_WRITE_THROUGH)) {
            if (error)
                *error = load_error + L" Non riesco nemmeno a metterlo da parte: " + win32_error_text(GetLastError());
            return false;
        }
        if (note)
            *note = load_error + L" Messo da parte come " + aside.filename().wstring() + L".";
        entries.clear();
    }
    entries.push_back(entry);
    return write_file_atomically(file, history_to_json(entries), error);
}

const HistoryEntry* last_entry(const std::vector<HistoryEntry>& entries, std::initializer_list<std::wstring_view> sections)
{
    for (auto it = entries.rbegin(); it != entries.rend(); ++it)
        for (const auto s : sections)
            if (it->section == s)
                return &*it;
    return nullptr;
}

} // namespace md
