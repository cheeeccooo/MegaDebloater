#pragma once

#include <optional>
#include <string>

namespace md {

struct PowerInfo {
    std::wstring scheme_guid;     // lower-case, no braces
    std::wstring scheme_name;     // friendly name in the language of Windows
    std::wstring scheme_kind;     // "balanced", "high", "ultimate", "saver" or "custom"
    std::optional<unsigned> boost_ac, boost_dc;          // processor performance boost mode (0 = off)
    std::optional<unsigned> boost_default_ac, boost_default_dc;  // Windows default of the scheme's personality
    std::optional<unsigned> sleep_ac_s, sleep_dc_s;      // seconds, 0 = never
    std::optional<unsigned> display_ac_s, display_dc_s;  // seconds, 0 = never
    bool hibernate_supported = false;
    bool hibernate_enabled = false; // hiberfil.sys present
    std::optional<bool> fast_startup; // HiberbootEnabled (needs hibernation to work)
    bool has_battery = false;
    int battery_percent = -1;
    bool on_ac = true;
};

PowerInfo read_power();

} // namespace md
