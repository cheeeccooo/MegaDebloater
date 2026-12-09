#include "core/tweaks/catalog.h"
#include "core/tweaks/engine.h"
#include "platform/desktop_apps.h"
#include "platform/strings.h"
#include "platform/tasks.h"

#include <doctest/doctest.h>

#include <windows.h>
#include <objbase.h>

#include <fstream>
#include <sstream>

using namespace md;
using namespace md::tweaks;

namespace {

std::optional<Catalog> parse_one(const std::string& op, bool advanced)
{
    const std::string extra = advanced ? R"(,"advanced":true,"effect":"E","drawback":"D","undo":"U")" : "";
    return parse_catalog(R"({"tweaks":{"tabs":[{"id":"t","title":"T"}],"groups":[{"id":"g","tab":"t","title":"G"}],"items":[)"
                         R"({"id":"a","title":"A","explanation":"E","group":"g","impact":0)" + extra + R"(,"operations":[)" + op +
                         R"(],"windowsDefault":[)" + op + "]}]}}");
}

Catalog real()
{
    std::ifstream in(std::string(MD_SOURCE_DIR) + "/data/catalog.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    auto c = parse_catalog(ss.str());
    REQUIRE(c);
    return *c;
}

} // namespace

TEST_CASE("catalog: scheduled tasks, Edge and OneDrive only in the Advanced level")
{
    const std::string task = R"({"type":"scheduled-task","name":"\\Microsoft\\Windows\\Autochk\\Proxy","state":"disabled"})";
    CHECK_FALSE(parse_one(task, false));
    const auto t = parse_one(task, true);
    REQUIRE(t);
    // A task missing on this Windows needs nothing.
    REQUIRE(t->items[0].steps[0].also_matches.size() == 1);
    CHECK(t->items[0].steps[0].also_matches[0].text == L"missing");
    CHECK_FALSE(parse_one(R"({"type":"scheduled-task","name":"\\Altro\\X","state":"disabled"})", true));  // only Windows' own tasks
    CHECK_FALSE(parse_one(R"({"type":"scheduled-task","name":"\\Microsoft\\Windows\\X","state":"off"})", true));

    CHECK_FALSE(parse_one(R"({"type":"desktop-app","name":"edge","state":"absent"})", false));
    CHECK(parse_one(R"({"type":"desktop-app","name":"edge","state":"absent"})", true));
    CHECK(parse_one(R"({"type":"desktop-app","name":"onedrive","state":"absent"})", true));
    CHECK_FALSE(parse_one(R"({"type":"desktop-app","name":"chrome","state":"absent"})", true));
}

TEST_CASE("catalog: HKU only for NetworkService, and Windows Update's own preferences are not Windows Update")
{
    CHECK(parse_one(R"({"type":"registry","hive":"HKU","key":"S-1-5-20\\Software\\X","name":"V","kind":"DWord","value":0})", false));
    CHECK_FALSE(parse_one(R"({"type":"registry","hive":"HKU","key":"S-1-5-21-1\\Software\\X","name":"V","kind":"DWord","value":0})", false));
    CHECK_FALSE(parse_one(R"({"type":"registry","hive":"HKU","key":".DEFAULT\\Software\\X","name":"V","kind":"DWord","value":0})", false));
    // «Ricevi gli aggiornamenti appena disponibili» is a normal item; the update policies stay Advanced.
    CHECK(parse_one(R"({"type":"registry","hive":"HKLM","key":"SOFTWARE\\Microsoft\\WindowsUpdate\\UX\\Settings","name":"IsContinuousInnovationOptedIn","kind":"DWord","value":0})", false));
    CHECK_FALSE(parse_one(R"({"type":"registry","hive":"HKLM","key":"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate\\AU","name":"X","kind":"DWord","value":1})", false));
}

TEST_CASE("catalog: the new items are there and in the right place")
{
    const Catalog c = real();
    for (const wchar_t* id : { L"adv.edge", L"adv.onedrive", L"adv.telemetry-extra", L"adv.no-auto-restart", L"adv.ai-service" }) {
        const Item* it = c.find(id);
        REQUIRE_MESSAGE(it, to_utf8(id));
        CHECK(it->advanced);
    }
    for (const wchar_t* id : { L"wu.p2p", L"wu.latest-asap", L"search.highlights", L"search.cloud", L"explorer.no-home", L"explorer.no-gallery",
                               L"ai.copilot", L"brave.telemetry", L"system.fast-startup", L"system.bitlocker-auto" }) {
        const Item* it = c.find(id);
        REQUIRE_MESSAGE(it, to_utf8(id));
        CHECK_FALSE(it->advanced);
    }
    CHECK(c.tab_of(*c.find(L"adv.edge")) == L"apps");
    CHECK(c.tab_of(*c.find(L"brave.leo")) == L"privacy");
    // Edge: removed first, then blocked; back: unblocked first, then the download page.
    const Item* edge = c.find(L"adv.edge");
    CHECK(edge->steps[0].op.type == OpType::DesktopApp);
    CHECK(edge->windows_default.back().op.type == OpType::DesktopApp);
}

TEST_CASE("Edge and OneDrive: the checks before removing")
{
    CHECK(region_in_eea(118));   // Italia
    CHECK(region_in_eea(94));    // Germania
    CHECK(region_in_eea(177));   // Norvegia (SEE)
    CHECK_FALSE(region_in_eea(244));  // Stati Uniti
    CHECK_FALSE(region_in_eea(242));  // Regno Unito
    CHECK(edge_is_default_browser(L"MSEdgeHTM"));
    CHECK_FALSE(edge_is_default_browser(L"BraveHTML"));
    CHECK_FALSE(edge_is_default_browser(L"ChromeHTML"));
    CHECK(path_inside_onedrive(L"C:\\Users\\x\\OneDrive\\Desktop"));
    CHECK(path_inside_onedrive(L"C:\\Users\\x\\OneDrive - Azienda\\Documenti"));
    CHECK_FALSE(path_inside_onedrive(L"C:\\Users\\x\\Desktop"));
    CHECK_FALSE(path_inside_onedrive(L"C:\\Users\\x\\OneDriveBackup\\Foto"));
}

// Read-only on this PC. Run with -tc="system tasks*" --no-skip.
TEST_CASE("system tasks: the telemetry tasks as Windows has them" * doctest::skip())
{
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const Catalog c = real();
    for (const auto& s : c.find(L"adv.telemetry-extra")->steps)
        if (s.op.type == OpType::ScheduledTask) {
            std::wstring error;
            const auto v = scheduled_task_state(s.op.key, &error);
            const std::string row = to_utf8(s.op.key + L" = " + (v ? *v : L"? " + error));
            MESSAGE(row);
        }
    if (SUCCEEDED(hr))
        CoUninitialize();
}

#include "platform/system_ops.h"
#include <cstdio>

// Read-only on this PC: reads every catalog item, printing its id first (to find a crash).
// Run with -tc="system catalog*" --no-skip.
TEST_CASE("system catalog: read every item" * doctest::skip())
{
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const Catalog c = real();
    SystemBackend b;
    for (const auto& it : c.items) {
        std::fprintf(stderr, "%s\n", to_utf8(it.id).c_str());
        std::fflush(stderr);
        (void)read_state(b, it.steps);
    }
    if (SUCCEEDED(hr))
        CoUninitialize();
}
