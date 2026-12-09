#include "core/monitor.h"

#include "core/format.h"
#include "core/mail/guide.h"
#include "core/tweaks/catalog.h"
#include "platform/strings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cwctype>
#include <format>

namespace md::monitor {
namespace {

using json = nlohmann::json;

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

bool starts_with(const std::wstring& s, const std::wstring& prefix)
{
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

// ---------------------------------------------------------------- what is never to be stopped
// Fixed here on purpose: the catalog and Claude can add explanations, never take a process off.

constexpr const wchar_t* kEssentialExes[] = {
    L"system", L"registry", L"system idle process", L"memory compression", L"secure system", L"smss.exe", L"csrss.exe", L"wininit.exe",
    L"winlogon.exe", L"services.exe", L"lsass.exe", L"lsaiso.exe", L"fontdrvhost.exe", L"dwm.exe", L"explorer.exe", L"sihost.exe",
    L"ctfmon.exe", L"audiodg.exe", L"msmpeng.exe", L"nissrv.exe", L"mpdefendercoreservice.exe", L"securityhealthservice.exe",
    L"smartscreen.exe", L"sgrmbroker.exe", L"trustedinstaller.exe", L"tiworker.exe", L"mousocoreworker.exe", L"usocoreworker.exe",
    L"conhost.exe", L"taskhostw.exe", L"runtimebroker.exe", L"startmenuexperiencehost.exe", L"shellexperiencehost.exe", L"shellhost.exe",
    L"searchhost.exe", L"textinputhost.exe", L"lockapp.exe", L"logonui.exe", L"userinit.exe", L"consent.exe", L"wudfhost.exe",
    L"dllhost.exe", L"wmiprvse.exe", L"dashost.exe", L"unsecapp.exe", L"applicationframehost.exe", L"systemsettingsbroker.exe",
    L"svchost.exe",
};

constexpr const wchar_t* kEssentialServices[] = {
    // Security and Windows Update (plan, 7.2).
    L"windefend", L"wdnissvc", L"mpssvc", L"bfe", L"securityhealthservice", L"wscsvc", L"sense", L"webthreatdefsvc", L"webthreatdefusersvc_*",
    L"mdcoresvc", L"sgrmbroker", L"wuauserv", L"usosvc", L"waasmedicsvc", L"bits", L"trustedinstaller",
    // The core of Windows.
    L"rpcss", L"dcomlaunch", L"rpceptmapper", L"lsm", L"brokerinfrastructure", L"systemeventsbroker", L"power", L"plugplay", L"schedule",
    L"eventlog", L"profsvc", L"usermanager", L"coremessagingregistrar", L"staterepository", L"appxsvc", L"clipsvc", L"gpsvc", L"winmgmt",
    L"cryptsvc", L"keyiso", L"samss", L"vaultsvc", L"appinfo", L"timebrokersvc", L"tokenbroker", L"camsvc", L"eventsystem", L"sens",
    L"dispbrokerdesktopsvc", L"themes", L"fontcache", L"audiosrv", L"audioendpointbuilder", L"dhcp", L"dnscache", L"nsi", L"nlasvc",
    L"netprofm", L"wcmsvc", L"wlansvc", L"lanmanworkstation", L"hidserv", L"textinputmanagementservice", L"deviceinstall", L"dsmsvc",
    L"msiserver", L"sppsvc", L"storsvc", L"shellhwdetection", L"winhttpautoproxysvc", L"cdpusersvc_*", L"wpnuserservice_*", L"wpnservice",
    L"cbdhsvc_*", L"udkusersvc_*", L"ngcsvc", L"ngcctnrsvc", L"licensemanager", L"installservice", L"netman", L"efs",
};

// Hosts that run anything: their tasks are not «what starts» a program.
constexpr const wchar_t* kGenericHosts[] = { L"rundll32.exe", L"svchost.exe", L"taskhostw.exe", L"dllhost.exe", L"cmd.exe",
                                             L"powershell.exe", L"pwsh.exe", L"conhost.exe", L"wscript.exe", L"cscript.exe", L"msiexec.exe" };

template <size_t N>
bool in_list(const wchar_t* const (&list)[N], const std::wstring& name)
{
    for (const wchar_t* p : list)
        if (name_matches(p, name))
            return true;
    return false;
}

bool essential_service(const std::wstring& name_lower)
{
    return in_list(kEssentialServices, name_lower);
}

// Where the essential programs live: Windows, and Defender's own folders on the system drive.
bool in_windows_places(const std::wstring& path_lower, const std::wstring& windir)
{
    if (windir.empty())
        return true;  // cannot tell
    if (starts_with(path_lower, windir + L"\\"))
        return true;
    const std::wstring drive = windir.substr(0, 2);  // "c:"
    return starts_with(path_lower, drive + L"\\programdata\\microsoft\\windows defender\\") ||
           starts_with(path_lower, drive + L"\\program files\\windows defender\\");
}

// Per-user copy of a service: "CDPUserSvc_4f2a1": Servizi cannot change it.
bool per_user_service(const std::wstring& name)
{
    const size_t u = name.rfind(L'_');
    if (u == std::wstring::npos || u + 1 >= name.size() || name.size() - u - 1 > 8)
        return false;
    return std::all_of(name.begin() + static_cast<long>(u) + 1, name.end(), [](wchar_t c) { return std::iswxdigit(c) != 0; });
}

std::wstring start_text(const std::wstring& start)
{
    if (start == L"auto")
        return L"Automatico";
    if (start == L"delayed-auto")
        return L"Automatico (avvio ritardato)";
    if (start == L"manual")
        return L"Manuale";
    if (start == L"disabled")
        return L"Disabilitato";
    if (start == L"boot" || start == L"system")
        return L"Avvio del sistema";
    return start;
}

std::wstring cell(std::wstring s)
{
    for (auto& c : s)
        if (c == L'|' || c == L'\n' || c == L'\r')
            c = L' ';
    return s;
}

} // namespace

// ---------------------------------------------------------------- kinds and knowledge

const wchar_t* kind_text(Kind k)
{
    switch (k) {
    case Kind::Essential: return L"Essenziale";
    case Kind::Windows: return L"Di Windows o di un driver";
    case Kind::Optional: return L"Facoltativo";
    case Kind::Bloat: return L"Consigliato fermarlo";
    default: return L"Da valutare";
    }
}

const char* kind_slug(Kind k)
{
    switch (k) {
    case Kind::Essential: return "essential";
    case Kind::Windows: return "windows";
    case Kind::Optional: return "optional";
    case Kind::Bloat: return "bloat";
    default: return "unknown";
    }
}

std::optional<Kind> kind_from_slug(const std::string& slug)
{
    for (Kind k : { Kind::Essential, Kind::Windows, Kind::Optional, Kind::Bloat, Kind::Unknown })
        if (slug == kind_slug(k))
            return k;
    return std::nullopt;
}

bool system_app_path(const std::wstring& path, const std::wstring& windir_lower)
{
    return !windir_lower.empty() && starts_with(lower(path), windir_lower + L"\\");
}

bool name_matches(const std::wstring& pattern, const std::wstring& name)
{
    if (!pattern.empty() && pattern.back() == L'*')
        return starts_with(name, pattern.substr(0, pattern.size() - 1));
    return pattern == name;
}

const Known* Knowledge::find(const std::wstring& id) const
{
    for (const auto& e : entries)
        if (e.id == id)
            return &e;
    return nullptr;
}

const Known* Knowledge::by_exe(const std::wstring& exe_name) const
{
    const std::wstring n = lower(exe_name);
    for (const auto& e : entries)
        for (const auto& p : e.exes)
            if (name_matches(p, n))
                return &e;
    return nullptr;
}

const Known* Knowledge::by_service(const std::wstring& service) const
{
    const std::wstring n = lower(service);
    for (const auto& e : entries)
        for (const auto& p : e.services)
            if (name_matches(p, n))
                return &e;
    return nullptr;
}

const Known* Knowledge::by_package(const std::wstring& family) const
{
    const std::wstring n = lower(family);
    for (const auto& e : entries)
        for (const auto& p : e.packages)
            if (name_matches(p, n))
                return &e;
    return nullptr;
}

const Known* Knowledge::by_path(const std::wstring& path) const
{
    const std::wstring n = lower(path);
    for (const auto& e : entries)
        for (const auto& p : e.paths)
            if (n.find(p) != std::wstring::npos)
                return &e;
    return nullptr;
}

std::optional<Knowledge> parse_knowledge(const std::string& catalog_json, const std::set<std::wstring>& catalog_items, std::wstring* error)
{
    auto fail = [&](const std::wstring& why) -> std::optional<Knowledge> {
        if (error)
            *error = L"base di conoscenza del Monitor: " + why;
        return std::nullopt;
    };
    const json root = json::parse(catalog_json, nullptr, false);
    if (root.is_discarded() || !root.is_object())
        return fail(L"il catalogo non è un JSON valido");
    const auto m = root.find("monitor");
    if (m == root.end() || !m->is_object() || !m->contains("entries") || !(*m)["entries"].is_array())
        return fail(L"manca «monitor.entries»");
    Knowledge kb;
    std::set<std::wstring> ids;
    for (const auto& o : (*m)["entries"]) {
        if (!o.is_object())
            return fail(L"una voce non è un oggetto");
        Known k;
        k.id = wstr(o, "id");
        k.title = wstr(o, "title");
        k.explanation = wstr(o, "explanation");
        k.advice = wstr(o, "advice");
        k.manual = wstr(o, "manual");
        k.catalog_item = wstr(o, "catalogItem");
        k.service_start = wstr(o, "serviceStart");
        k.helper = o.value("helper", false);
        if (k.id.empty() || k.title.empty() || k.explanation.empty())
            return fail(L"voce senza id, titolo o spiegazione");
        if (!ids.insert(k.id).second)
            return fail(L"id ripetuto: " + k.id);
        const auto kind = kind_from_slug(o.value("kind", std::string()));
        if (!kind)
            return fail(L"tipo non valido in " + k.id);
        k.kind = *kind;
        if (!k.service_start.empty() && k.service_start != L"disabled" && k.service_start != L"manual")
            return fail(L"«serviceStart» non valido in " + k.id);
        for (auto [key, list] : { std::pair{ "exes", &k.exes }, std::pair{ "services", &k.services }, std::pair{ "packages", &k.packages },
                                  std::pair{ "paths", &k.paths }, std::pair{ "tasks", &k.tasks } }) {
            const auto a = o.find(key);
            if (a == o.end())
                continue;
            if (!a->is_array())
                return fail(L"«" + to_wide(key) + L"» non è un elenco in " + k.id);
            for (const auto& s : *a) {
                if (!s.is_string() || s.get<std::string>().empty())
                    return fail(L"nome vuoto in " + k.id);
                const std::wstring w = to_wide(s.get<std::string>());
                // Task paths keep their case: the Task Scheduler shows them as they are.
                list->push_back(std::string_view(key) == "tasks" ? w : lower(w));
            }
        }
        for (const auto& t : k.tasks)
            if (t.empty() || t.front() != L'\\')
                return fail(L"percorso di attività non valido in " + k.id);
        if (k.exes.empty() && k.services.empty() && k.packages.empty() && k.paths.empty())
            return fail(L"la voce " + k.id + L" non riconosce niente");
        if (!k.catalog_item.empty() && !catalog_items.empty() && !catalog_items.count(k.catalog_item))
            return fail(L"la voce " + k.id + L" rimanda a una voce del Debloat che non c'è: " + k.catalog_item);
        kb.entries.push_back(std::move(k));
    }
    return kb;
}

std::optional<Knowledge> load_knowledge(std::wstring* error)
{
    const std::string text = mail::embedded_catalog();
    if (text.empty()) {
        if (error)
            *error = L"il catalogo incorporato non si trova";
        return std::nullopt;
    }
    std::set<std::wstring> ids;
    if (const auto catalog = tweaks::parse_catalog(text))
        for (const auto& it : catalog->items)
            ids.insert(it.id);
    return parse_knowledge(text, ids, error);
}

std::wstring display_path(const std::wstring& path, const std::wstring& profile_lower)
{
    if (!profile_lower.empty() && path.size() >= profile_lower.size() && lower(path.substr(0, profile_lower.size())) == profile_lower &&
        (path.size() == profile_lower.size() || path[profile_lower.size()] == L'\\'))
        return L"%USERPROFILE%" + path.substr(profile_lower.size());
    return path;
}

// ---------------------------------------------------------------- groups

namespace {

struct Classified {
    Kind kind = Kind::Unknown;
    const Known* known = nullptr;
    std::wstring reason;
    bool suspicious = false;
};

Classified classify(const Process& p, const std::vector<const Service*>& services, const Context& ctx)
{
    Classified c;
    const Knowledge* kb = ctx.kb;
    const std::wstring name = lower(p.name);
    std::wstring path = lower(p.path);
    // A protected service process does not tell its path: its configuration does.
    if (path.empty())
        for (const Service* s : services)
            if (!s->binary.empty()) {
                path = lower(s->binary);
                break;
            }

    if (p.pid == ctx.self_pid) {
        c.kind = Kind::Essential;
        c.reason = L"È MegaDebloater.";
        return c;
    }
    // A Windows name in the wrong place: never trusted as essential.
    if (in_list(kEssentialExes, name) && !path.empty() && !in_windows_places(path, ctx.windir)) {
        c.kind = Kind::Unknown;
        c.suspicious = true;
        c.reason = L"Ha il nome di un processo di Windows ma non è nella cartella di Windows: è sospetto. Fallo controllare "
                   L"all'antivirus (Sicurezza di Windows › Protezione da virus e minacce › Analisi completa).";
        return c;
    }
    if (!services.empty()) {
        for (const Service* s : services)
            if (essential_service(lower(s->name))) {
                c.kind = Kind::Essential;
                c.known = kb ? kb->by_service(s->name) : nullptr;
                c.reason = L"Ospita un servizio indispensabile di Windows.";
                return c;
            }
        for (const Service* s : services)
            if (const Known* k = kb ? kb->by_service(s->name) : nullptr) {
                c.kind = k->kind;
                c.known = k;
                return c;
            }
        if (path.empty() || in_windows_places(path, ctx.windir)) {
            c.kind = Kind::Windows;
            c.reason = L"È un servizio di Windows che la base dell'app non descrive: lascialo, o chiedi a Claude.";
        } else {
            c.kind = Kind::Unknown;
            c.reason = L"È il servizio di un programma installato: chiedi a Claude se serve.";
        }
        return c;
    }
    if (in_list(kEssentialExes, name)) {
        c.kind = Kind::Essential;
        c.known = kb ? kb->by_exe(name) : nullptr;
        return c;
    }
    const Known* k = nullptr;
    if (kb && !p.package_family.empty())
        k = kb->by_package(p.package_family);
    if (kb && !k)
        k = kb->by_exe(name);
    if (kb && !k && !path.empty())
        k = kb->by_path(path);
    if (k) {
        c.kind = k->kind;
        c.known = k;
        return c;
    }
    const std::wstring family = lower(p.package_family);
    if (family.ends_with(L"_cw5n1h2txyewy")) {
        c.kind = Kind::Windows;
        c.reason = L"È un'app di sistema di Windows.";
    } else if (!path.empty() && in_windows_places(path, ctx.windir)) {
        c.kind = Kind::Windows;
        c.reason = L"È nella cartella di Windows: lascialo, o chiedi a Claude.";
    } else if (path.empty() && p.package_family.empty()) {
        c.kind = Kind::Windows;
        c.reason = L"Windows non mostra il suo file: di solito succede ai processi protetti del sistema.";
    } else {
        c.kind = Kind::Unknown;
        c.reason = family.ends_with(L"_8wekyb3d8bbwe") ? L"È un'app di Microsoft dello Store che la base dell'app non descrive."
                                                       : L"È un programma installato che la base dell'app non descrive: chiedi a Claude.";
    }
    return c;
}

std::wstring group_key(const Process& p, const std::vector<const Service*>& services, const std::wstring& profile, const std::wstring& windir)
{
    if (!services.empty())
        return L"svc:" + lower(services.front()->name);
    if (!p.package_family.empty() && !system_app_path(p.path, windir))
        return L"pkg:" + lower(p.package_family);
    if (!p.path.empty())
        return L"exe:" + lower(display_path(p.path, profile));
    return L"name:" + lower(p.name);
}

} // namespace

std::vector<Group> build_groups(const Sample& now, const Sample* before, const Context& ctx)
{
    std::map<uint32_t, const Process*> by_pid;
    for (const auto& p : now.processes)
        by_pid[p.pid] = &p;
    std::map<uint32_t, std::vector<const Service*>> services_of;
    for (const auto& s : now.services)
        if (s.pid != 0)
            services_of[s.pid].push_back(&s);
    for (auto& [pid, list] : services_of)
        std::sort(list.begin(), list.end(), [](const Service* a, const Service* b) { return lower(a->name) < lower(b->name); });
    std::map<uint32_t, const Process*> old;
    if (before)
        for (const auto& p : before->processes)
            old[p.pid] = &p;
    const double seconds = before && now.at > before->at ? static_cast<double>(now.at - before->at) / 1e7 : 0.0;
    const double cpu_budget = seconds * 1e7 * std::max(1u, now.cpus);

    auto services_for = [&](uint32_t pid) {
        const auto it = services_of.find(pid);
        return it == services_of.end() ? std::vector<const Service*>() : it->second;
    };
    auto is_helper = [&](const Process& p) {
        const Known* k = ctx.kb ? ctx.kb->by_exe(p.name) : nullptr;
        return k && k->helper && services_for(p.pid).empty();
    };
    // The process a helper is counted with: the first ancestor that is not a helper (not Explorer).
    auto owner_of = [&](const Process& p) -> const Process* {
        const Process* cur = &p;
        for (int hops = 0; hops < 12 && is_helper(*cur); ++hops) {
            const auto it = by_pid.find(cur->parent);
            if (it == by_pid.end() || it->second->created > cur->created || lower(it->second->name) == L"explorer.exe")
                return cur;
            cur = it->second;
        }
        return cur;
    };

    std::map<std::wstring, Group> groups;
    std::map<std::wstring, const Process*> main_process;
    for (const auto& p : now.processes) {
        if (p.pid == 0)
            continue;  // System Idle Process: the free CPU, not a program
        const Process* owner = owner_of(p);
        const auto svcs = services_for(owner->pid);
        const std::wstring key = group_key(*owner, svcs, ctx.profile, ctx.windir);
        auto [it, inserted] = groups.try_emplace(key);
        Group& g = it->second;
        if (inserted) {
            g.key = key;
            main_process[key] = owner;
        }
        g.pids.push_back(p.pid);
        g.private_bytes += p.private_bytes;
        g.has_window = g.has_window || p.has_window;
        g.self = g.self || p.pid == ctx.self_pid;
        g.cpu_total_100ns += p.cpu_100ns;
        g.io_total += p.io_bytes;
        if (p.created > 0 && (g.oldest_created == 0 || p.created < g.oldest_created))
            g.oldest_created = p.created;
        if (const auto o = old.find(p.pid); o != old.end() && o->second->created == p.created && seconds > 0) {
            if (p.cpu_100ns >= o->second->cpu_100ns && cpu_budget > 0)
                g.cpu += static_cast<double>(p.cpu_100ns - o->second->cpu_100ns) * 100.0 / cpu_budget;
            if (p.io_bytes >= o->second->io_bytes)
                g.io_per_second += static_cast<double>(p.io_bytes - o->second->io_bytes) / seconds;
        }
    }

    std::vector<Group> out;
    out.reserve(groups.size());
    for (auto& [key, g] : groups) {
        const Process& p = *main_process[key];
        const auto svcs = services_for(p.pid);
        const Classified c = classify(p, svcs, ctx);
        g.kind = g.self ? Kind::Essential : c.kind;
        g.known_id = c.known ? c.known->id : L"";
        g.reason = g.self ? L"È MegaDebloater." : c.reason;
        g.suspicious = c.suspicious;
        g.exe = p.name;
        g.path = display_path(p.path, ctx.profile);
        g.package_family = p.package_family;
        const auto facts = ctx.facts.find(lower(p.path));
        if (facts != ctx.facts.end()) {
            g.company = facts->second.company;
            g.signer = facts->second.signer;
        }
        const std::wstring description = facts != ctx.facts.end() ? facts->second.description : L"";
        for (const Service* s : svcs)
            g.services.push_back(*s);
        if (!svcs.empty()) {
            g.title = svcs.front()->display_name.empty() ? svcs.front()->name : svcs.front()->display_name;
            if (svcs.size() > 1)
                g.title += std::format(L" e altri {} servizi", svcs.size() - 1);
        } else if (!description.empty()) {
            g.title = description;
        } else if (c.known && !p.package_family.empty()) {
            g.title = c.known->title;
        } else {
            g.title = p.name;
        }
        // A second name only when it says something more than the title.
        if (c.known && lower(c.known->title) != lower(g.title))
            g.detail = c.known->title;
        else if (!g.company.empty())
            g.detail = g.company;
        else if (lower(p.name) != lower(g.title))
            g.detail = p.name;

        // What starts it again.
        for (const Service* s : svcs)
            g.launchers.push_back({ LauncherType::Service, s->name, s->display_name.empty() ? s->name : s->display_name, s->start });
        const std::wstring family = lower(p.package_family);
        for (const auto& e : ctx.startup) {
            const bool same_program = !g.path.empty() && !e.program.empty() && lower(display_path(e.program, ctx.profile)) == lower(g.path);
            const bool same_app = !family.empty() && e.source == tweaks::StartupSource::StoreApp && lower(e.approval.key).find(family) != std::wstring::npos;
            if (same_program || same_app)
                g.launchers.push_back({ LauncherType::Startup, e.id, e.display_name(), e.enabled ? L"acceso" : L"spento" });
        }
        const std::wstring lower_path = lower(p.path);
        const bool generic = in_list(kGenericHosts, lower(p.name)) || (!lower_path.empty() && in_windows_places(lower_path, ctx.windir));
        std::set<std::wstring> tasks_seen;
        if (!generic && !lower_path.empty())
            for (const auto& t : ctx.tasks)
                if (t.program == lower_path && tasks_seen.insert(lower(t.task)).second)
                    g.launchers.push_back({ LauncherType::Task, t.task, t.task, t.enabled ? L"acceso" : L"spento" });
        if (c.known)
            for (const auto& path : c.known->tasks)
                for (const auto& t : ctx.tasks)
                    if (lower(t.task) == lower(path) && tasks_seen.insert(lower(t.task)).second)
                        g.launchers.push_back({ LauncherType::Task, t.task, t.task, t.enabled ? L"acceso" : L"spento" });
        if (!family.empty() && g.kind != Kind::Essential && !system_app_path(p.path, ctx.windir))
            g.launchers.push_back({ LauncherType::Background, p.package_family, c.known ? c.known->title : g.title,
                                    ctx.background_off.count(family) ? L"Mai" : L"consentito" });
        if (g.launchers.empty() && g.kind != Kind::Essential) {
            const auto parent = by_pid.find(p.parent);
            if (parent != by_pid.end() && parent->second->created <= p.created) {
                const std::wstring pn = lower(parent->second->name);
                // Windows itself opening it on request (sihost, svchost, Explorer...) is not something to stop.
                if (pn != lower(p.name) && !in_list(kEssentialExes, pn)) {
                    const auto pf = ctx.facts.find(lower(parent->second->path));
                    const std::wstring title = pf != ctx.facts.end() && !pf->second.description.empty() ? pf->second.description : parent->second->name;
                    g.launchers.push_back({ LauncherType::Parent, std::to_wstring(parent->second->pid), title, parent->second->name });
                }
            }
        }
        out.push_back(std::move(g));
    }
    std::sort(out.begin(), out.end(), [](const Group& a, const Group& b) {
        const int ca = static_cast<int>(a.cpu * 10), cb = static_cast<int>(b.cpu * 10);  // 0.1% steps: no jumping order
        if (ca != cb)
            return ca > cb;
        if (a.private_bytes != b.private_bytes)
            return a.private_bytes > b.private_bytes;
        return a.key < b.key;
    });
    return out;
}

// ---------------------------------------------------------------- by hand

std::vector<ManualStep> manual_steps(const Group& g, const Knowledge& kb, const std::map<std::wstring, std::wstring>& catalog_titles)
{
    std::vector<ManualStep> steps;
    if (g.kind == Kind::Essential)
        return steps;
    const Known* k = g.known_id.empty() ? nullptr : kb.find(g.known_id);
    const bool windows = g.kind == Kind::Windows;

    if (k && !k->catalog_item.empty()) {
        const auto t = catalog_titles.find(k->catalog_item);
        if (t != catalog_titles.end())
            steps.push_back({ L"Il modo più completo: in MegaDebloater › Debloat c'è la voce «" + t->second +
                                  L"», con anteprima e annullamento.",
                              L"", L"", k->catalog_item });
    }
    if (k && !k->manual.empty())
        steps.push_back({ k->manual });

    bool stops_now = false;
    for (const auto& l : g.launchers) {
        switch (l.type) {
        case LauncherType::Service: {
            if (per_user_service(l.id)) {
                steps.push_back({ L"«" + l.text + L"» è un servizio per utente: Servizi non permette di cambiarne l'avvio. Si ferma da solo quando "
                                  L"non serve; per toglierlo del tutto si spegne la funzione che lo usa." });
                break;
            }
            if (l.state == L"disabled")
                break;
            std::wstring want = k && !k->service_start.empty() ? k->service_start
                                : (g.kind == Kind::Bloat || g.kind == Kind::Unknown) ? L"disabled"
                                                                                       : L"manual";
            if (l.state == L"manual" && want == L"manual") {
                steps.push_back({ L"Il servizio «" + l.text + L"» è già su Manuale: parte solo quando un programma lo chiede. Per chiuderlo ora: "
                                  L"Servizi › doppio clic su «" + l.text + L"» › «Arresta».",
                                  L"services", L"Apri Servizi", L"", windows });
                stops_now = true;
                break;
            }
            steps.push_back({ L"Apri Servizi, cerca «" + l.text + L"» (nome del servizio: " + l.id + L"), doppio clic: «Tipo di avvio» su «" +
                                  start_text(want) + L"», poi «Arresta» e OK. Adesso è su «" + start_text(l.state) + L"».",
                              L"services", L"Apri Servizi", L"", windows });
            stops_now = true;
            break;
        }
        case LauncherType::Startup:
            if (l.state == L"acceso")
                steps.push_back({ L"Impostazioni › App › Avvio: spegni «" + l.text + L"» (è lo stesso interruttore di Debloat › Avvio).",
                                  L"ms-settings:startupapps", L"Apri Avvio" });
            break;
        case LauncherType::Task: {
            if (l.state != L"acceso")
                break;
            const size_t slash = l.id.rfind(L'\\');
            const std::wstring folder = slash == 0 ? L"\\" : l.id.substr(0, slash);
            const std::wstring name = l.id.substr(slash + 1);
            steps.push_back({ L"Apri Utilità di pianificazione, a sinistra apri «Libreria Utilità di pianificazione" + folder +
                                  L"», clic destro su «" + name + L"» › Disabilita.",
                              L"task-scheduler", L"Apri Utilità di pianificazione", L"", l.id.rfind(L"\\Microsoft\\Windows\\", 0) == 0 });
            break;
        }
        case LauncherType::Background:
            if (l.state != L"Mai")
                steps.push_back({ L"Impostazioni › App › App installate › «" + l.text +
                                      L"» › ⋯ › Opzioni avanzate › «Autorizzazioni app in background»: «Mai». Se l'opzione non c'è, l'app "
                                      L"non lavora in background da sola.",
                                  L"ms-settings:appsfeatures", L"Apri App installate" });
            break;
        case LauncherType::Parent:
            steps.push_back({ L"Lo apre «" + l.text + L"» (" + l.state + L"): si chiude con lui. Per non vederlo più, impedisci a quel programma di "
                              L"ripartire (lo trovi in questo elenco)." });
            break;
        }
    }
    if (g.has_window)
        steps.push_back({ L"Ha una finestra aperta: chiudilo dalla sua finestra quando hai finito." });
    else if (!stops_now)
        steps.push_back({ L"Per chiuderlo subito: Gestione attività (Ctrl+Maiusc+Esc) › Dettagli, clic destro su «" + g.exe +
                              L"» › «Termina albero dei processi». Riparte alla prossima occasione se non togli anche quello che lo avvia.",
                          L"task-manager", L"Apri Gestione attività" });
    // Nothing found and nothing to suggest instead: Claude may know.
    if (g.launchers.empty() && !g.has_window && g.kind != Kind::Windows && !(k && (!k->catalog_item.empty() || !k->manual.empty())))
        steps.push_back({ L"Non si vede cosa lo fa partire: può aprirlo un altro programma, un driver o un'attività con un altro nome. "
                          L"Chiedi a Claude." });
    if (windows)
        for (auto& s : steps)
            if (!s.link.empty() && s.link != L"task-manager")
                s.warning = true;
    return steps;
}

// ---------------------------------------------------------------- Claude

std::optional<ClaudeAnswer> parse_claude_answer(const std::string& output, std::wstring* error)
{
    auto fail = [&](const std::wstring& why) -> std::optional<ClaudeAnswer> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    std::string text = output;
    // «claude -p --output-format json»: {"type":"result","is_error":false,"result":"<answer>",...}
    if (const json wrap = json::parse(output, nullptr, false); wrap.is_object() && wrap.contains("result") && wrap["result"].is_string()) {
        if (wrap.value("is_error", false))
            return fail(L"Claude ha risposto con un errore: " + to_wide(wrap["result"].get<std::string>()));
        text = wrap["result"].get<std::string>();
    } else if (wrap.is_object() && wrap.value("is_error", false)) {
        return fail(L"Claude ha risposto con un errore");
    }
    if (const size_t fence = text.find("```json"); fence != std::string::npos) {
        const size_t start = fence + 7;
        const size_t end = text.find("```", start);
        text = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
    }
    const size_t open = text.find('{');
    const size_t close = text.rfind('}');
    if (open == std::string::npos || close == std::string::npos || close < open)
        return fail(L"la risposta di Claude non contiene il JSON atteso");
    const json j = json::parse(text.substr(open, close - open + 1), nullptr, false);
    if (j.is_discarded() || !j.is_object())
        return fail(L"il JSON della risposta di Claude non è valido");
    ClaudeAnswer a;
    a.summary = wstr(j, "riassunto");
    if (const auto list = j.find("consigli"); list != j.end() && list->is_array())
        for (const auto& o : *list) {
            if (!o.is_object())
                continue;
            Advice v;
            v.key = lower(wstr(o, "chiave"));
            v.verdict = lower(wstr(o, "verdetto"));
            v.reason = wstr(o, "motivo");
            v.how = wstr(o, "come");
            if (v.key.empty() || (v.verdict != L"ferma" && v.verdict != L"facoltativo" && v.verdict != L"lascia"))
                continue;
            a.advice.push_back(std::move(v));
        }
    if (a.summary.empty() && a.advice.empty())
        return fail(L"la risposta di Claude è vuota");
    return a;
}

namespace {

std::wstring launchers_text(const Group& g)
{
    std::wstring out;
    for (const auto& l : g.launchers) {
        if (!out.empty())
            out += L"; ";
        switch (l.type) {
        case LauncherType::Service: out += L"servizio " + l.id + L" (" + start_text(l.state) + L")"; break;
        case LauncherType::Startup: out += L"avvio di Windows: " + l.text + L" (" + l.state + L")"; break;
        case LauncherType::Task: out += L"attività " + l.id + L" (" + l.state + L")"; break;
        case LauncherType::Background: out += L"app in background (" + l.state + L")"; break;
        case LauncherType::Parent: out += L"aperto da " + l.text + L" (" + l.state + L")"; break;
        }
    }
    return out.empty() ? L"-" : out;
}

} // namespace

std::string processes_markdown(const std::vector<Group>& groups, const Knowledge& kb, const Sample& now)
{
    std::wstring o = L"# Processi in esecuzione\n\n";
    o += std::format(L"- Letti da MegaDebloater il {} (sola lettura).\n", fmt::timestamp_utc_ticks(now.at));
    o += std::format(L"- {} processori logici; memoria: {} in uso su {}.\n", now.cpus, fmt::bytes(now.ram_total - std::min(now.ram_total, now.ram_available)),
                     fmt::bytes(now.ram_total));
    o += L"- CPU: percentuale di tutto il PC negli ultimi secondi. Memoria: privata (quella che il processo occupa da solo).\n";
    o += L"- «Classe»: il giudizio dell'app. «Essenziale» è fisso e non si discute.\n\n";
    o += L"| Chiave | Nome | Classe (voce della base) | CPU % | Memoria | Processi | File | Editore / firma | Come riparte | Finestra |\n";
    o += L"|---|---|---|---|---|---|---|---|---|---|\n";
    for (const auto& g : groups) {
        const Known* k = g.known_id.empty() ? nullptr : kb.find(g.known_id);
        std::wstring cls = kind_text(g.kind);
        if (k)
            cls += L" (" + k->title + L")";
        if (g.suspicious)
            cls += L" SOSPETTO";
        std::wstring who = g.company;
        if (!g.signer.empty())
            who += (who.empty() ? L"" : L" / ") + std::wstring(L"firmato da ") + g.signer;
        o += L"| " + cell(g.key) + L" | " + cell(g.title) + L" | " + cell(cls) + L" | " + fmt::decimal(g.cpu, 1) + L" | " +
             fmt::bytes(g.private_bytes) + L" | " + std::to_wstring(g.pids.size()) + L" | " + cell(g.path.empty() ? g.exe : g.path) + L" | " +
             cell(who.empty() ? L"-" : who) + L" | " + cell(launchers_text(g)) + L" | " + (g.has_window ? L"sì" : L"no") + L" |\n";
    }
    return to_utf8(o);
}

std::string processes_json(const std::vector<Group>& groups, const Knowledge& kb, const Sample& now)
{
    json j;
    j["cpus"] = now.cpus;
    j["ram_total"] = now.ram_total;
    j["ram_available"] = now.ram_available;
    json list = json::array();
    for (const auto& g : groups) {
        const Known* k = g.known_id.empty() ? nullptr : kb.find(g.known_id);
        json o;
        o["key"] = to_utf8(g.key);
        o["title"] = to_utf8(g.title);
        o["kind"] = kind_slug(g.kind);
        o["known"] = k ? to_utf8(k->id) : "";
        o["suspicious"] = g.suspicious;
        o["cpu_percent"] = std::round(g.cpu * 10) / 10;
        o["private_bytes"] = g.private_bytes;
        o["processes"] = g.pids.size();
        o["path"] = to_utf8(g.path);
        o["company"] = to_utf8(g.company);
        o["signer"] = to_utf8(g.signer);
        o["has_window"] = g.has_window;
        o["starts_from"] = to_utf8(launchers_text(g));
        list.push_back(std::move(o));
    }
    j["groups"] = std::move(list);
    return j.dump(2, ' ', false, json::error_handler_t::replace);
}

std::string claude_md_for_monitor(const std::wstring& exe_path)
{
    const std::string exe = to_utf8(exe_path);
    return "# MegaDebloater: processi in background\n"
           "\n"
           "Questa cartella è stata preparata da MegaDebloater (sezione Monitor). Rispondi sempre in italiano, con parole semplici.\n"
           "\n"
           "## Cosa c'è qui\n"
           "\n"
           "- `processi.md`: i processi in esecuzione raggruppati per servizio, app dello Store o programma, con CPU, memoria, "
           "file, editore e firma, e cosa li fa ripartire (servizio, avvio di Windows, attività pianificata, app in background, "
           "programma che li apre). La colonna «Classe» è il giudizio dell'app.\n"
           "- Il percorso del profilo utente è scritto `%USERPROFILE%`.\n"
           "\n"
           "Per rileggerli: `\"" + exe + "\" --report --section monitor`.\n"
           "\n"
           "## Regole\n"
           "\n"
           "- **Solo consigli.** Non fermare processi, non chiudere programmi, non cambiare servizi, attività o registro: "
           "l'utente fa tutto a mano, seguendo le tue istruzioni.\n"
           "- Le righe «Essenziale» non si fermano mai: non consigliarlo.\n"
           "- Mai consigliare di fermare Windows Update, Defender, il firewall o i servizi del nucleo di Windows.\n"
           "- Le righe «SOSPETTO» hanno il nome di un processo di Windows fuori dalla cartella di Windows: dillo chiaramente e "
           "consiglia un'analisi con l'antivirus.\n"
           "- Se un programma non lo conosci, puoi cercarlo sul web (nome del file ed editore). Se non sei sicuro, consiglia di lasciarlo.\n"
           "\n"
           "## Analisi automatica (`claude -p`)\n"
           "\n"
           "Quando la domanda chiede l'analisi per l'app, rispondi **solo** con questo JSON, senza testo prima o dopo:\n"
           "\n"
           "```json\n"
           "{\n"
           "  \"riassunto\": \"2-4 frasi: cosa pesa di più, cosa conviene fermare e cosa lasciare\",\n"
           "  \"consigli\": [\n"
           "    { \"chiave\": \"<colonna Chiave>\", \"verdetto\": \"ferma\" | \"facoltativo\" | \"lascia\",\n"
           "      \"motivo\": \"perché, in una o due frasi\", \"come\": \"passi a mano in Windows o nel programma, se servono (anche vuoto)\" }\n"
           "  ]\n"
           "}\n"
           "```\n"
           "\n"
           "- Includi le righe «Da valutare», «SOSPETTO», «Consigliato fermarlo» e «Facoltativo», più quelle di «Di Windows o di un "
           "driver» che usano molta CPU o memoria. Salta le «Essenziale».\n"
           "- «ferma»: non serve e pesa o lavora in background senza motivo. «facoltativo»: dipende da cosa usa l'utente (dillo nel "
           "motivo). «lascia»: serve, o fermarlo è rischioso.\n"
           "- «come»: istruzioni precise (dove cliccare in Impostazioni, Servizi, Utilità di pianificazione o nel programma stesso).\n";
}

std::wstring prompt_monitor_analysis()
{
    return L"Analizza processi.md come descritto in CLAUDE.md e rispondi solo con il JSON dell'analisi automatica.";
}

std::wstring prompt_monitor_chat()
{
    return L"Leggi processi.md e dimmi quali processi in background pesano senza motivo, come fermarli a mano e cosa invece va lasciato.";
}

std::wstring prompt_monitor_group(const std::wstring& title, const std::wstring& key)
{
    return L"Leggi processi.md e spiegami la riga «" + title + L"» (chiave " + key + L"): cos'è, se serve e come fermarla a mano se non serve.";
}

} // namespace md::monitor
