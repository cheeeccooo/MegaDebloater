#include "core/mail/guide.h"

#include "platform/fileops.h"
#include "platform/http.h"
#include "platform/strings.h"

#include <windows.h>

#include <nlohmann/json.hpp>

namespace md::mail {
namespace {

using json = nlohmann::json;

std::wstring wstr(const json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? to_wide(it->get<std::string>()) : std::wstring();
}

std::vector<std::wstring> lines(const json& j, const char* key)
{
    std::vector<std::wstring> out;
    if (const auto it = j.find(key); it != j.end() && it->is_array())
        for (const auto& x : *it)
            if (x.is_string())
                out.push_back(to_wide(x.get<std::string>()));
    return out;
}

std::optional<GuideLink> link_of(const json& j)
{
    if (!j.is_object())
        return std::nullopt;
    GuideLink l{ wstr(j, "label"), wstr(j, "url") };
    // Only Google's own pages over https: a modified file cannot send the user elsewhere.
    const auto p = parse_url(l.url);
    if (l.label.empty() || !p || p->scheme != L"https" || !p->host.ends_with(L".google.com"))
        return std::nullopt;
    return l;
}

} // namespace

std::optional<Guide> parse_guide(const std::string& text, std::wstring* error)
{
    auto fail = [&](const wchar_t* why) -> std::optional<Guide> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    const json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object())
        return fail(L"non è un JSON valido");
    const json& g = root.contains("mail_guide") ? root["mail_guide"] : root;
    if (!g.is_object() || !g.contains("steps") || !g["steps"].is_array())
        return fail(L"manca l'elenco dei passi");
    Guide guide;
    guide.intro = wstr(g, "intro");
    bool has_connect = false;
    for (const auto& s : g["steps"]) {
        if (!s.is_object())
            return fail(L"un passo non è valido");
        GuideStep step;
        step.id = s.value("id", std::string());
        const std::string kind = s.value("kind", std::string("manual"));
        if (kind == "connect") {
            step.kind = GuideStepKind::Connect;
            has_connect = true;
        } else if (kind != "manual")
            return fail(L"un passo ha un tipo sconosciuto");
        step.title = wstr(s, "title");
        step.text = lines(s, "text");
        if (const auto links = s.find("links"); links != s.end() && links->is_array())
            for (const auto& l : *links) {
                auto link = link_of(l);
                if (!link)
                    return fail(L"un link non è una pagina https di Google");
                step.links.push_back(std::move(*link));
            }
        if (step.id.empty() || step.title.empty())
            return fail(L"un passo non ha id o titolo");
        guide.steps.push_back(std::move(step));
    }
    if (!has_connect)
        return fail(L"manca il passo per collegare la casella");
    return guide;
}

std::string embedded_catalog()
{
    HRSRC res = FindResourceW(nullptr, L"CATALOG", MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!res)
        return {};
    HGLOBAL data = LoadResource(nullptr, res);
    const DWORD size = SizeofResource(nullptr, res);
    const void* bytes = data ? LockResource(data) : nullptr;
    if (!bytes || size == 0)
        return {};
    return std::string(static_cast<const char*>(bytes), size);
}

std::optional<Guide> load_guide(const std::filesystem::path& data_root, std::wstring* note)
{
    const std::filesystem::path override_file = data_root / kGuideOverrideFile;
    std::error_code ec;
    if (!data_root.empty() && std::filesystem::exists(override_file, ec)) {
        std::string text;
        std::wstring why;
        if (read_file_bytes(override_file, text, &why)) {
            if (auto g = parse_guide(text, &why)) {
                g->source = override_file.wstring();
                return g;
            }
        }
        if (note)
            *note = L"Il file " + override_file.wstring() + L" è stato ignorato (" + why + L"): uso la guida incorporata.";
    }
    auto g = parse_guide(embedded_catalog());
    if (g)
        g->source = L"incorporata";
    return g;
}

} // namespace md::mail
