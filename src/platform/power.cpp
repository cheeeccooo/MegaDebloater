#include "platform/power.h"

#include "platform/registry.h"

#include <windows.h>
#include <powrprof.h>
#include <initguid.h>

#include <format>

#pragma comment(lib, "powrprof")

namespace md {
namespace {

// Processor performance boost mode (not in the SDK headers as a named GUID).
// {be337238-0d82-4146-a960-4f3749d470c7}
DEFINE_GUID(kPerfBoostMode, 0xbe337238, 0x0d82, 0x4146, 0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7);

std::wstring guid_text(const GUID& g)
{
    return std::format(L"{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", g.Data1, g.Data2,
                       g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6],
                       g.Data4[7]);
}

std::optional<unsigned> read_index(const GUID* scheme, const GUID& sub, const GUID& setting, bool ac)
{
    DWORD value = 0;
    const DWORD rc = ac ? PowerReadACValueIndex(nullptr, scheme, &sub, &setting, &value)
                        : PowerReadDCValueIndex(nullptr, scheme, &sub, &setting, &value);
    if (rc != ERROR_SUCCESS)
        return std::nullopt;
    return value;
}

// Windows default of a setting for a base scheme (Balanced, High performance, Power saver);
// custom schemes take the defaults of Balanced.
std::optional<unsigned> read_default(const GUID* scheme, const GUID& sub, const GUID& setting, bool ac)
{
    const GUID* personality = &GUID_TYPICAL_POWER_SAVINGS;
    if (IsEqualGUID(*scheme, GUID_MIN_POWER_SAVINGS))
        personality = &GUID_MIN_POWER_SAVINGS;
    else if (IsEqualGUID(*scheme, GUID_MAX_POWER_SAVINGS))
        personality = &GUID_MAX_POWER_SAVINGS;
    DWORD value = 0;
    const DWORD rc = ac ? PowerReadACDefaultIndex(nullptr, personality, &sub, &setting, &value)
                        : PowerReadDCDefaultIndex(nullptr, personality, &sub, &setting, &value);
    if (rc != ERROR_SUCCESS)
        return std::nullopt;
    return value;
}

} // namespace

PowerInfo read_power()
{
    PowerInfo p;
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) == ERROR_SUCCESS && active) {
        p.scheme_guid = guid_text(*active);
        DWORD size = 0;
        if (PowerReadFriendlyName(nullptr, active, nullptr, nullptr, nullptr, &size) == ERROR_SUCCESS && size) {
            std::wstring name(size / sizeof(wchar_t), L'\0');
            if (PowerReadFriendlyName(nullptr, active, nullptr, nullptr, reinterpret_cast<UCHAR*>(name.data()), &size) == ERROR_SUCCESS) {
                while (!name.empty() && name.back() == L'\0')
                    name.pop_back();
                p.scheme_name = name;
            }
        }
        if (IsEqualGUID(*active, GUID_TYPICAL_POWER_SAVINGS))
            p.scheme_kind = L"balanced";
        else if (IsEqualGUID(*active, GUID_MIN_POWER_SAVINGS))
            p.scheme_kind = L"high";
        else if (IsEqualGUID(*active, GUID_MAX_POWER_SAVINGS))
            p.scheme_kind = L"saver";
        else if (p.scheme_guid == L"e9a42b02-d5df-448d-aa00-03f14749eb61")
            p.scheme_kind = L"ultimate";
        else
            p.scheme_kind = L"custom";

        p.boost_ac = read_index(active, GUID_PROCESSOR_SETTINGS_SUBGROUP, kPerfBoostMode, true);
        p.boost_dc = read_index(active, GUID_PROCESSOR_SETTINGS_SUBGROUP, kPerfBoostMode, false);
        p.boost_default_ac = read_default(active, GUID_PROCESSOR_SETTINGS_SUBGROUP, kPerfBoostMode, true);
        p.boost_default_dc = read_default(active, GUID_PROCESSOR_SETTINGS_SUBGROUP, kPerfBoostMode, false);
        p.sleep_ac_s = read_index(active, GUID_SLEEP_SUBGROUP, GUID_STANDBY_TIMEOUT, true);
        p.sleep_dc_s = read_index(active, GUID_SLEEP_SUBGROUP, GUID_STANDBY_TIMEOUT, false);
        p.display_ac_s = read_index(active, GUID_VIDEO_SUBGROUP, GUID_VIDEO_POWERDOWN_TIMEOUT, true);
        p.display_dc_s = read_index(active, GUID_VIDEO_SUBGROUP, GUID_VIDEO_POWERDOWN_TIMEOUT, false);
        LocalFree(active);
    }

    SYSTEM_POWER_CAPABILITIES caps{};
    if (GetPwrCapabilities(&caps)) {
        p.hibernate_supported = caps.SystemS4 != FALSE;
        p.hibernate_enabled = caps.SystemS4 && caps.HiberFilePresent;
    }
    if (auto v = reg::get_dword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"HiberbootEnabled"))
        p.fast_startup = *v != 0;

    SYSTEM_POWER_STATUS st{};
    if (GetSystemPowerStatus(&st)) {
        p.has_battery = !(st.BatteryFlag & 128) && st.BatteryFlag != 255;
        if (p.has_battery && st.BatteryLifePercent <= 100)
            p.battery_percent = st.BatteryLifePercent;
        p.on_ac = st.ACLineStatus != 0;
    }
    return p;
}

} // namespace md
