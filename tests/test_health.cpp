#include "core/health.h"

#include <doctest/doctest.h>

#include <format>

using namespace md;

namespace {

constexpr int64_t kDay = 10'000'000LL * 86400;
// 2026-12-06 12:00 UTC, in FILETIME ticks.
constexpr int64_t kNow = 134'410'320'000'000'000LL;

RawEvent from_xml(const std::wstring& xml)
{
    return parse_event_xml(xml);
}

std::wstring event_xml(const std::wstring& provider, int id, int level, const std::wstring& time, const std::wstring& data,
                       const std::wstring& source = L"")
{
    return std::format(L"<Event xmlns='http://schemas.microsoft.com/win/2004/08/events/event'><System>"
                       L"<Provider Name='{}'{} Guid='{{331c3b3a-2005-44c2-ac5e-77220c37d6b4}}'/>"
                       L"<EventID>{}</EventID><Level>{}</Level><TimeCreated SystemTime='{}'/>"
                       L"<Channel>System</Channel></System><EventData>{}</EventData></Event>",
                       provider, source.empty() ? L"" : L" EventSourceName='" + source + L"'", id, level, time, data);
}

HealthContext context()
{
    HealthContext c;
    c.internal_disks = { 0 };
    c.disabled_services = { L"sysmain", L"servizio disattivato" };
    c.now_utc = kNow;
    c.local_offset = 0;
    return c;
}

const HealthGroup* find(const std::vector<HealthGroup>& groups, const wchar_t* id)
{
    for (const auto& g : groups)
        if (g.id == id)
            return &g;
    return nullptr;
}

} // namespace

TEST_CASE("Event XML: provider, id, level, time and named data")
{
    const RawEvent e = from_xml(event_xml(L"Microsoft-Windows-Kernel-Power", 41, 1, L"2026-12-06T10:00:00.0000000Z",
                                          L"<Data Name='BugcheckCode'>0</Data><Data Name='PowerButtonTimestamp'>0</Data>"));
    CHECK(e.provider == L"Microsoft-Windows-Kernel-Power");
    CHECK(e.id == 41);
    CHECK(e.level == 1);
    CHECK(e.channel == L"System");
    CHECK(e.value(L"BugcheckCode") == L"0");
    CHECK(e.time == kNow - 2 * 3600 * 10'000'000LL);
}

TEST_CASE("Kernel-Power 41 without stop code and power button is a harmless power loss")
{
    std::vector<RawEvent> ev = { from_xml(event_xml(L"Microsoft-Windows-Kernel-Power", 41, 1, L"2026-12-05T20:00:00Z",
                                                    L"<Data Name='BugcheckCode'>0</Data><Data Name='PowerButtonTimestamp'>0</Data>")) };
    const auto groups = classify_events(ev, context());
    const HealthGroup* g = find(groups, L"power-loss");
    REQUIRE(g);
    CHECK(g->status == Status::Ok);
    CHECK(g->verdict == L"Innocuo");
    CHECK(g->count == 1);
    CHECK(g->per_day[28] == 1); // yesterday
    CHECK(find(groups, L"bugcheck") == nullptr);
}

TEST_CASE("Frequent power losses need attention")
{
    std::vector<RawEvent> ev;
    for (int i = 0; i < 5; ++i)
        ev.push_back(from_xml(event_xml(L"Microsoft-Windows-Kernel-Power", 41, 1, std::format(L"2026-12-0{}T08:00:00Z", i + 1),
                                        L"<Data Name='BugcheckCode'>0</Data><Data Name='PowerButtonTimestamp'>0</Data>")));
    const HealthGroup* g = find(classify_events(ev, context()), L"power-loss");
    REQUIRE(g);
    CHECK(g->status == Status::Attention);
}

TEST_CASE("A blue screen is counted once even with Kernel-Power 41 next to BugCheck 1001")
{
    std::vector<RawEvent> ev = {
        from_xml(event_xml(L"Microsoft-Windows-WER-SystemErrorReporting", 1001, 2, L"2026-12-06T09:01:00Z",
                           L"<Data Name='param1'>0x0000009f (0x0000000000000003, 0xffff)</Data>", L"BugCheck")),
        from_xml(event_xml(L"Microsoft-Windows-Kernel-Power", 41, 1, L"2026-12-06T09:00:30Z",
                           L"<Data Name='BugcheckCode'>159</Data><Data Name='PowerButtonTimestamp'>0</Data>")),
    };
    const auto groups = classify_events(ev, context());
    const HealthGroup* g = find(groups, L"bugcheck");
    REQUIRE(g);
    CHECK(g->count == 1);
    CHECK(g->status == Status::Attention);
    REQUIRE(!g->details.empty());
    CHECK(g->details[0] == L"0x9F DRIVER_POWER_STATE_FAILURE");
    CHECK(groups.front().id == L"bugcheck"); // "Da guardare" first
}

TEST_CASE("disk 51 on a disk that is not internal is a USB stick removed without ejecting")
{
    std::vector<RawEvent> ev = {
        from_xml(event_xml(L"disk", 51, 3, L"2026-12-06T08:00:00Z", L"<Data>\\Device\\Harddisk1\\DR1</Data>")),
        from_xml(event_xml(L"disk", 51, 3, L"2026-12-06T08:00:00Z", L"<Data>\\Device\\Harddisk0\\DR0</Data>")),
    };
    const auto groups = classify_events(ev, context());
    const HealthGroup* usb = find(groups, L"usb-removed");
    const HealthGroup* internal = find(groups, L"disk");
    REQUIRE(usb);
    REQUIRE(internal);
    CHECK(usb->status == Status::Ok);
    CHECK(internal->status == Status::Attention);
}

TEST_CASE("SCM 7000 on a disabled service is harmless, other failures are counted per service")
{
    std::vector<RawEvent> ev = {
        from_xml(event_xml(L"Service Control Manager", 7000, 2, L"2026-12-06T08:00:00Z",
                           L"<Data Name='param1'>Servizio disattivato</Data><Data Name='param2'>%%1058</Data>")),
        from_xml(event_xml(L"Service Control Manager", 7000, 2, L"2026-12-06T08:00:00Z",
                           L"<Data Name='param1'>SysMain</Data><Data Name='param2'>%%1068</Data>")),
        from_xml(event_xml(L"Service Control Manager", 7031, 2, L"2026-12-06T08:00:00Z",
                           L"<Data Name='param1'>Un servizio</Data>")),
    };
    const auto groups = classify_events(ev, context());
    const HealthGroup* disabled = find(groups, L"disabled-service");
    const HealthGroup* failing = find(groups, L"service");
    REQUIRE(disabled);
    REQUIRE(failing);
    CHECK(disabled->count == 2);
    CHECK(failing->count == 1);
    CHECK(failing->status == Status::Info);
}

TEST_CASE("Unknown warnings are dropped, unknown errors go to the harmless group")
{
    std::vector<RawEvent> ev = {
        from_xml(event_xml(L"Some-Provider", 5, 3, L"2026-12-06T08:00:00Z", L"")),
        from_xml(event_xml(L"Microsoft-Windows-DistributedCOM", 10016, 2, L"2026-12-06T08:00:00Z", L"")),
    };
    const auto groups = classify_events(ev, context());
    REQUIRE(groups.size() == 1);
    CHECK(groups[0].id == L"other");
    CHECK(groups[0].status == Status::Ok);
}

TEST_CASE("VSS errors during shutdown are harmless")
{
    std::vector<RawEvent> ev = { from_xml(event_xml(L"VSS", 8193, 2, L"2026-12-06T08:00:00Z",
                                                    L"<Data>CoCreateInstance</Data><Data>0x8007045b, A system shutdown is in progress.</Data>")) };
    const auto groups = classify_events(ev, context());
    REQUIRE(groups.size() == 1);
    CHECK(groups[0].id == L"other");
}

TEST_CASE("Events older than 30 days are not on the timeline")
{
    std::vector<RawEvent> ev = { from_xml(event_xml(L"Microsoft-Windows-WHEA-Logger", 18, 2, L"2026-10-01T08:00:00Z", L"")) };
    const HealthGroup* g = find(classify_events(ev, context()), L"whea");
    REQUIRE(g);
    int total = 0;
    for (int n : g->per_day)
        total += n;
    CHECK(total == 0);
    CHECK(g->count == 1);
}

TEST_CASE("Stop codes and disk numbers")
{
    CHECK(parse_bugcheck_code(L"0x00000133 (0x1, 0x2)") == 0x133);
    CHECK(parse_bugcheck_code(L"159") == 0x9F);
    CHECK(parse_bugcheck_code(L"") == 0);
    CHECK(parse_bugcheck_code(L"abc") == 0);
    CHECK(bugcheck_name(0x116) == L"VIDEO_TDR_FAILURE");
    CHECK(bugcheck_name(0x12345).empty());
    CHECK(harddisk_number(L"\\Device\\Harddisk12\\DR12") == 12);
    CHECK(harddisk_number(L"\\Device\\HarddiskVolume3") == -1);
    CHECK(harddisk_number(L"nothing") == -1);
}

TEST_CASE("A service failing again and again is a warning, listed after what needs attention")
{
    std::vector<RawEvent> ev;
    for (int i = 0; i < 3; ++i)
        ev.push_back(from_xml(event_xml(L"Service Control Manager", 7023, 2, L"2026-12-06T08:00:00Z",
                                        L"<Data Name='param1'>Mappe</Data><Data Name='param2'>%%50</Data>")));
    ev.push_back(from_xml(event_xml(L"Microsoft-Windows-WHEA-Logger", 18, 2, L"2026-12-06T08:00:00Z", L"")));
    const auto groups = classify_events(ev, context());
    REQUIRE(groups.size() == 2);
    CHECK(groups[0].id == L"whea");
    CHECK(groups[1].id == L"service");
    CHECK(groups[1].status == Status::Warning);
    CHECK(groups[1].verdict == L"Avviso");
}
