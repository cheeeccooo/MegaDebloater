#include "core/collect.h"

#include "app/version.h"
#include "core/nvidia.h"
#include "core/space.h"
#include "platform/elevation.h"
#include "platform/registry.h"
#include "platform/strings.h"
#include "platform/wifi.h"
#include "platform/wmi.h"

#include <windows.h>
#include <dxgi.h>
#include <oleauto.h>
#include <tbs.h>
#include <winioctl.h>
#include <wuapi.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <cwctype>
#include <format>
#include <map>

#pragma comment(lib, "dxgi")
#pragma comment(lib, "tbs")
#pragma comment(lib, "wuguid")

namespace md {
namespace {

constexpr const wchar_t* kCimV2 = L"root\\cimv2";
constexpr const wchar_t* kStorage = L"root\\Microsoft\\Windows\\Storage";

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring trim(std::wstring s)
{
    while (!s.empty() && std::iswspace(s.back()))
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::iswspace(s[i]))
        ++i;
    return s.substr(i);
}

int days_since(const std::wstring& ymd)
{
    if (ymd.size() < 10)
        return -1;
    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(std::stoi(ymd.substr(0, 4)));
    st.wMonth = static_cast<WORD>(std::stoi(ymd.substr(5, 2)));
    st.wDay = static_cast<WORD>(std::stoi(ymd.substr(8, 2)));
    FILETIME ft{}, now{};
    if (!SystemTimeToFileTime(&st, &ft))
        return -1;
    GetSystemTimeAsFileTime(&now);
    const auto t = [](const FILETIME& f) { return (static_cast<int64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    return static_cast<int>((t(now) - t(ft)) / (10'000'000LL * 86400));
}

class Collector {
public:
    explicit Collector(const CollectOptions& o) : opt_(o) {}

    SystemSnapshot run()
    {
        s_.elevated = is_process_elevated();
        s_.app_version = kAppVersion;
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        s_.taken_at = (static_cast<int64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
        s_.boot_time = s_.taken_at - static_cast<int64_t>(GetTickCount64()) * 10'000;

        step(L"Lettura del PC e del processore…");
        timed(L"computer", [&] { computer(); });
        timed(L"cpu", [&] { cpu(); });
        step(L"Lettura della memoria…");
        timed(L"memory", [&] { memory(); });
        step(L"Lettura della scheda video…");
        timed(L"gpu", [&] { gpus(); });
        step(L"Lettura dei dischi…");
        timed(L"disks", [&] { disks(); });
        timed(L"volumes", [&] { volumes(); });
        step(L"Lettura dei monitor e della rete…");
        timed(L"displays", [&] { s_.displays = read_displays(); });
        timed(L"network", [&] { network(); });
        step(L"Lettura di firmware e sicurezza…");
        timed(L"firmware", [&] { firmware(); });
        timed(L"security", [&] { security(); });
        step(L"Lettura di Windows e dell'attivazione…");
        timed(L"windows", [&] { windows(); });
        timed(L"power", [&] { power_and_misc(); });
        step(L"Lettura dei dispositivi e dei driver…");
        timed(L"devices", [&] { devices(); });
        timed(L"drivers", [&] { drivers(); });
        step(L"Lettura del registro eventi…");
        timed(L"events", [&] { events(); });
        if (opt_.measure_space)
            measure_space(s_, opt_);
        return std::move(s_);
    }

private:
    template <class F>
    void timed(const wchar_t* name, F&& f)
    {
        const ULONGLONG start = GetTickCount64();
        f();
        s_.timings_ms.emplace_back(name, static_cast<int>(GetTickCount64() - start));
    }

    bool cancelled() const { return opt_.cancel && opt_.cancel->load(); }
    void step(const std::wstring& text)
    {
        if (opt_.on_step)
            opt_.on_step(text);
    }
    void note(const std::wstring& text) { s_.notes.push_back(text); }

    WmiResult query(const wchar_t* ns, const std::wstring& wql, const wchar_t* what)
    {
        WmiResult r = wmi_query(ns, wql);
        if (!r.ok() && !r.access_denied())
            note(std::format(L"{}: lettura WMI non riuscita (0x{:08X})", what, static_cast<unsigned>(r.hr)));
        return r;
    }

    // Classes that only answer administrators. Without elevation some namespaces (TPM, BitLocker)
    // take seconds to say "access denied": do not ask.
    WmiResult admin_query(const wchar_t* ns, const std::wstring& wql)
    {
        if (!s_.elevated) {
            WmiResult r;
            r.hr = static_cast<long>(0x80041003); // WBEM_E_ACCESS_DENIED
            return r;
        }
        return wmi_query(ns, wql);
    }

    ReadState state_of(const WmiResult& r) const
    {
        if (r.ok())
            return ReadState::Ok;
        return r.access_denied() ? ReadState::NeedsAdmin : ReadState::Failed;
    }

    // ------------------------------------------------------------------ PC, CPU, RAM
    void computer()
    {
        auto cs = query(kCimV2, L"SELECT Manufacturer, Model, TotalPhysicalMemory, HypervisorPresent, AutomaticManagedPagefile, PCSystemType FROM Win32_ComputerSystem", L"Computer");
        if (!cs.rows.empty()) {
            const auto& r = cs.rows[0];
            s_.manufacturer = trim(r.str(L"Manufacturer"));
            s_.model = trim(r.str(L"Model"));
            s_.ram_total = r.u64(L"TotalPhysicalMemory").value_or(0);
            s_.windows.hypervisor_present = r.boolean(L"HypervisorPresent");
            s_.windows.pagefile_automatic = r.boolean(L"AutomaticManagedPagefile").value_or(true);
            if (r.i64(L"PCSystemType").value_or(0) == 2)
                s_.laptop = true;
        }
        auto bb = query(kCimV2, L"SELECT Manufacturer, Product FROM Win32_BaseBoard", L"Scheda madre");
        if (!bb.rows.empty()) {
            s_.board_manufacturer = trim(bb.rows[0].str(L"Manufacturer"));
            s_.board_model = trim(bb.rows[0].str(L"Product"));
        }
        auto prod = query(kCimV2, L"SELECT UUID FROM Win32_ComputerSystemProduct", L"Identità del PC");
        if (!prod.rows.empty())
            s_.machine_id = trim(prod.rows[0].str(L"UUID"));
        auto enc = query(kCimV2, L"SELECT ChassisTypes FROM Win32_SystemEnclosure", L"Telaio");
        for (const auto& r : enc.rows)
            for (int64_t t : r.ints(L"ChassisTypes"))
                if (t == 8 || t == 9 || t == 10 || t == 11 || t == 12 || t == 14 || t == 18 || t == 21 || t == 30 || t == 31 || t == 32)
                    s_.laptop = true;
    }

    void cpu()
    {
        auto r = query(kCimV2, L"SELECT Name, NumberOfCores, NumberOfLogicalProcessors, MaxClockSpeed, VirtualizationFirmwareEnabled FROM Win32_Processor", L"Processore");
        if (r.rows.empty())
            return;
        const auto& p = r.rows[0];
        s_.cpu.name = trim(p.str(L"Name"));
        for (const auto& row : r.rows) { // several sockets: add cores
            s_.cpu.cores += static_cast<int>(row.i64(L"NumberOfCores").value_or(0));
            s_.cpu.threads += static_cast<int>(row.i64(L"NumberOfLogicalProcessors").value_or(0));
        }
        s_.cpu.base_mhz = static_cast<int>(p.i64(L"MaxClockSpeed").value_or(0));
        s_.cpu.virtualization = p.boolean(L"VirtualizationFirmwareEnabled");
    }

    void memory()
    {
        auto r = query(kCimV2, L"SELECT Manufacturer, PartNumber, Capacity, Speed, ConfiguredClockSpeed, ConfiguredVoltage, DeviceLocator, BankLabel FROM Win32_PhysicalMemory", L"Memoria");
        for (const auto& row : r.rows) {
            MemoryModule m;
            m.manufacturer = trim(row.str(L"Manufacturer"));
            m.part_number = trim(row.str(L"PartNumber"));
            m.slot = trim(row.str(L"DeviceLocator"));
            m.bank = trim(row.str(L"BankLabel"));
            m.capacity = row.u64(L"Capacity").value_or(0);
            m.rated_mts = static_cast<int>(row.i64(L"Speed").value_or(0));
            m.configured_mts = static_cast<int>(row.i64(L"ConfiguredClockSpeed").value_or(0));
            m.voltage_mv = static_cast<int>(row.i64(L"ConfiguredVoltage").value_or(0));
            m.part_mts = memory_speed_from_part_number(m.part_number);
            s_.memory.push_back(std::move(m));
        }
    }

    // ------------------------------------------------------------------ GPU
    void gpus()
    {
        auto r = query(kCimV2, L"SELECT Name, PNPDeviceID, DriverVersion, DriverDate, ConfigManagerErrorCode, AdapterRAM FROM Win32_VideoController", L"Scheda video");
        // Dedicated memory from DXGI (WMI AdapterRAM is a 32-bit value capped at 4 GB).
        std::map<std::pair<unsigned, unsigned>, uint64_t> vram;
        wil::com_ptr<IDXGIFactory1> factory;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) {
            wil::com_ptr<IDXGIAdapter1> adapter;
            for (UINT i = 0; factory->EnumAdapters1(i, adapter.put()) != DXGI_ERROR_NOT_FOUND; ++i) {
                DXGI_ADAPTER_DESC1 d{};
                if (SUCCEEDED(adapter->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
                    vram[{ d.VendorId, d.DeviceId }] = std::max<uint64_t>(vram[{ d.VendorId, d.DeviceId }], d.DedicatedVideoMemory);
                adapter.reset();
            }
        }
        std::vector<NvidiaGpu> nv;
        bool nv_read = false;
        size_t nv_index = 0;
        for (const auto& row : r.rows) {
            const int code = static_cast<int>(row.i64(L"ConfigManagerErrorCode").value_or(0));
            if (code == 22) // disabled GPU: not shown (plan, 5.1)
                continue;
            GpuInfo g;
            g.name = trim(row.str(L"Name"));
            g.pnp_id = row.str(L"PNPDeviceID");
            if (g.pnp_id.rfind(L"PCI\\", 0) != 0)
                continue; // remote display adapters, virtual drivers
            g.driver_version = row.str(L"DriverVersion");
            g.driver_date = cim_date(row.str(L"DriverDate"));
            const std::wstring up = lower(g.pnp_id);
            const unsigned ven = static_cast<unsigned>(std::wcstoul(up.substr(up.find(L"ven_") + 4, 4).c_str(), nullptr, 16));
            const size_t dp = up.find(L"dev_");
            const unsigned dev = dp == std::wstring::npos ? 0 : static_cast<unsigned>(std::wcstoul(up.substr(dp + 4, 4).c_str(), nullptr, 16));
            g.vram = vram.count({ ven, dev }) ? vram[{ ven, dev }] : row.u64(L"AdapterRAM").value_or(0);
            g.link = pcie_link(g.pnp_id);
            g.nvidia = ven == 0x10DE;
            if (g.nvidia) {
                if (!nv_read) {
                    nv = read_nvidia_smi();
                    nv_read = true;
                }
                if (nv_index < nv.size()) {
                    const NvidiaGpu& n = nv[nv_index++];
                    // The best generation GPU and slot share; the current one drops at idle to save power.
                    if (n.device_max_gen > 0 && n.host_max_gen > 0) {
                        if (!g.link)
                            g.link = PcieLink{};
                        g.link->max_gen = std::min(n.device_max_gen, n.host_max_gen);
                        if (n.current_gen > 0)
                            g.link->current_gen = n.current_gen;
                        g.host_max_gen = n.host_max_gen;
                    }
                    if (n.bar1_total_mib > 0) {
                        g.rebar = n.bar1_total_mib > 256;
                        g.rebar_source = std::format(L"nvidia-smi: BAR1 {} MiB", n.bar1_total_mib);
                    }
                }
            }
            s_.gpus.push_back(std::move(g));
        }
    }

    // ------------------------------------------------------------------ disks and volumes
    void disks()
    {
        auto pd = query(kStorage, L"SELECT DeviceId, FriendlyName, BusType, MediaType, HealthStatus, FirmwareVersion, Size FROM MSFT_PhysicalDisk", L"Dischi fisici");
        auto dk = query(kStorage, L"SELECT Number, PartitionStyle, IsSystem, IsBoot FROM MSFT_Disk", L"Dischi");
        auto dd = query(kCimV2, L"SELECT Index, PNPDeviceID FROM Win32_DiskDrive", L"Unità disco");
        auto rc = admin_query(kStorage, L"SELECT DeviceId, Wear, PowerOnHours, ReadErrorsTotal, WriteErrorsTotal, Temperature FROM MSFT_StorageReliabilityCounter");
        // MSFT_StorageReliabilityCounter has no DeviceId: it is associated to MSFT_PhysicalDisk.
        // Walk the association per disk instead when the bulk query has no usable key.
        for (const auto& row : pd.rows) {
            DiskInfo d;
            d.number = static_cast<int>(std::wcstol(row.str(L"DeviceId").c_str(), nullptr, 10));
            d.model = trim(row.str(L"FriendlyName"));
            d.firmware = trim(row.str(L"FirmwareVersion"));
            d.size = row.u64(L"Size").value_or(0);
            switch (row.i64(L"BusType").value_or(0)) {
            case 17: d.bus = L"NVMe"; break;
            case 11: d.bus = L"SATA"; break;
            case 7: d.bus = L"USB"; d.usb = true; break;
            case 8: d.bus = L"RAID"; break;
            case 10: d.bus = L"SAS"; break;
            case 12: d.bus = L"SD"; d.usb = true; break;
            case 13: d.bus = L"MMC"; break;
            case 3: d.bus = L"ATA"; break;
            default: d.bus = L"altro"; break;
            }
            switch (row.i64(L"MediaType").value_or(0)) {
            case 3: d.media = L"HDD"; break;
            case 4: d.media = L"SSD"; break;
            case 5: d.media = L"SCM"; break;
            default: d.media = L""; break;
            }
            switch (row.i64(L"HealthStatus").value_or(5)) {
            case 0: d.health = L"Buona"; break;
            case 1: d.health = L"Avviso"; break;
            case 2: d.health = L"Guasto"; break;
            default: d.health = L"Sconosciuta"; break;
            }
            for (const auto& k : dk.rows) {
                if (k.i64(L"Number").value_or(-2) != d.number)
                    continue;
                switch (k.i64(L"PartitionStyle").value_or(0)) {
                case 1: d.partition_style = L"MBR"; break;
                case 2: d.partition_style = L"GPT"; break;
                default: d.partition_style = L"non inizializzato"; break;
                }
                d.system = k.boolean(L"IsSystem").value_or(false) || k.boolean(L"IsBoot").value_or(false);
            }
            for (const auto& w : dd.rows) {
                if (w.i64(L"Index").value_or(-2) == d.number) {
                    d.pnp_id = w.str(L"PNPDeviceID");
                    if (d.bus == L"NVMe") {
                        const std::wstring controller = pci_ancestor(d.pnp_id);
                        if (!controller.empty())
                            d.link = pcie_link(controller);
                    }
                }
            }
            d.reliability = state_of(rc);
            s_.disks.push_back(std::move(d));
        }
        if (rc.ok())
            reliability_per_disk();
        std::sort(s_.disks.begin(), s_.disks.end(), [](const DiskInfo& a, const DiskInfo& b) { return a.number < b.number; });
    }

    void reliability_per_disk()
    {
        for (auto& d : s_.disks) {
            const std::wstring wql = std::format(
                L"ASSOCIATORS OF {{MSFT_PhysicalDisk.ObjectId=\"{}\"}} WHERE ResultClass = MSFT_StorageReliabilityCounter",
                physical_disk_object_id(d.number));
            if (wql.find(L"\"\"") != std::wstring::npos)
                continue;
            auto r = wmi_query(kStorage, wql);
            if (!r.ok() || r.rows.empty())
                continue;
            const auto& c = r.rows[0];
            if (auto w = c.i64(L"Wear"))
                d.wear = static_cast<int>(*w);
            d.power_on_hours = c.u64(L"PowerOnHours");
            d.read_errors = c.u64(L"ReadErrorsTotal");
            d.write_errors = c.u64(L"WriteErrorsTotal");
            if (auto t = c.i64(L"Temperature"); t && *t > 0)
                d.temperature = static_cast<int>(*t);
        }
    }

    std::wstring physical_disk_object_id(int number)
    {
        auto r = wmi_query(kStorage, std::format(L"SELECT ObjectId FROM MSFT_PhysicalDisk WHERE DeviceId = '{}'", number));
        if (!r.ok() || r.rows.empty())
            return {};
        std::wstring id = r.rows[0].str(L"ObjectId");
        // Escape for the WQL object path: backslashes and double quotes.
        std::wstring out;
        for (wchar_t c : id) {
            if (c == L'\\' || c == L'"')
                out += L'\\';
            out += c;
        }
        return out;
    }

    void volumes()
    {
        wchar_t windows_dir[MAX_PATH] = {};
        GetWindowsDirectoryW(windows_dir, MAX_PATH);
        const std::wstring system_letter = std::wstring(windows_dir).substr(0, 2);

        wchar_t drives[512] = {};
        const DWORD len = GetLogicalDriveStringsW(ARRAYSIZE(drives), drives);
        for (const wchar_t* p = drives; p < drives + len && *p; p += wcslen(p) + 1) {
            const UINT type = GetDriveTypeW(p);
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
                continue;
            VolumeInfo v;
            v.letter = std::wstring(p).substr(0, 2);
            v.removable = type == DRIVE_REMOVABLE;
            v.system = _wcsicmp(v.letter.c_str(), system_letter.c_str()) == 0;
            wchar_t label[MAX_PATH] = {}, fs[64] = {};
            if (!GetVolumeInformationW(p, label, MAX_PATH, nullptr, nullptr, nullptr, fs, ARRAYSIZE(fs)))
                continue; // no media
            v.label = label;
            v.fs = fs;
            ULARGE_INTEGER total{}, free{};
            if (GetDiskFreeSpaceExW(p, nullptr, &total, &free)) {
                v.size = total.QuadPart;
                v.free = free.QuadPart;
            }
            if (v.size < 64ull * 1024 * 1024)
                continue; // boot helper partitions (e.g. Rufus UEFI:NTFS)
            wil::unique_hfile h(CreateFileW((L"\\\\.\\" + v.letter).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                            nullptr, OPEN_EXISTING, 0, nullptr));
            if (h) {
                STORAGE_DEVICE_NUMBER sdn{};
                DWORD bytes = 0;
                if (DeviceIoControl(h.get(), IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &sdn, sizeof(sdn), &bytes, nullptr))
                    v.disk_number = static_cast<int>(sdn.DeviceNumber);
            }
            for (auto& d : s_.disks)
                if (d.number == v.disk_number) {
                    d.letters.push_back(v.letter);
                    if (v.system)
                        d.system = true;
                }
            s_.volumes.push_back(std::move(v));
        }
    }

    // ------------------------------------------------------------------ network
    void network()
    {
        auto r = query(L"root\\StandardCimv2", L"SELECT Name, InterfaceDescription, Speed, MediaConnectState, NdisPhysicalMedium, PnPDeviceID, InterfaceGuid, HardwareInterface FROM MSFT_NetAdapter", L"Schede di rete");
        auto adv = query(L"root\\StandardCimv2", L"SELECT Name, ValidDisplayValues FROM MSFT_NetAdapterAdvancedPropertySettingData WHERE RegistryKeyword = '*SpeedDuplex'", L"Velocità di rete");
        const std::vector<WifiLink> wifi = read_wifi();
        for (const auto& row : r.rows) {
            if (!row.boolean(L"HardwareInterface").value_or(false))
                continue;
            const int64_t medium = row.i64(L"NdisPhysicalMedium").value_or(-1);
            if (medium != 9 && medium != 14)
                continue; // only Wi-Fi (native 802.11) and Ethernet (802.3)
            NetInfo n;
            n.name = row.str(L"Name");
            n.description = row.str(L"InterfaceDescription");
            n.pnp_id = row.str(L"PnPDeviceID");
            n.guid = row.str(L"InterfaceGuid");
            n.wifi = medium == 9;
            n.connected = row.i64(L"MediaConnectState").value_or(0) == 1;
            n.link_bps = n.connected ? row.u64(L"Speed").value_or(0) : 0;
            for (const auto& a : adv.rows)
                if (a.str(L"Name") == n.name)
                    for (const auto& value : a.strings(L"ValidDisplayValues"))
                        n.max_bps = std::max(n.max_bps, network_speed_from_text(value));
            if (n.max_bps == 0 && !n.wifi)
                n.max_bps = network_speed_from_text(n.description);
            for (const auto& w : wifi)
                if (_wcsicmp(w.interface_guid.c_str(), n.guid.c_str()) == 0) {
                    n.wifi_standard = w.standard;
                    n.wifi_band = w.band;
                }
            s_.nets.push_back(std::move(n));
        }
    }

    // ------------------------------------------------------------------ firmware and security
    void firmware()
    {
        auto b = query(kCimV2, L"SELECT Manufacturer, SMBIOSBIOSVersion, ReleaseDate FROM Win32_BIOS", L"BIOS");
        if (!b.rows.empty()) {
            s_.firmware.bios_vendor = trim(b.rows[0].str(L"Manufacturer"));
            s_.firmware.bios_version = trim(b.rows[0].str(L"SMBIOSBIOSVersion"));
            s_.firmware.bios_date = cim_date(b.rows[0].str(L"ReleaseDate"));
        }
        FIRMWARE_TYPE ft = FirmwareTypeUnknown;
        if (GetFirmwareType(&ft))
            s_.firmware.uefi = ft == FirmwareTypeUefi;
        if (auto v = reg::get_dword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State", L"UEFISecureBootEnabled"))
            s_.firmware.secure_boot = *v != 0;
        else if (s_.firmware.uefi)
            s_.firmware.secure_boot = false;

        // TPM presence and version without administrator rights (TBS), details with them (WMI).
        TPM_DEVICE_INFO info{};
        if (Tbsi_GetDeviceInfo(sizeof(info), &info) == TBS_SUCCESS) {
            s_.firmware.tpm_present = true;
            s_.firmware.tpm_version = info.tpmVersion == TPM_VERSION_20 ? L"2.0" : (info.tpmVersion == TPM_VERSION_12 ? L"1.2" : L"?");
        }
        auto tpm = admin_query(L"root\\cimv2\\Security\\MicrosoftTpm", L"SELECT IsEnabled_InitialValue, IsActivated_InitialValue FROM Win32_Tpm");
        s_.firmware.tpm_details = state_of(tpm);
        if (!tpm.rows.empty()) {
            s_.firmware.tpm_enabled = tpm.rows[0].boolean(L"IsEnabled_InitialValue");
            s_.firmware.tpm_activated = tpm.rows[0].boolean(L"IsActivated_InitialValue");
        }

        auto dg = query(L"root\\Microsoft\\Windows\\DeviceGuard", L"SELECT VirtualizationBasedSecurityStatus, SecurityServicesRunning, SecurityServicesConfigured FROM Win32_DeviceGuard", L"Sicurezza basata sulla virtualizzazione");
        if (!dg.rows.empty()) {
            const auto& r = dg.rows[0];
            if (auto v = r.i64(L"VirtualizationBasedSecurityStatus"))
                s_.firmware.vbs_status = static_cast<int>(*v);
            const auto running = r.ints(L"SecurityServicesRunning");
            const auto configured = r.ints(L"SecurityServicesConfigured");
            s_.firmware.hvci_running = std::find(running.begin(), running.end(), 2) != running.end();
            s_.firmware.hvci_configured = std::find(configured.begin(), configured.end(), 2) != configured.end();
        }
    }

    void security()
    {
        auto mp = wmi_query(L"root\\Microsoft\\Windows\\Defender", L"SELECT AntivirusEnabled, RealTimeProtectionEnabled, AntivirusSignatureLastUpdated FROM MSFT_MpComputerStatus");
        s_.security.defender_state = state_of(mp);
        if (!mp.rows.empty()) {
            s_.security.defender_enabled = mp.rows[0].boolean(L"AntivirusEnabled");
            s_.security.defender_realtime = mp.rows[0].boolean(L"RealTimeProtectionEnabled");
            s_.security.defender_signatures = cim_date(mp.rows[0].str(L"AntivirusSignatureLastUpdated"));
        }
        auto av = wmi_query(L"root\\SecurityCenter2", L"SELECT displayName, productState FROM AntiVirusProduct");
        for (const auto& r : av.rows) {
            AntivirusInfo a;
            a.name = r.str(L"displayName");
            const auto state = static_cast<uint32_t>(r.i64(L"productState").value_or(0));
            a.enabled = ((state >> 12) & 0xF) == 1;
            a.up_to_date = ((state >> 4) & 0xF) == 0;
            s_.security.antivirus.push_back(std::move(a));
        }
        const std::wstring base = L"SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\";
        const std::wstring policy = L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\";
        auto fw = [&](const wchar_t* profile) -> std::optional<bool> {
            if (auto p = reg::get_dword(HKEY_LOCAL_MACHINE, policy + profile, L"EnableFirewall"))
                return *p != 0;
            if (auto v = reg::get_dword(HKEY_LOCAL_MACHINE, base + profile, L"EnableFirewall"))
                return *v != 0;
            return std::nullopt;
        };
        s_.security.firewall_domain = fw(L"DomainProfile");
        s_.security.firewall_private = fw(L"StandardProfile");
        s_.security.firewall_public = fw(L"PublicProfile");
    }

    // ------------------------------------------------------------------ Windows
    void windows()
    {
        auto& w = s_.windows;
        w.version = read_windows_version();
        wchar_t name[256] = {};
        DWORD len = ARRAYSIZE(name);
        if (GetComputerNameExW(ComputerNameDnsHostname, name, &len))
            w.computer_name = name;

        auto lic = query(kCimV2, L"SELECT Name, Description, LicenseStatus, LicenseStatusReason, ProductKeyChannel FROM SoftwareLicensingProduct WHERE PartialProductKey IS NOT NULL AND ApplicationID = '55c92734-d682-4d71-983e-d6ec3f16059f'", L"Attivazione");
        w.activation_state = state_of(lic);
        if (!lic.rows.empty()) {
            const auto& r = lic.rows[0];
            w.license_status = static_cast<int>(r.i64(L"LicenseStatus").value_or(-1));
            w.license_reason = static_cast<uint32_t>(r.i64(L"LicenseStatusReason").value_or(0));
            w.license_channel = r.str(L"ProductKeyChannel");
            w.license_name = r.str(L"Name");
        } else if (lic.ok()) {
            w.license_status = 0; // no product key at all: not activated
        }

        auto bl = admin_query(L"root\\cimv2\\Security\\MicrosoftVolumeEncryption", L"SELECT DriveLetter, ProtectionStatus, ConversionStatus FROM Win32_EncryptableVolume");
        w.bitlocker_state = state_of(bl);
        for (const auto& r : bl.rows) {
            BitLockerVolume v;
            v.letter = r.str(L"DriveLetter");
            v.protection = static_cast<int>(r.i64(L"ProtectionStatus").value_or(-1));
            v.conversion = static_cast<int>(r.i64(L"ConversionStatus").value_or(-1));
            if (!v.letter.empty())
                w.bitlocker.push_back(std::move(v));
        }

        // System Restore on the Windows volume: listed in SPP\Clients when protection is on.
        wchar_t windows_dir[MAX_PATH] = {};
        GetWindowsDirectoryW(windows_dir, MAX_PATH);
        const std::wstring drive = std::wstring(windows_dir).substr(0, 1);
        long reg_error = 0;
        if (auto clients = reg::get_multi_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SPP\\Clients",
                                                  L"{09F7EDC5-294E-4180-AF6A-FB0E6A0E9513}", &reg_error)) {
            bool on = false;
            for (const auto& c : *clients)
                if (lower(c).find(L"(" + lower(drive) + L"%3a)") != std::wstring::npos)
                    on = true;
            w.system_protection = on;
        } else if (reg_error == ERROR_ACCESS_DENIED) {
            w.system_protection = std::nullopt; // the key is readable only by administrators
        } else {
            w.system_protection = false;
        }
        auto rp = admin_query(L"root\\default", L"SELECT SequenceNumber FROM SystemRestore");
        w.restore_state = state_of(rp);
        if (rp.ok())
            w.restore_points = static_cast<int>(rp.rows.size());

        auto pf = query(kCimV2, L"SELECT Name, AllocatedBaseSize FROM Win32_PageFileUsage", L"File di paging");
        for (const auto& r : pf.rows)
            w.pagefiles.push_back(std::format(L"{} ({} MB)", r.str(L"Name"), r.i64(L"AllocatedBaseSize").value_or(0)));

        w.pending_reboot =
            reg::key_exists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending") ||
            reg::key_exists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired");
        last_update();
    }

    void last_update()
    {
        wil::com_ptr<IUpdateSession> session;
        if (FAILED(CoCreateInstance(CLSID_UpdateSession, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(session.put()))))
            return;
        wil::com_ptr<IUpdateSearcher> searcher;
        if (FAILED(session->CreateUpdateSearcher(searcher.put())))
            return;
        LONG count = 0;
        if (FAILED(searcher->GetTotalHistoryCount(&count)) || count <= 0)
            return;
        wil::com_ptr<IUpdateHistoryEntryCollection> history;
        if (FAILED(searcher->QueryHistory(0, std::min<LONG>(count, 100), history.put())))
            return;
        LONG n = 0;
        history->get_Count(&n);
        DATE best = 0;
        for (LONG i = 0; i < n; ++i) {
            wil::com_ptr<IUpdateHistoryEntry> e;
            if (FAILED(history->get_Item(i, e.put())))
                continue;
            UpdateOperation op{};
            OperationResultCode rc{};
            DATE date = 0;
            e->get_Operation(&op);
            e->get_ResultCode(&rc);
            e->get_Date(&date);
            if (op != uoInstallation || (rc != orcSucceeded && rc != orcSucceededWithErrors) || date <= best)
                continue;
            best = date;
            wil::unique_bstr title;
            if (SUCCEEDED(e->get_Title(&title)) && title)
                s_.windows.last_update_title = title.get();
        }
        if (best > 0) {
            SYSTEMTIME st{};
            if (VariantTimeToSystemTime(best, &st))
                s_.windows.last_update_date = std::format(L"{:04}-{:02}-{:02}", st.wYear, st.wMonth, st.wDay);
        }
    }

    void power_and_misc()
    {
        s_.power = read_power();
        if (s_.power.has_battery)
            s_.laptop = true;
        if (auto v = reg::get_dword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"DisableDeleteNotification"))
            s_.trim_enabled = *v == 0;
        else
            s_.trim_enabled = true; // value absent: Windows default, TRIM on
        if (auto v = reg::get_dword(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled"))
            s_.game_mode = *v != 0;
        s_.hags_mode = reg::get_dword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode");
    }

    // ------------------------------------------------------------------ devices and drivers
    void devices()
    {
        auto r = query(kCimV2, L"SELECT Name, PNPDeviceID, PNPClass, ConfigManagerErrorCode FROM Win32_PnPEntity WHERE ConfigManagerErrorCode <> 0", L"Dispositivi");
        for (const auto& row : r.rows) {
            ProblemDevice d;
            d.error_code = static_cast<int>(row.i64(L"ConfigManagerErrorCode").value_or(0));
            if (d.error_code == 45) // not connected right now: not a problem
                continue;
            d.name = row.str(L"Name");
            d.pnp_id = row.str(L"PNPDeviceID");
            d.device_class = row.str(L"PNPClass");
            if (d.name.empty())
                d.name = d.pnp_id;
            s_.problem_devices.push_back(std::move(d));
        }
    }

    void drivers()
    {
        auto r = query(kCimV2, L"SELECT DeviceName, DeviceClass, DriverVersion, DriverDate, DriverProviderName FROM Win32_PnPSignedDriver WHERE DeviceClass = 'DISPLAY' OR DeviceClass = 'NET' OR DeviceClass = 'MEDIA' OR DeviceClass = 'BLUETOOTH' OR DeviceClass = 'SYSTEM'", L"Driver");
        std::set<std::wstring> seen;
        for (const auto& row : r.rows) {
            const std::wstring provider = trim(row.str(L"DriverProviderName"));
            const std::wstring pl = lower(provider);
            if (pl.empty() || pl.find(L"microsoft") != std::wstring::npos)
                continue; // inbox drivers come with Windows
            const std::wstring cls = lower(row.str(L"DeviceClass"));
            std::wstring category;
            if (cls == L"display") category = L"Scheda video";
            else if (cls == L"net") category = L"Rete";
            else if (cls == L"media") category = L"Audio";
            else if (cls == L"bluetooth") category = L"Bluetooth";
            else if (cls == L"system" && (pl.find(L"advanced micro devices") != std::wstring::npos || pl.find(L"amd") != std::wstring::npos ||
                                         pl.find(L"intel") != std::wstring::npos))
                category = L"Chipset";
            else
                continue;
            DriverInfo d;
            d.category = category;
            d.device = trim(row.str(L"DeviceName"));
            d.provider = provider;
            d.version = row.str(L"DriverVersion");
            d.date = cim_date(row.str(L"DriverDate"));
            d.age_days = days_since(d.date);
            // Chipset packages install many devices with the same version: keep one per version.
            const std::wstring key = category == L"Chipset" ? category + L"|" + d.version : category + L"|" + d.device + L"|" + d.version;
            if (!seen.insert(key).second)
                continue;
            s_.drivers.push_back(std::move(d));
        }
        std::stable_sort(s_.drivers.begin(), s_.drivers.end(), [](const DriverInfo& a, const DriverInfo& b) { return a.category < b.category; });
    }

    // ------------------------------------------------------------------ events
    void events()
    {
        bool any_ok = false, denied = false;
        for (const wchar_t* channel : { L"System", L"Application" }) {
            EventQueryResult r = query_events(channel, 30);
            if (r.error == ERROR_ACCESS_DENIED)
                denied = true;
            else if (r.error && r.events.empty())
                note(std::format(L"Registro {}: lettura non riuscita (errore {})", channel, r.error));
            else
                any_ok = true;
            if (r.truncated)
                note(std::format(L"Registro {}: più di 5000 eventi, letti solo i più recenti", channel));
            for (auto& e : r.events)
                s_.events.push_back(std::move(e));
        }
        std::sort(s_.events.begin(), s_.events.end(), [](const RawEvent& a, const RawEvent& b) { return a.time > b.time; });
        s_.events_state = any_ok ? ReadState::Ok : (denied ? ReadState::NeedsAdmin : ReadState::Failed);

        // Disabled services, to recognize "service could not start because it is disabled".
        wil::unique_schandle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE));
        if (!scm)
            return;
        DWORD needed = 0, count = 0, resume = 0;
        EnumServicesStatusExW(scm.get(), SC_ENUM_PROCESS_INFO, SERVICE_WIN32 | SERVICE_DRIVER, SERVICE_STATE_ALL, nullptr, 0,
                              &needed, &count, &resume, nullptr);
        std::vector<BYTE> buffer(needed + 4096);
        resume = 0;
        if (!EnumServicesStatusExW(scm.get(), SC_ENUM_PROCESS_INFO, SERVICE_WIN32 | SERVICE_DRIVER, SERVICE_STATE_ALL,
                                   buffer.data(), static_cast<DWORD>(buffer.size()), &needed, &count, &resume, nullptr))
            return;
        const auto* list = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
        for (DWORD i = 0; i < count; ++i) {
            wil::unique_schandle svc(OpenServiceW(scm.get(), list[i].lpServiceName, SERVICE_QUERY_CONFIG));
            if (!svc)
                continue;
            DWORD bytes = 0;
            QueryServiceConfigW(svc.get(), nullptr, 0, &bytes);
            std::vector<BYTE> cfg(bytes);
            if (bytes && QueryServiceConfigW(svc.get(), reinterpret_cast<QUERY_SERVICE_CONFIGW*>(cfg.data()), bytes, &bytes)) {
                if (reinterpret_cast<QUERY_SERVICE_CONFIGW*>(cfg.data())->dwStartType == SERVICE_DISABLED) {
                    s_.disabled_services.insert(lower(list[i].lpServiceName));
                    s_.disabled_services.insert(lower(list[i].lpDisplayName));
                }
            }
        }
    }

    const CollectOptions& opt_;
    SystemSnapshot s_;
};

} // namespace

void measure_space(SystemSnapshot& s, const CollectOptions& options)
{
    const ULONGLONG start = GetTickCount64();
    for (auto& v : s.volumes) {
        if (options.cancel && options.cancel->load())
            break;
        if (options.on_step)
            options.on_step(std::format(L"Calcolo dello spazio su {}…", v.letter));
        v.space = measure_volume(v, options.cancel);
    }
    s.timings_ms.emplace_back(L"space", static_cast<int>(GetTickCount64() - start));
}

SystemSnapshot collect_snapshot(const CollectOptions& options)
{
    return Collector(options).run();
}

} // namespace md
