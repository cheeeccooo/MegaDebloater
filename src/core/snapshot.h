#pragma once

// Everything M1 reads from the system, in one value. Filled by collect_snapshot()
// (core/collect.cpp), consumed by the checks, the health groups, the reference and the report.
// Plain data: no Windows types, so tests can build fake snapshots.

#include "platform/devices.h"
#include "platform/display.h"
#include "platform/eventlog.h"
#include "platform/power.h"
#include "platform/system.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace md {

// How a piece of data was read.
enum class ReadState {
    Ok,
    NeedsAdmin,  // "non letto: serve amministratore"
    Failed,      // read error or not available on this PC
};

struct MemoryModule {
    std::wstring manufacturer, part_number, slot, bank;
    uint64_t capacity = 0;
    int rated_mts = 0;       // Win32_PhysicalMemory.Speed (SMBIOS: JEDEC or profile, depends on the board)
    int configured_mts = 0;  // ConfiguredClockSpeed
    int part_mts = 0;        // speed read from the part number, 0 if not recognized
    int voltage_mv = 0;      // ConfiguredVoltage
    int nominal_mts() const { return rated_mts > part_mts ? rated_mts : part_mts; }
};

struct CpuInfo {
    std::wstring name;
    int cores = 0, threads = 0, base_mhz = 0;
    std::optional<bool> virtualization;  // firmware virtualization (true if a hypervisor runs)
};

struct GpuInfo {
    std::wstring name, pnp_id, driver_version, driver_date;
    uint64_t vram = 0;
    std::optional<PcieLink> link;  // current gen drops at idle: compare max gen and lanes only
    int host_max_gen = 0;          // what the slot supports, when the driver says (nvidia-smi)
    std::optional<bool> rebar;     // Resizable BAR, when verifiable
    std::wstring rebar_source;     // e.g. "nvidia-smi: BAR1 16384 MiB"
    bool nvidia = false;
};

struct DiskInfo {
    int number = -1;
    std::wstring model, firmware, bus, media, health, partition_style, pnp_id;
    uint64_t size = 0;
    bool usb = false;
    bool system = false;                  // holds the Windows volume
    std::vector<std::wstring> letters;    // "C:", ...
    std::optional<PcieLink> link;         // NVMe controller link
    ReadState reliability = ReadState::Failed;
    std::optional<int> wear;              // percent used
    std::optional<uint64_t> power_on_hours, read_errors, write_errors;
    std::optional<int> temperature;
};

// Space used on a volume, split like the reference app's bar (plan, 5.1).
struct SpaceBreakdown {
    bool scanned = false;
    uint64_t personal = 0;         // files tuoi (profiles without AppData, data on other drives)
    uint64_t windows_programs = 0; // Windows e programmi (rest of the used space)
    uint64_t program_data = 0;     // dati dei programmi (ProgramData, AppData)
    uint64_t reserved = 0;         // riservato a Windows (paging, hibernation, swap, restore points)
    uint64_t other = 0;            // altre cartelle in the root
    uint64_t skipped_files = 0;    // files/folders that could not be read
};

struct VolumeInfo {
    std::wstring letter, label, fs;
    uint64_t size = 0, free = 0;
    int disk_number = -1;
    bool removable = false;
    bool system = false;
    SpaceBreakdown space;
};

struct NetInfo {
    std::wstring name, description, pnp_id, guid;
    bool wifi = false, connected = false;
    uint64_t link_bps = 0;  // negotiated
    uint64_t max_bps = 0;   // highest speed the adapter supports, 0 if unknown
    std::wstring wifi_standard, wifi_band;
};

struct FirmwareInfo {
    std::wstring bios_vendor, bios_version, bios_date;
    bool uefi = false;
    std::optional<bool> secure_boot;
    bool tpm_present = false;
    std::wstring tpm_version;              // "2.0"
    ReadState tpm_details = ReadState::Failed;
    std::optional<bool> tpm_enabled, tpm_activated;
    std::optional<int> vbs_status;         // Win32_DeviceGuard: 0 off, 1 configured, 2 running
    std::optional<bool> hvci_running, hvci_configured;
};

struct ProblemDevice {
    std::wstring name, pnp_id, device_class;
    int error_code = 0;
};

struct DriverInfo {
    std::wstring category;   // "Scheda video", "Chipset", "Rete", "Audio", "Bluetooth"
    std::wstring device, provider, version, date;  // date "yyyy-mm-dd"
    int age_days = -1;
};

struct AntivirusInfo {
    std::wstring name;
    bool enabled = false;
    bool up_to_date = false;
};

struct SecurityInfo {
    ReadState defender_state = ReadState::Failed;
    std::optional<bool> defender_realtime, defender_enabled;
    std::wstring defender_signatures;      // "yyyy-mm-dd"
    std::vector<AntivirusInfo> antivirus;  // from SecurityCenter2
    std::optional<bool> firewall_domain, firewall_private, firewall_public;
};

struct BitLockerVolume {
    std::wstring letter;
    int protection = -1;  // 0 off, 1 on, 2 unknown
    int conversion = -1;  // 0 decrypted, 1 encrypted, 2 encrypting, 3 decrypting, 4/5 paused
};

struct WindowsState {
    WindowsVersion version;
    std::wstring computer_name;
    ReadState activation_state = ReadState::Failed;
    int license_status = -1;      // SoftwareLicensingProduct.LicenseStatus
    uint32_t license_reason = 0;  // LicenseStatusReason (HRESULT)
    std::wstring license_channel, license_name;
    ReadState bitlocker_state = ReadState::Failed;
    std::vector<BitLockerVolume> bitlocker;
    std::optional<bool> system_protection;  // System Restore on the Windows volume
    ReadState restore_state = ReadState::Failed;
    int restore_points = -1;
    bool pagefile_automatic = true;
    std::vector<std::wstring> pagefiles;   // "C:\pagefile.sys (4096 MB)"
    bool pending_reboot = false;
    std::wstring last_update_date, last_update_title;
    std::optional<bool> hypervisor_present;
};

struct SystemSnapshot {
    int64_t taken_at = 0;  // FILETIME ticks, UTC
    int64_t boot_time = 0; // FILETIME ticks, UTC: when Windows started (with Avvio rapido, the last full start)
    bool elevated = false;
    std::wstring app_version;

    std::wstring manufacturer, model, board_manufacturer, board_model, machine_id;
    bool laptop = false;
    CpuInfo cpu;
    uint64_t ram_total = 0;
    std::vector<MemoryModule> memory;
    std::vector<GpuInfo> gpus;
    std::vector<DiskInfo> disks;
    std::vector<VolumeInfo> volumes;
    std::vector<DisplayInfo> displays;
    std::vector<NetInfo> nets;
    FirmwareInfo firmware;
    std::vector<ProblemDevice> problem_devices;
    std::vector<DriverInfo> drivers;
    PowerInfo power;
    SecurityInfo security;
    WindowsState windows;
    std::optional<bool> trim_enabled;
    std::optional<bool> game_mode;      // AutoGameModeEnabled; missing value = Windows default (on)
    std::optional<uint32_t> hags_mode;  // HwSchMode: 2 on, 1 off; missing = driver default

    ReadState events_state = ReadState::Failed;
    std::vector<RawEvent> events;               // System + Application, last 30 days
    std::set<std::wstring> disabled_services;   // service and display names, lower case

    std::vector<std::wstring> notes;            // problems met while reading, for the log and the report
    std::vector<std::pair<std::wstring, int>> timings_ms;  // how long each reading step took

    // Sum of the installed modules (Windows sees a bit less: TotalPhysicalMemory).
    uint64_t ram_installed() const
    {
        uint64_t total = 0;
        for (const auto& m : memory)
            total += m.capacity;
        return total ? total : ram_total;
    }
    // "DIMM 1 · P0 CHANNEL A": DeviceLocator alone is not unique on some boards.
    static std::wstring module_label(const MemoryModule& m)
    {
        if (m.slot.empty())
            return m.bank;
        return m.bank.empty() ? m.slot : m.slot + L" · " + m.bank;
    }
};

// Speed in MT/s read from a module part number ("PVV532G640C32K" -> 6400, "CMK32GX5M2B6000C36" -> 6000),
// 0 if none is recognized. Pure, for tests.
int memory_speed_from_part_number(const std::wstring& part_number);

// Channel letter of a memory slot from BankLabel/DeviceLocator ("P0 CHANNEL A" -> 'A', "DIMM_B2" -> 'B'),
// 0 if unknown. Pure, for tests.
wchar_t memory_channel(const std::wstring& bank, const std::wstring& slot);

// Highest speed in bits/s found in "Speed & Duplex" values ("2.5 Gbps Full Duplex", "1.0 Gbps Full Duplex")
// or in an adapter description ("Realtek PCIe 2.5GbE Family Controller"). 0 if none.
uint64_t network_speed_from_text(const std::wstring& text);

} // namespace md
