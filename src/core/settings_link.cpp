#include "core/settings_link.h"

#include <array>
#include <cwctype>

namespace md {
namespace {

constexpr std::array<SettingsCommand, 11> kCommands = { {
    { L"folder-options:general", L"rundll32.exe", L"shell32.dll,Options_RunDLL 0" },
    { L"folder-options:view", L"rundll32.exe", L"shell32.dll,Options_RunDLL 7" },
    { L"power-options:plans", L"control.exe", L"/name Microsoft.PowerOptions" },
    { L"power-options:buttons", L"control.exe", L"/name Microsoft.PowerOptions /page pageGlobalSettings" },
    { L"power-options:advanced", L"control.exe", L"powercfg.cpl,,3" },
    { L"mouse:pointer", L"control.exe", L"main.cpl,,2" },
    { L"system-protection", L"SystemPropertiesProtection.exe", L"" },
    { L"device-manager", L"devmgmt.msc", L"" },
    { L"services", L"services.msc", L"" },
    { L"task-scheduler", L"taskschd.msc", L"" },
    { L"task-manager", L"taskmgr.exe", L"" },
} };

bool starts_with(const std::wstring& s, const wchar_t* prefix)
{
    return s.rfind(prefix, 0) == 0;
}

bool uri_text_ok(const std::wstring& s)
{
    for (wchar_t c : s)
        if (!(std::iswalnum(c) || c == L'-' || c == L':' || c == L'/' || c == L'_' || c == L'.'))
            return false;
    return true;
}

} // namespace

const SettingsCommand* settings_command(const std::wstring& link)
{
    for (const auto& c : kCommands)
        if (link == c.id)
            return &c;
    return nullptr;
}

bool valid_settings_link(const std::wstring& link)
{
    if (settings_command(link))
        return true;
    const bool scheme = (starts_with(link, L"ms-settings:") && link.size() > 12) || (starts_with(link, L"windowsdefender://") && link.size() > 18);
    return scheme && uri_text_ok(link);
}

std::wstring check_settings_link(const std::wstring& id)
{
    struct Rule {
        const wchar_t* id;      // exact id, or a prefix ending with ':' or '.'
        const wchar_t* suffix;  // for prefixed ids: the end of the id ("" = any)
        const wchar_t* link;
    };
    static constexpr Rule kRules[] = {
        { L"cpu.boost", L"", L"power-options:advanced" },
        { L"cpu.virtualization", L"", L"windowsdefender://coreisolation" },
        { L"gpu.hags", L"", L"ms-settings:display-advancedgraphics" },
        { L"display:", L".mode", L"ms-settings:display" },
        { L"display:", L".refresh", L"ms-settings:advanceddisplay" },
        { L"display:", L".hdr", L"ms-settings:display-hdr" },
        { L"net:", L"", L"ms-settings:network-advancedsettings" },
        { L"disk.trim", L"", L"" },
        { L"fw.secureboot", L"", L"windowsdefender://devicesecurity" },
        { L"fw.tpm", L"", L"windowsdefender://devicesecurity" },
        { L"fw.vbs", L"", L"windowsdefender://coreisolation" },
        { L"devices.", L"", L"device-manager" },
        { L"device:", L"", L"device-manager" },
        { L"power.scheme", L"", L"power-options:plans" },
        { L"power.sleep", L"", L"ms-settings:powersleep" },
        { L"power.display", L"", L"ms-settings:powersleep" },
        { L"power.hibernate", L"", L"power-options:buttons" },
        { L"power.faststartup", L"", L"power-options:buttons" },
        { L"power.battery", L"", L"ms-settings:batterysaver" },
        { L"win.activation", L"", L"ms-settings:activation" },
        { L"win.bitlocker", L"", L"ms-settings:deviceencryption" },
        { L"win.update", L"", L"ms-settings:windowsupdate" },
        { L"win.reboot", L"", L"ms-settings:windowsupdate" },
        { L"win.restore", L"", L"system-protection" },
        { L"win.version", L"", L"ms-settings:about" },
        { L"game.mode", L"", L"ms-settings:gaming-gamemode" },
        { L"sec.antivirus", L"", L"windowsdefender://threat" },
        { L"sec.firewall", L"", L"windowsdefender://network" },
    };
    for (const auto& r : kRules) {
        const std::wstring prefix = r.id;
        const bool is_prefix = prefix.back() == L':' || prefix.back() == L'.';
        if (is_prefix ? (starts_with(id, r.id) && (r.suffix[0] == 0 || id.ends_with(r.suffix))) : id == prefix)
            return r.link;
    }
    return {};
}

} // namespace md
