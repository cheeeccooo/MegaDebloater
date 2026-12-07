#include "core/checks.h"
#include "core/format.h"
#include "core/nvidia.h"
#include "core/reference.h"
#include "platform/strings.h"

#include <doctest/doctest.h>

using namespace md;

namespace {

// A desktop like the plan's reference PC, built from generic values (no real PC data needed).
SystemSnapshot fake_pc()
{
    SystemSnapshot s;
    s.elevated = true;
    s.machine_id = L"11111111-2222-3333-4444-555555555555";
    s.manufacturer = L"Maker Technology Co., Ltd.";
    s.model = L"BOARD X1";
    s.board_manufacturer = L"Maker Technology Co., Ltd.";
    s.board_model = L"BOARD X1";
    s.cpu = { L"AMD Ryzen 7 9999X 8-Core Processor", 8, 16, 4200, true };
    for (const wchar_t* bank : { L"P0 CHANNEL A", L"P0 CHANNEL B" }) {
        MemoryModule m;
        m.manufacturer = L"Maker";
        m.part_number = L"KIT32G640C32";
        m.slot = L"DIMM 1";
        m.bank = bank;
        m.capacity = 16ull << 30;
        m.rated_mts = 4800;
        m.configured_mts = 6400;
        m.part_mts = 6400;
        s.memory.push_back(m);
    }
    GpuInfo g;
    g.name = L"GPU X";
    g.pnp_id = L"PCI\\VEN_10DE&DEV_1234";
    g.link = PcieLink{ 2, 8, 5, 16 };
    g.host_max_gen = 5;
    g.rebar = true;
    g.rebar_source = L"nvidia-smi";
    g.nvidia = true;
    s.gpus.push_back(g);
    DiskInfo d;
    d.number = 0;
    d.model = L"SSD X";
    d.bus = L"NVMe";
    d.media = L"SSD";
    d.health = L"Buona";
    d.partition_style = L"GPT";
    d.system = true;
    d.link = PcieLink{ 4, 4, 4, 4 };
    d.reliability = ReadState::Ok;
    d.wear = 2;
    d.read_errors = 0;
    d.write_errors = 0;
    s.disks.push_back(d);
    DisplayInfo m;
    m.name = L"MONITOR X";
    m.device_path = L"\\\\?\\DISPLAY#ABC1234#1";
    m.connection = L"DisplayPort";
    m.width = m.native_width = 3440;
    m.height = m.native_height = 1440;
    m.refresh_hz = 159.96;
    m.max_refresh_hz = 160;
    s.displays.push_back(m);
    NetInfo n;
    n.description = L"Ethernet 2.5GbE";
    n.guid = L"{guid}";
    n.connected = true;
    n.link_bps = 2'500'000'000ull;
    n.max_bps = 2'500'000'000ull;
    s.nets.push_back(n);
    s.firmware.uefi = true;
    s.firmware.secure_boot = true;
    s.firmware.tpm_present = true;
    s.firmware.tpm_version = L"2.0";
    s.firmware.bios_version = L"F10";
    s.power.scheme_kind = L"balanced";
    s.power.scheme_name = L"Bilanciato";
    s.power.boost_ac = 2;
    s.windows.version.build = 26200;
    s.windows.activation_state = ReadState::Ok;
    s.windows.license_status = 1;
    s.windows.system_protection = true;
    s.trim_enabled = true;
    return s;
}

const CheckItem* item(const std::vector<CheckGroup>& groups, const std::wstring& id)
{
    for (const auto& g : groups)
        for (const auto& i : g.items)
            if (i.id == id)
                return &i;
    return nullptr;
}

} // namespace

TEST_CASE("The reference PC has nothing to fix")
{
    const auto checks = setup_checks(fake_pc());
    const CheckCounts c = count_checks(checks);
    CHECK(c.attention == 0);
    const CheckItem* speed = item(checks, L"ram.speed");
    REQUIRE(speed);
    CHECK(speed->current == L"6400 MT/s");
    CHECK(speed->status == Status::Ok);
    const CheckItem* channels = item(checks, L"ram.channels");
    REQUIRE(channels);
    CHECK(channels->status == Status::Ok);
    const CheckItem* gpu = item(checks, L"gpu:PCI\\VEN_10DE&DEV_1234.link");
    REQUIRE(gpu);
    CHECK(gpu->current == L"PCIe 5.0 x8");  // best generation, not the idle one
    CHECK(gpu->status == Status::Info);     // x8 of x16: many cards have 8 lanes
    const CheckItem* refresh = item(checks, L"display:\\\\?\\DISPLAY#ABC1234#1.refresh");
    REQUIRE(refresh);
    CHECK(refresh->current == L"160 Hz");
    CHECK(refresh->status == Status::Ok);
}

TEST_CASE("RAM below its rated speed means EXPO/XMP is off")
{
    SystemSnapshot s = fake_pc();
    for (auto& m : s.memory)
        m.configured_mts = 4800;
    const auto checks = setup_checks(s);
    const CheckItem* speed = item(checks, L"ram.speed");
    REQUIRE(speed);
    CHECK(speed->status == Status::Attention);
    CHECK(speed->expected == L"6400 MT/s");
}

TEST_CASE("Both modules on one channel lose dual channel")
{
    SystemSnapshot s = fake_pc();
    s.memory[1].bank = L"P0 CHANNEL A";
    s.memory[1].slot = L"DIMM 2";
    const auto checks = setup_checks(s);
    const CheckItem* c = item(checks, L"ram.channels");
    REQUIRE(c);
    CHECK(c->status == Status::Attention);
}

TEST_CASE("A GPU on 4 lanes, a slow monitor, a slow cable and missing protections need attention")
{
    SystemSnapshot s = fake_pc();
    s.gpus[0].link->current_width = 4;
    s.displays[0].refresh_hz = 60;
    s.nets[0].link_bps = 100'000'000ull;
    s.firmware.secure_boot = false;
    s.windows.system_protection = false;
    s.power.boost_ac = 0;
    s.game_mode = false;
    const auto checks = setup_checks(s);
    for (const wchar_t* id : { L"gpu:PCI\\VEN_10DE&DEV_1234.link", L"display:\\\\?\\DISPLAY#ABC1234#1.refresh", L"net:{guid}.link",
                               L"fw.secureboot", L"win.restore", L"cpu.boost", L"game.mode" }) {
        const CheckItem* i = item(checks, id);
        REQUIRE_MESSAGE(i, "missing " << to_utf8(id));
        CHECK(i->status == Status::Attention);
    }
}

TEST_CASE("Data that needs administrator rights is marked, not guessed")
{
    SystemSnapshot s = fake_pc();
    s.elevated = false;
    s.windows.system_protection = std::nullopt;
    s.windows.bitlocker_state = ReadState::NeedsAdmin;
    const auto checks = setup_checks(s);
    CHECK(item(checks, L"win.restore")->status == Status::Unknown);
    CHECK(item(checks, L"win.restore")->current == L"non letto: serve amministratore");
    CHECK(item(checks, L"win.bitlocker")->status == Status::Unknown);
}

TEST_CASE("Reference: saved and compared at once says everything is as expected")
{
    const SystemSnapshot s = fake_pc();
    const auto checks = setup_checks(s);
    const Reference r = make_reference(s, checks);
    CHECK(!r.items.empty());
    const auto parsed = reference_from_json(reference_to_json(r));
    REQUIRE(parsed);
    CHECK(parsed->items.size() == r.items.size());
    const ReferenceComparison c = compare_reference(*parsed, s, checks);
    CHECK(c.same_pc);
    CHECK(c.differences.empty());
    CHECK(c.compared == static_cast<int>(r.items.size()));
}

TEST_CASE("Reference: a BIOS update that reset EXPO and ReBAR shows the differences")
{
    const SystemSnapshot before = fake_pc();
    const Reference r = make_reference(before, setup_checks(before));
    SystemSnapshot after = fake_pc();
    after.firmware.bios_version = L"F11";
    for (auto& m : after.memory)
        m.configured_mts = 4800;
    after.gpus[0].rebar = false;
    after.nets[0].connected = false; // unplugged cable: not readable, not a difference
    const ReferenceComparison c = compare_reference(r, after, setup_checks(after));
    CHECK(c.same_pc);
    REQUIRE(c.differences.size() == 3);
    bool ram = false;
    for (const auto& d : c.differences)
        if (d.before == L"6400 MT/s" && d.after == L"4800 MT/s")
            ram = true;
    CHECK(ram);
}

TEST_CASE("Reference: another PC is recognized")
{
    const SystemSnapshot s = fake_pc();
    const Reference r = make_reference(s, setup_checks(s));
    SystemSnapshot other = fake_pc();
    other.machine_id = L"99999999-2222-3333-4444-555555555555";
    CHECK_FALSE(compare_reference(r, other, setup_checks(other)).same_pc);
    CHECK_FALSE(reference_from_json("{\"format\":\"altro\"}").has_value());
    CHECK_FALSE(reference_from_json("non è json").has_value());
}

TEST_CASE("Names shown to the user")
{
    CHECK(short_cpu_name(L"AMD Ryzen 7 7800X3D 8-Core Processor") == L"AMD Ryzen 7 7800X3D");
    CHECK(short_cpu_name(L"Intel(R) Core(TM) i7-14700K") == L"Intel Core i7-14700K");
    SystemSnapshot s;
    s.manufacturer = L"Gigabyte Technology Co., Ltd.";
    s.model = L"B850M EAGLE";
    CHECK(pc_display_name(s) == L"Gigabyte B850M EAGLE");
    s.manufacturer = L"System manufacturer";
    s.model = L"System Product Name";
    s.board_manufacturer = L"ASUSTeK COMPUTER INC.";
    s.board_model = L"ROG STRIX B650-A";
    CHECK(pc_display_name(s) == L"ASUS ROG STRIX B650-A");
}

TEST_CASE("Memory speed, channel and network speed from text")
{
    CHECK(memory_speed_from_part_number(L"PVV532G640C32K") == 6400);
    CHECK(memory_speed_from_part_number(L"CMK32GX5M2B6000C36") == 6000);
    CHECK(memory_speed_from_part_number(L"") == 0);
    CHECK(memory_channel(L"P0 CHANNEL B", L"DIMM 1") == L'B');
    CHECK(memory_channel(L"BANK 0", L"DIMM_A2") == L'A');
    CHECK(network_speed_from_text(L"2.5 Gbps Full Duplex") == 2'500'000'000ull);
    CHECK(network_speed_from_text(L"Realtek PCIe 2.5GbE Family Controller") == 2'500'000'000ull);
    CHECK(network_speed_from_text(L"100 Mbps Full Duplex") == 100'000'000ull);
}

TEST_CASE("Italian formatting")
{
    CHECK(fmt::number(4292) == L"4.292");
    CHECK(fmt::number(999) == L"999");
    CHECK(fmt::bytes(16ull << 30) == L"16 GB");
    CHECK(fmt::bytes(6'582'000'000ull) == L"6,13 GB");
    CHECK(fmt::bytes(512) == L"512 byte");
    CHECK(fmt::bits_per_second(2'500'000'000ull) == L"2,5 Gbps");
    CHECK(fmt::bits_per_second(1'000'000'000ull) == L"1 Gbps");
    CHECK(fmt::bits_per_second(100'000'000ull) == L"100 Mbps");
    CHECK(fmt::duration_seconds(0) == L"Mai");
    CHECK(fmt::duration_seconds(300) == L"5 minuti");
    CHECK(fmt::duration_seconds(5400) == L"1 ora e 30 minuti");
    CHECK(fmt::date_ymd(L"2026-12-06") == L"6 dicembre 2026");
    SYSTEMTIME now{ 2026, 12, 0, 6, 18, 0, 0, 0 };
    SYSTEMTIME t = now;
    t.wHour = 9;
    t.wMinute = 5;
    CHECK(fmt::when(t, now) == L"oggi alle 9:05");
    t.wDay = 5;
    CHECK(fmt::when(t, now) == L"ieri alle 9:05");
    t.wDay = 3;
    CHECK(fmt::when(t, now) == L"il 3 dicembre alle 9:05");
    t.wYear = 2025;
    CHECK(fmt::when(t, now) == L"il 3 dicembre 2025 alle 9:05");
}

TEST_CASE("nvidia-smi -q: PCIe generations, lanes and BAR1")
{
    const std::string out =
        "==============NVSMI LOG==============\r\n"
        "\r\n"
        "GPU 00000000:01:00.0\r\n"
        "    Product Name                          : GPU X\r\n"
        "    PCI\r\n"
        "        GPU Link Info\r\n"
        "            PCIe Generation\r\n"
        "                Max                       : 5\r\n"
        "                Current                   : 2\r\n"
        "                Device Current            : 2\r\n"
        "                Device Max                : 5\r\n"
        "                Host Max                  : 4\r\n"
        "            Link Width\r\n"
        "                Max                       : 16x\r\n"
        "                Current                   : 8x\r\n"
        "    FB Memory Usage\r\n"
        "        Total                             : 16311 MiB\r\n"
        "    BAR1 Memory Usage\r\n"
        "        Total                             : 16384 MiB\r\n";
    const auto gpus = parse_nvidia_smi(out);
    REQUIRE(gpus.size() == 1);
    CHECK(gpus[0].name == L"GPU X");
    CHECK(gpus[0].bus_id == L"00000000:01:00.0");
    CHECK(gpus[0].current_gen == 2);
    CHECK(gpus[0].device_max_gen == 5);
    CHECK(gpus[0].host_max_gen == 4);
    CHECK(gpus[0].max_width == 16);
    CHECK(gpus[0].current_width == 8);
    CHECK(gpus[0].bar1_total_mib == 16384);
    CHECK(gpus[0].vram_total_mib == 16311);
}

TEST_CASE("EDID range limits give the monitor's highest refresh rate")
{
    std::vector<uint8_t> edid(128, 0);
    // Descriptor 2 (offset 72): range limits, min 48 Hz, max 160 Hz vertical.
    edid[72 + 3] = 0xFD;
    edid[72 + 5] = 48;
    edid[72 + 6] = 160;
    CHECK(edid_max_vertical_hz(edid) == 160);
    CHECK(edid_max_vertical_hz(std::vector<uint8_t>(10, 0)) == 0);
}

TEST_CASE("A missing driver is a warning, a failing device must be fixed, a disabled one is information")
{
    SystemSnapshot s = fake_pc();
    s.problem_devices = { { L"Funzione opzionale", L"BT\\OPT", L"Bluetooth", 28 },
                          { L"Scheda guasta", L"PCI\\BAD", L"Net", 43 },
                          { L"Spento da me", L"USB\\OFF", L"USB", 22 } };
    const auto checks = setup_checks(s);
    CHECK(item(checks, L"device:BT\\OPT")->status == Status::Warning);
    CHECK(item(checks, L"device:PCI\\BAD")->status == Status::Attention);
    CHECK(item(checks, L"device:USB\\OFF")->status == Status::Info);
    const CheckCounts c = count_checks(checks);
    CHECK(c.attention == 1);
    CHECK(c.warning == 1);
}
