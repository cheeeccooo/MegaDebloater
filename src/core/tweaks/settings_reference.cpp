#include "core/tweaks/settings_reference.h"

#include "platform/fileops.h"
#include "platform/strings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>

namespace md::tweaks {
namespace {

using json = nlohmann::json;
constexpr int kFormat = 1;

std::wstring wstr(const json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? to_wide(it->get<std::string>()) : std::wstring();
}

int order(DiffKind k)
{
    switch (k) {
    case DiffKind::ItemLost: return 0;
    case DiffKind::StartupOn: return 1;
    case DiffKind::ItemGained: return 2;
    case DiffKind::ItemValues: return 3;
    case DiffKind::StartupNew: return 4;
    case DiffKind::StartupOff: return 5;
    default: return 6;
    }
}

} // namespace

SettingsReference make_settings_reference(const Catalog& catalog, const std::map<std::wstring, ItemState>& states,
                                          const std::vector<StartupEntry>& startup, unsigned long build, unsigned long revision,
                                          const std::wstring& windows, const std::wstring& app_version, int64_t now)
{
    SettingsReference r;
    r.saved_at = now;
    r.app_version = app_version;
    r.windows = windows;
    r.build = build;
    r.revision = revision;
    for (const auto& it : catalog.items) {
        if (build && !it.valid_for(build))
            continue;
        const auto st = states.find(it.id);
        if (st == states.end())
            continue;
        RefItem ri;
        ri.id = it.id;
        ri.title = it.title;
        const Group* g = catalog.group(it.group);
        ri.group = g ? g->title : it.group;
        ri.readable = st->second.readable;
        ri.active = st->second.active;
        ri.partial = st->second.partial;
        for (size_t i = 0; i < it.steps.size(); ++i) {
            const auto& cur = i < st->second.current.size() ? st->second.current[i] : std::nullopt;
            ri.values.push_back({ describe_target(it.steps[i].op), cur ? describe_value(it.steps[i].op, *cur) : L"?" });
        }
        r.items.push_back(std::move(ri));
    }
    for (const auto& e : startup)
        r.startup.push_back({ e.id, e.display_name(), e.enabled });
    return r;
}

SettingsComparison compare_settings(const SettingsReference& ref, const SettingsReference& now)
{
    SettingsComparison c;
    c.windows_changed = ref.build != 0 && now.build != 0 && (ref.build != now.build || ref.revision != now.revision);
    c.windows_before = ref.windows;

    std::map<std::wstring, const RefItem*> current;
    for (const auto& it : now.items)
        current[it.id] = &it;
    for (const auto& before : ref.items) {
        const auto found = current.find(before.id);
        if (found == current.end() || !before.readable || !found->second->readable)
            continue;
        const RefItem& after = *found->second;
        ++c.compared;
        SettingsDifference d;
        d.id = after.id;
        d.title = after.title;
        d.group = after.group;
        if (before.values.size() == after.values.size())
            for (size_t i = 0; i < before.values.size(); ++i)
                if (before.values[i].value != after.values[i].value && before.values[i].value != L"?" && after.values[i].value != L"?")
                    d.values.push_back({ after.values[i].target, before.values[i].value, after.values[i].value });
        if (before.active && !after.active)
            d.kind = DiffKind::ItemLost;
        else if (!before.active && after.active)
            d.kind = DiffKind::ItemGained;
        else if (!d.values.empty())
            d.kind = DiffKind::ItemValues;
        else
            continue;
        c.differences.push_back(std::move(d));
    }

    std::map<std::wstring, const RefStartup*> was;
    for (const auto& e : ref.startup)
        was[e.id] = &e;
    std::set<std::wstring> seen;
    for (const auto& e : now.startup) {
        seen.insert(e.id);
        SettingsDifference d;
        d.id = e.id;
        d.title = e.name;
        d.enabled_now = e.enabled;
        const auto b = was.find(e.id);
        if (b == was.end()) {
            ++c.compared;
            d.kind = DiffKind::StartupNew;
        } else {
            ++c.compared;
            if (b->second->enabled == e.enabled)
                continue;
            d.kind = e.enabled ? DiffKind::StartupOn : DiffKind::StartupOff;
        }
        c.differences.push_back(std::move(d));
    }
    for (const auto& e : ref.startup)
        if (!seen.count(e.id)) {
            SettingsDifference d;
            d.kind = DiffKind::StartupGone;
            d.id = e.id;
            d.title = e.name;
            c.differences.push_back(std::move(d));
        }
    std::stable_sort(c.differences.begin(), c.differences.end(),
                     [](const SettingsDifference& a, const SettingsDifference& b) { return order(a.kind) < order(b.kind); });
    return c;
}

std::map<std::wstring, bool> items_to_restore(const SettingsComparison& c)
{
    std::map<std::wstring, bool> out;
    for (const auto& d : c.differences)
        if (d.kind == DiffKind::ItemLost)
            out[d.id] = true;
        else if (d.kind == DiffKind::ItemGained)
            out[d.id] = false;
    return out;
}

std::map<std::wstring, bool> startup_to_restore(const SettingsComparison& c)
{
    std::map<std::wstring, bool> out;
    for (const auto& d : c.differences)
        if (d.kind == DiffKind::StartupOn)
            out[d.id] = false;
        else if (d.kind == DiffKind::StartupOff)
            out[d.id] = true;
    return out;
}

std::string settings_reference_to_json(const SettingsReference& r)
{
    json j;
    j["format"] = kFormat;
    j["saved_at"] = r.saved_at;
    j["app_version"] = to_utf8(r.app_version);
    j["windows"] = { { "text", to_utf8(r.windows) }, { "build", r.build }, { "revision", r.revision } };
    json items = json::array();
    for (const auto& it : r.items) {
        json values = json::array();
        for (const auto& v : it.values)
            values.push_back({ { "target", to_utf8(v.target) }, { "value", to_utf8(v.value) } });
        items.push_back({ { "id", to_utf8(it.id) },
                          { "title", to_utf8(it.title) },
                          { "group", to_utf8(it.group) },
                          { "readable", it.readable },
                          { "active", it.active },
                          { "partial", it.partial },
                          { "values", std::move(values) } });
    }
    j["items"] = std::move(items);
    json startup = json::array();
    for (const auto& e : r.startup)
        startup.push_back({ { "id", to_utf8(e.id) }, { "name", to_utf8(e.name) }, { "enabled", e.enabled } });
    j["startup"] = std::move(startup);
    return j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

std::optional<SettingsReference> settings_reference_from_json(const std::string& text, std::wstring* error)
{
    auto fail = [&](const std::wstring& why) -> std::optional<SettingsReference> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("format", 0) != kFormat || !j.contains("items") || !j["items"].is_array())
        return fail(L"non è un riferimento delle impostazioni di MegaDebloater");
    SettingsReference r;
    r.saved_at = j.value("saved_at", int64_t{ 0 });
    r.app_version = wstr(j, "app_version");
    if (const auto w = j.find("windows"); w != j.end() && w->is_object()) {
        r.windows = wstr(*w, "text");
        r.build = w->value("build", 0ul);
        r.revision = w->value("revision", 0ul);
    }
    for (const auto& o : j["items"]) {
        if (!o.is_object() || wstr(o, "id").empty())
            return fail(L"voce non valida nel riferimento");
        RefItem it;
        it.id = wstr(o, "id");
        it.title = wstr(o, "title");
        it.group = wstr(o, "group");
        it.readable = o.value("readable", false);
        it.active = o.value("active", false);
        it.partial = o.value("partial", false);
        if (const auto v = o.find("values"); v != o.end() && v->is_array())
            for (const auto& x : *v)
                if (x.is_object())
                    it.values.push_back({ wstr(x, "target"), wstr(x, "value") });
        r.items.push_back(std::move(it));
    }
    if (const auto s = j.find("startup"); s != j.end() && s->is_array())
        for (const auto& o : *s)
            if (o.is_object() && !wstr(o, "id").empty())
                r.startup.push_back({ wstr(o, "id"), wstr(o, "name"), o.value("enabled", false) });
    return r;
}

std::optional<SettingsReference> load_settings_reference(const std::filesystem::path& file, std::wstring* error)
{
    std::string text;
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        if (error)
            error->clear();
        return std::nullopt;
    }
    if (!read_file_bytes(file, text, error))
        return std::nullopt;
    return settings_reference_from_json(text, error);
}

bool save_settings_reference(const std::filesystem::path& file, const SettingsReference& r, std::wstring* error)
{
    return write_file_atomically(file, settings_reference_to_json(r), error);
}

} // namespace md::tweaks
