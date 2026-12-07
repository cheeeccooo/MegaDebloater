#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace md {

struct DisplayInfo {
    std::wstring name;            // monitor friendly name (EDID), e.g. "LG ULTRAWIDE"
    std::wstring device_path;     // \\?\DISPLAY#GSM7785#...
    std::wstring gdi_name;        // \\.\DISPLAY1
    std::wstring connection;      // "DisplayPort", "HDMI", "Interno", ...
    bool is_hdmi = false;
    bool is_internal = false;
    int width = 0, height = 0;    // current resolution
    double refresh_hz = 0;        // current refresh (exact, e.g. 159.96)
    int max_refresh_hz = 0;       // highest mode offered at the current resolution
    int native_width = 0, native_height = 0; // largest mode offered
    bool hdr_supported = false;
    bool hdr_enabled = false;
    int edid_max_hz = 0;          // EDID range limits (max vertical rate), 0 if unknown
};

// Active displays via QueryDisplayConfig + EnumDisplaySettingsEx + EDID.
std::vector<DisplayInfo> read_displays();

// Max vertical rate from an EDID block (range limits descriptor 0xFD); 0 if absent. Pure, for tests.
int edid_max_vertical_hz(const std::vector<uint8_t>& edid);

} // namespace md
