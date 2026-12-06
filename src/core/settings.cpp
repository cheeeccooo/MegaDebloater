#include "core/settings.h"

#include "platform/fileops.h"
#include "platform/strings.h"

#include <nlohmann/json.hpp>

namespace md {

using json = nlohmann::json;

std::string settings_to_json(const Settings& s)
{
    json j;
    j["format"] = "MegaDebloater settings";
    j["version"] = 1;
    json excluded = json::array();
    for (const auto& p : s.excluded_paths)
        excluded.push_back(to_utf8(p.wstring()));
    j["cleanup"] = { { "excluded_paths", std::move(excluded) } };
    if (!s.cleanup_defaults.empty()) {
        json defaults = json::object();
        for (const auto& [id, on] : s.cleanup_defaults)
            defaults[id] = on;
        j["cleanup"]["defaults"] = std::move(defaults);
    }
    if (!s.blocked_senders.empty()) {
        json blocked = json::array();
        for (const auto& b : s.blocked_senders)
            blocked.push_back({ { "account", b.account }, { "email", b.email } });
        j["mail"] = { { "blocked", std::move(blocked) } };
    }
    if (!s.health_resolved.empty()) {
        json resolved = json::object();
        for (const auto& [id, t] : s.health_resolved)
            resolved[to_utf8(id)] = t;
        j["health"] = { { "resolved", std::move(resolved) } };
    }
    return j.dump(2, ' ', false, json::error_handler_t::replace);
}

std::optional<Settings> settings_from_json(const std::string& text)
{
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("format", "") != "MegaDebloater settings")
        return std::nullopt;
    Settings s;
    if (const auto cleanup = j.find("cleanup"); cleanup != j.end() && cleanup->is_object()) {
        const auto excluded = cleanup->find("excluded_paths");
        if (excluded != cleanup->end()) {
            if (!excluded->is_array())
                return std::nullopt;
            for (const auto& p : *excluded) {
                // A path that cannot be read would silently stop protecting a folder: the whole file is invalid.
                if (!p.is_string())
                    return std::nullopt;
                const std::filesystem::path path = to_wide(p.get<std::string>());
                if (!path.is_absolute())
                    return std::nullopt;
                s.excluded_paths.push_back(path);
            }
        }
        if (const auto defaults = cleanup->find("defaults"); defaults != cleanup->end() && defaults->is_object())
            for (const auto& [id, on] : defaults->items())
                if (on.is_boolean())
                    s.cleanup_defaults[id] = on.get<bool>();
    }
    if (const auto health = j.find("health"); health != j.end() && health->is_object())
        if (const auto resolved = health->find("resolved"); resolved != health->end() && resolved->is_object())
            for (const auto& [id, t] : resolved->items())
                if (t.is_number_integer())
                    s.health_resolved[to_wide(id)] = t.get<int64_t>();
    if (const auto mail = j.find("mail"); mail != j.end() && mail->is_object())
        if (const auto blocked = mail->find("blocked"); blocked != mail->end() && blocked->is_array())
            for (const auto& b : *blocked)
                if (b.is_object() && b.value("account", "") != "" && b.value("email", "") != "")
                    s.blocked_senders.push_back({ b.value("account", ""), b.value("email", "") });
    return s;
}

SettingsLoad load_settings(const std::filesystem::path& file, Settings& out, std::wstring* error)
{
    out = Settings{};
    std::error_code ec;
    if (!std::filesystem::exists(file, ec) && !ec)
        return SettingsLoad::Missing;
    std::string text;
    std::wstring read_error;
    if (!read_file_bytes(file, text, &read_error)) {
        if (error)
            *error = L"Non riesco a leggere " + file.wstring() + L": " + read_error;
        return SettingsLoad::Invalid;
    }
    auto s = settings_from_json(text);
    if (!s) {
        if (error)
            *error = L"Il file " + file.wstring() + L" non è valido.";
        return SettingsLoad::Invalid;
    }
    out = std::move(*s);
    return SettingsLoad::Ok;
}

bool save_settings(const std::filesystem::path& file, const Settings& s, std::wstring* error)
{
    return write_file_atomically(file, settings_to_json(s), error);
}

bool add_excluded_path(Settings& s, const std::filesystem::path& path)
{
    for (const auto& p : s.excluded_paths)
        if (path_within(path, p))
            return false;
    s.excluded_paths.push_back(path);
    return true;
}

} // namespace md
