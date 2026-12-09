#include "core/claude.h"
#include "core/monitor.h"
#include "core/monitor_history.h"
#include "core/tweaks/catalog.h"
#include "platform/strings.h"

#include <nlohmann/json.hpp>

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace md;
using namespace md::monitor;

namespace {

std::string read_catalog()
{
    std::ifstream in(std::filesystem::path(MD_SOURCE_DIR) / "data" / "catalog.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

const Knowledge& kb()
{
    static const Knowledge k = [] {
        const std::string text = read_catalog();
        std::set<std::wstring> ids;
        const auto c = tweaks::parse_catalog(text);
        REQUIRE(c);
        for (const auto& it : c->items)
            ids.insert(it.id);
        std::wstring error;
        auto parsed = parse_knowledge(text, ids, &error);
        INFO(to_utf8(error));
        REQUIRE(parsed);
        return *parsed;
    }();
    return k;
}

Context context()
{
    Context c;
    c.kb = &kb();
    c.windir = L"c:\\windows";
    c.profile = L"c:\\users\\mario";
    c.self_pid = 9999;
    return c;
}

Process proc(uint32_t pid, const std::wstring& name, const std::wstring& path, uint32_t parent = 1, int64_t created = 100)
{
    Process p;
    p.pid = pid;
    p.name = name;
    p.path = path;
    p.parent = parent;
    p.created = created;
    return p;
}

const Group* find(const std::vector<Group>& gs, const std::wstring& key)
{
    for (const auto& g : gs)
        if (g.key == key)
            return &g;
    return nullptr;
}

} // namespace

TEST_CASE("monitor: the knowledge base of the catalog is valid")
{
    const auto& k = kb();
    CHECK(k.entries.size() > 40);
    CHECK(k.by_exe(L"PhoneExperienceHost.exe"));
    CHECK(k.by_service(L"DiagTrack")->kind == Kind::Bloat);
    CHECK(k.by_service(L"OneSyncSvc_1a2b3")->id == L"sync-host");  // prefix
    CHECK(k.by_package(L"Microsoft.YourPhone_8wekyb3d8bbwe")->catalog_item == L"app.phone-link");
    CHECK(k.by_path(L"C:\\Program Files (x86)\\Google\\GoogleUpdater\\updater.exe")->id == L"google-update");
    CHECK(k.by_exe(L"msedgewebview2.exe")->helper);
}

TEST_CASE("monitor: wrong knowledge entries are refused")
{
    std::wstring error;
    CHECK_FALSE(parse_knowledge(R"({"monitor":{"entries":[{"id":"a","kind":"bloat","title":"A","explanation":"x"}]}})", {}, &error));
    CHECK(error.find(L"non riconosce") != std::wstring::npos);
    CHECK_FALSE(parse_knowledge(R"({"monitor":{"entries":[{"id":"a","kind":"strano","title":"A","explanation":"x","exes":["a.exe"]}]}})", {}, &error));
    CHECK_FALSE(parse_knowledge(R"({"monitor":{"entries":[{"id":"a","kind":"bloat","title":"A","explanation":"x","exes":["a.exe"],"catalogItem":"nope"}]}})",
                                { L"app.x" }, &error));
    CHECK(error.find(L"nope") != std::wstring::npos);
    CHECK(parse_knowledge(R"({"monitor":{"entries":[{"id":"a","kind":"bloat","title":"A","explanation":"x","exes":["A.EXE"]}]}})", {}, &error)->by_exe(L"a.exe"));
}

TEST_CASE("monitor: essential processes, suspicious names and the self")
{
    Sample s;
    s.at = 1000;
    s.processes = { proc(600, L"csrss.exe", L"C:\\Windows\\System32\\csrss.exe"),
                    proc(700, L"svchost.exe", L"C:\\Users\\Mario\\AppData\\Roaming\\svchost.exe"),
                    proc(800, L"MsMpEng.exe", L"C:\\ProgramData\\Microsoft\\Windows Defender\\Platform\\4.18\\MsMpEng.exe"),
                    proc(9999, L"MegaDebloater.exe", L"D:\\Tools\\MegaDebloater.exe"),
                    proc(4, L"System", L"") };
    const auto gs = build_groups(s, nullptr, context());
    CHECK(find(gs, L"exe:c:\\windows\\system32\\csrss.exe")->kind == Kind::Essential);
    const Group* fake = find(gs, L"exe:%userprofile%\\appdata\\roaming\\svchost.exe");
    REQUIRE(fake);
    CHECK(fake->suspicious);
    CHECK(fake->kind == Kind::Unknown);
    CHECK(fake->path == L"%USERPROFILE%\\AppData\\Roaming\\svchost.exe");
    CHECK(find(gs, L"exe:c:\\programdata\\microsoft\\windows defender\\platform\\4.18\\msmpeng.exe")->kind == Kind::Essential);
    const Group* self = find(gs, L"exe:d:\\tools\\megadebloater.exe");
    CHECK(self->self);
    CHECK(self->kind == Kind::Essential);
    CHECK(find(gs, L"name:system")->kind == Kind::Essential);
    CHECK(manual_steps(*self, kb(), {}).empty());
}

TEST_CASE("monitor: services are grouped by service, essential ones win")
{
    Sample s;
    s.processes = { proc(10, L"svchost.exe", L"C:\\Windows\\System32\\svchost.exe"), proc(11, L"svchost.exe", L"C:\\Windows\\System32\\svchost.exe"),
                    proc(12, L"svchost.exe", L"C:\\Windows\\System32\\svchost.exe"), proc(13, L"svchost.exe", L"C:\\Windows\\System32\\svchost.exe") };
    s.services = { { L"DiagTrack", L"Esperienze utente connesse e telemetria", L"auto", 10 },
                   { L"RpcSs", L"Chiamata di procedura remota (RPC)", L"auto", 11 },
                   { L"MapsBroker", L"Gestione mappe scaricate", L"delayed-auto", 11 },
                   { L"FooSvc", L"Servizio sconosciuto", L"manual", 12 } };
    const auto gs = build_groups(s, nullptr, context());
    const Group* diag = find(gs, L"svc:diagtrack");
    REQUIRE(diag);
    CHECK(diag->kind == Kind::Bloat);
    CHECK(diag->title == L"Esperienze utente connesse e telemetria");
    const Group* rpc = find(gs, L"svc:mapsbroker");  // sorted by name: MapsBroker first, but RpcSs makes it essential
    REQUIRE(rpc);
    CHECK(rpc->kind == Kind::Essential);
    CHECK(rpc->title.find(L"e altri 1 servizi") != std::wstring::npos);
    CHECK(find(gs, L"svc:foosvc")->kind == Kind::Windows);
    CHECK(find(gs, L"exe:c:\\windows\\system32\\svchost.exe")->kind == Kind::Essential);  // pid 13: no service known

    const auto steps = manual_steps(*diag, kb(), { { L"adv.diagtrack", L"Disattiva il servizio DiagTrack" } });
    REQUIRE(steps.size() >= 2);
    CHECK(steps[0].catalog_item == L"adv.diagtrack");
    bool services_step = false;
    for (const auto& st : steps)
        if (st.link == L"services") {
            services_step = true;
            CHECK(st.text.find(L"«Disabilitato»") != std::wstring::npos);
            CHECK(st.text.find(L"«Automatico»") != std::wstring::npos);
        }
    CHECK(services_step);
}

TEST_CASE("monitor: helpers count with the program that opened them; CPU from two samples")
{
    Sample a, b;
    a.at = 0;
    b.at = 20'000'000;  // 2 s later
    a.cpus = b.cpus = 4;
    auto widgets = proc(50, L"Widgets.exe", L"C:\\Program Files\\WindowsApps\\Web\\Widgets.exe", 1, 10);
    widgets.package_family = L"MicrosoftWindows.Client.WebExperience_cw5n1h2txyewy";
    auto view = proc(51, L"msedgewebview2.exe", L"C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\msedgewebview2.exe", 50, 20);
    auto renderer = proc(52, L"msedgewebview2.exe", L"C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\msedgewebview2.exe", 51, 30);
    a.processes = { widgets, view, renderer };
    widgets.cpu_100ns = 4'000'000;    // 0.4 s of one core over 2 s on 4 cores = 5%
    renderer.cpu_100ns = 4'000'000;   // another 5%
    widgets.private_bytes = 100;
    view.private_bytes = 200;
    b.processes = { widgets, view, renderer };
    const auto gs = build_groups(b, &a, context());
    REQUIRE(gs.size() == 1);
    const Group& g = gs.front();
    CHECK(g.key == L"pkg:microsoftwindows.client.webexperience_cw5n1h2txyewy");
    CHECK(g.kind == Kind::Bloat);
    CHECK(g.pids.size() == 3);
    CHECK(g.private_bytes == 300);
    CHECK(g.cpu == doctest::Approx(10.0));
    bool background = false;
    for (const auto& l : g.launchers)
        background = background || l.type == LauncherType::Background;
    CHECK(background);
}

TEST_CASE("monitor: startup entries and tasks start a program again")
{
    Sample s;
    auto disc = proc(70, L"Discord.exe", L"C:\\Users\\Mario\\AppData\\Local\\Discord\\app-1\\Discord.exe");
    auto tool = proc(71, L"tool.exe", L"C:\\Program Files\\Tool\\tool.exe");
    auto child = proc(72, L"helper.exe", L"C:\\Program Files\\Tool\\helper.exe", 71, 200);
    s.processes = { disc, tool, child };
    Context ctx = context();
    tweaks::StartupEntry e;
    e.id = L"run-user|Discord";
    e.name = L"Discord";
    e.program = L"C:\\Users\\Mario\\AppData\\Local\\Discord\\app-1\\Discord.exe";
    e.enabled = true;
    ctx.startup = { e };
    ctx.tasks = { { L"\\ToolUpdate", L"c:\\program files\\tool\\tool.exe", true } };
    const auto gs = build_groups(s, nullptr, ctx);
    const Group* d = find(gs, L"exe:%userprofile%\\appdata\\local\\discord\\app-1\\discord.exe");
    REQUIRE(d);
    CHECK(d->kind == Kind::Optional);
    REQUIRE(d->launchers.size() == 1);
    CHECK(d->launchers[0].type == LauncherType::Startup);
    const auto ds = manual_steps(*d, kb(), {});
    CHECK(std::any_of(ds.begin(), ds.end(), [](const ManualStep& m) { return m.link == L"ms-settings:startupapps"; }));
    const Group* t = find(gs, L"exe:c:\\program files\\tool\\tool.exe");
    REQUIRE(t);
    CHECK(t->kind == Kind::Unknown);
    REQUIRE(t->launchers.size() == 1);
    CHECK(t->launchers[0].type == LauncherType::Task);
    const auto ts = manual_steps(*t, kb(), {});
    CHECK(std::any_of(ts.begin(), ts.end(), [](const ManualStep& m) { return m.link == L"task-scheduler" && !m.warning; }));
    const Group* h = find(gs, L"exe:c:\\program files\\tool\\helper.exe");
    REQUIRE(h);
    REQUIRE(h->launchers.size() == 1);
    CHECK(h->launchers[0].type == LauncherType::Parent);
}

TEST_CASE("monitor: the answer of Claude")
{
    std::wstring error;
    const std::string inner = R"({"riassunto":"Pesa Discord.","consigli":[{"chiave":"SVC:DiagTrack","verdetto":"ferma","motivo":"telemetria","come":"Servizi"},)"
                              R"({"chiave":"x","verdetto":"boh","motivo":"?"}]})";
    nlohmann::json wrap = { { "type", "result" }, { "is_error", false }, { "result", "Ecco:\n```json\n" + inner + "\n```" } };
    const auto a = parse_claude_answer(wrap.dump(), &error);
    REQUIRE(a);
    CHECK(a->summary == L"Pesa Discord.");
    REQUIRE(a->advice.size() == 1);
    CHECK(a->advice[0].key == L"svc:diagtrack");
    CHECK(a->advice[0].how == L"Servizi");
    CHECK(parse_claude_answer(inner, &error));  // bare
    nlohmann::json err = { { "type", "result" }, { "is_error", true }, { "result", "Credit balance is too low" } };
    CHECK_FALSE(parse_claude_answer(err.dump(), &error));
    CHECK(error.find(L"Credit") != std::wstring::npos);
    CHECK_FALSE(parse_claude_answer("niente json", &error));
}

TEST_CASE("monitor: history by hour, ranking and file")
{
    Group bloat;
    bloat.key = L"svc:diagtrack";
    bloat.title = L"Telemetria";
    bloat.kind = Kind::Bloat;
    bloat.cpu = 2.0;
    bloat.private_bytes = 100ull << 20;
    Group used = bloat;
    used.key = L"exe:c:\\apps\\editor.exe";
    used.title = L"Editor";
    used.kind = Kind::Unknown;
    used.has_window = true;
    Group core = bloat;
    core.key = L"name:system";
    core.kind = Kind::Essential;
    History h;
    const int64_t t0 = 1'800'000'000 - 1'800'000'000 % 3600;
    for (int i = 0; i < 360; ++i)  // one hour, every 10 s
        h.add({ bloat, used, core }, 10, 8, t0 + i * 10);
    h.add({ bloat }, 10, 8, t0 + 3600 + 5);
    CHECK(h.hours().size() == 2);
    CHECK(h.observed_seconds(t0 + 3610, 24) == doctest::Approx(3610));
    const auto r = rank_history(h, t0 + 3610, 24, {});
    REQUIRE(r.size() == 2);  // no essential
    CHECK(r[0].key == L"svc:diagtrack");  // same weight, but in the background
    CHECK(r[0].cpu_avg == doctest::Approx(2.0).epsilon(0.01));
    CHECK(r[0].background == doctest::Approx(1.0));
    CHECK(r[1].background == doctest::Approx(0.0));
    CHECK_FALSE(r[0].running_now);
    CHECK(r[0].title == L"Telemetria");

    std::wstring error;
    const auto back = History::from_json(h.to_json(), &error);
    REQUIRE(back);
    CHECK(back->hours().size() == 2);
    CHECK(back->kinds.at(L"svc:diagtrack") == Kind::Bloat);
    CHECK(rank_history(*back, t0 + 3610, 24, {})[0].cpu_avg == doctest::Approx(r[0].cpu_avg).epsilon(0.01));
    h.prune(t0 + 20 * 86400);
    CHECK(h.hours().empty());
    CHECK(h.titles.empty());
    CHECK_FALSE(History::from_json("{\"format\":2}", &error));
    // A sleep of the PC is not an interval.
    History z;
    z.add({ bloat }, 3600, 8, t0);
    CHECK(z.hours().empty());
}

TEST_CASE("monitor: since start")
{
    Group g;
    g.key = L"exe:a";
    g.kind = Kind::Optional;
    g.cpu_total_100ns = 36'000'000'000ull;  // 1 hour of CPU
    g.oldest_created = 0 + 1;
    Group e = g;
    e.key = L"exe:b";
    e.kind = Kind::Essential;
    const int64_t now = 1 + 36'000'000'000ll * 10;  // 10 hours later
    const auto r = rank_since_start({ g, e }, now, 2);
    REQUIRE(r.size() == 1);
    CHECK(r[0].cpu_avg == doctest::Approx(5.0));  // 1 h of CPU over 10 h on 2 cores
}

TEST_CASE("monitor: display path and the headless command line")
{
    CHECK(display_path(L"C:\\Users\\Mario\\x.exe", L"c:\\users\\mario") == L"%USERPROFILE%\\x.exe");
    CHECK(display_path(L"C:\\Users\\Mario2\\x.exe", L"c:\\users\\mario") == L"C:\\Users\\Mario2\\x.exe");
    const std::wstring args = headless_cmd_arguments(L"C:\\Users\\M\\.local\\bin\\claude.exe", L"Analizza \"tutto\" & basta");
    CHECK(args.rfind(L"/d /s /c \"\"C:\\Users\\M\\.local\\bin\\claude.exe\" -p \"", 0) == 0);
    CHECK(args.find(L"&") == args.find(L"& move"));  // the prompt's & is gone
    CHECK(args.find(L"--allowedTools \"Read,Glob,Grep,WebSearch,WebFetch\"") != std::wstring::npos);
    CHECK(args.ends_with(L"echo fine> fine.txt\""));
}

TEST_CASE("monitor: system apps that share a package are grouped by file")
{
    Sample s;
    auto keyboard = proc(80, L"TextInputHost.exe", L"C:\\Windows\\SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\TextInputHost.exe");
    auto resume = proc(81, L"CrossDeviceResume.exe", L"C:\\Windows\\SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\CrossDeviceResume.exe");
    keyboard.package_family = resume.package_family = L"MicrosoftWindows.Client.CBS_cw5n1h2txyewy";
    s.processes = { keyboard, resume };
    const auto gs = build_groups(s, nullptr, context());
    REQUIRE(gs.size() == 2);
    const Group* k = find(gs, L"exe:c:\\windows\\systemapps\\microsoftwindows.client.cbs_cw5n1h2txyewy\\textinputhost.exe");
    REQUIRE(k);
    CHECK(k->kind == Kind::Essential);
    const Group* r = find(gs, L"exe:c:\\windows\\systemapps\\microsoftwindows.client.cbs_cw5n1h2txyewy\\crossdeviceresume.exe");
    REQUIRE(r);
    CHECK(r->kind == Kind::Windows);  // «Riprendi»: Windows starts it even when the feature is off
    CHECK(r->known_id == L"cross-device-resume");
    CHECK(r->launchers.empty());  // no «in background» switch for the apps of Windows itself
}
