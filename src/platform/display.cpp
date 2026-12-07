#include "platform/display.h"

#include "platform/registry.h"

#include <windows.h>

#include <cmath>

namespace md {
namespace {

std::wstring connection_name(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY t, bool& hdmi, bool& internal)
{
    hdmi = false;
    internal = false;
    switch (t) {
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HDMI: hdmi = true; return L"HDMI";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EXTERNAL: return L"DisplayPort";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED: internal = true; return L"DisplayPort interno";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DVI: return L"DVI";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HD15: return L"VGA";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EXTERNAL: return L"UDI";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED: internal = true; return L"UDI interno";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS: internal = true; return L"LVDS interno";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_MIRACAST: return L"Miracast";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INDIRECT_WIRED: return L"Indiretto";
    case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL: internal = true; return L"Interno";
    default: return L"Sconosciuto";
    }
}

// \\?\DISPLAY#GSM7785#5&82a0776&0&UID4353#{e6f07b5f-...} -> DISPLAY\GSM7785\5&82a0776&0&UID4353
std::wstring instance_from_path(const std::wstring& path)
{
    std::wstring s = path;
    if (s.rfind(L"\\\\?\\", 0) == 0)
        s = s.substr(4);
    const size_t guid = s.find(L"#{");
    if (guid != std::wstring::npos)
        s = s.substr(0, guid);
    for (auto& c : s)
        if (c == L'#')
            c = L'\\';
    return s;
}

} // namespace

int edid_max_vertical_hz(const std::vector<uint8_t>& edid)
{
    if (edid.size() < 128)
        return 0;
    for (size_t off = 54; off + 18 <= 126; off += 18) {
        const uint8_t* d = edid.data() + off;
        if (d[0] == 0 && d[1] == 0 && d[2] == 0 && d[3] == 0xFD) {
            int max_v = d[6];
            if (d[4] & 0x02) // byte 4 bit 1: +255 offset to max vertical rate
                max_v += 255;
            return max_v;
        }
    }
    return 0;
}

std::vector<DisplayInfo> read_displays()
{
    std::vector<DisplayInfo> out;
    UINT32 path_count = 0, mode_count = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS)
        return out;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS)
        return out;
    paths.resize(path_count);

    for (const auto& p : paths) {
        DisplayInfo d;
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = p.targetInfo.adapterId;
        target.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS) {
            d.name = target.monitorFriendlyDeviceName;
            d.device_path = target.monitorDevicePath;
        }
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = p.sourceInfo.adapterId;
        source.header.id = p.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS)
            d.gdi_name = source.viewGdiDeviceName;

        d.connection = connection_name(p.targetInfo.outputTechnology, d.is_hdmi, d.is_internal);
        const auto& rate = p.targetInfo.refreshRate;
        if (rate.Denominator)
            d.refresh_hz = static_cast<double>(rate.Numerator) / rate.Denominator;

        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
        color.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
        color.header.size = sizeof(color);
        color.header.adapterId = p.targetInfo.adapterId;
        color.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS) {
            d.hdr_supported = color.advancedColorSupported;
            d.hdr_enabled = color.advancedColorEnabled;
        }

        if (!d.gdi_name.empty()) {
            DEVMODEW cur{};
            cur.dmSize = sizeof(cur);
            if (EnumDisplaySettingsExW(d.gdi_name.c_str(), ENUM_CURRENT_SETTINGS, &cur, 0)) {
                d.width = static_cast<int>(cur.dmPelsWidth);
                d.height = static_cast<int>(cur.dmPelsHeight);
            }
            DEVMODEW m{};
            m.dmSize = sizeof(m);
            for (DWORD i = 0; EnumDisplaySettingsExW(d.gdi_name.c_str(), i, &m, 0); ++i) {
                if (static_cast<int>(m.dmPelsWidth) == d.width && static_cast<int>(m.dmPelsHeight) == d.height)
                    d.max_refresh_hz = std::max(d.max_refresh_hz, static_cast<int>(m.dmDisplayFrequency));
                if (static_cast<long long>(m.dmPelsWidth) * m.dmPelsHeight >
                    static_cast<long long>(d.native_width) * d.native_height) {
                    d.native_width = static_cast<int>(m.dmPelsWidth);
                    d.native_height = static_cast<int>(m.dmPelsHeight);
                }
            }
        }

        if (!d.device_path.empty()) {
            const std::wstring key = L"SYSTEM\\CurrentControlSet\\Enum\\" + instance_from_path(d.device_path) + L"\\Device Parameters";
            if (auto edid = reg::get_binary(HKEY_LOCAL_MACHINE, key, L"EDID"))
                d.edid_max_hz = edid_max_vertical_hz(*edid);
        }
        out.push_back(std::move(d));
    }
    return out;
}

} // namespace md
