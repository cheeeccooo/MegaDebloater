#pragma once

#include <imgui.h>

#include <string>

namespace md::ui {

// Base sizes in pixels at 96 DPI; ImGui applies style.FontScaleDpi on top.
namespace font_size {
inline constexpr float kSmall = 13.0f;
inline constexpr float kBody = 15.0f;
inline constexpr float kSubtitle = 18.0f;
inline constexpr float kTitle = 28.0f;
inline constexpr float kBigNumber = 36.0f;
} // namespace font_size

struct Fonts {
    ImFont* body = nullptr;      // Segoe UI Variable, fallback Segoe UI, + icons merged
    ImFont* semibold = nullptr;  // Segoe UI Semibold, + icons merged (titles, numbers)
    std::wstring body_file;      // file names actually loaded, for the log and Settings
    std::wstring semibold_file;
    std::wstring icon_file;
};

// Loads the system fonts from %WINDIR%\Fonts into the ImGui atlas.
// Glyphs are rasterized on demand (ImGui >= 1.92), so every Italian letter and symbol
// (→ · … €) is available without glyph ranges. Missing fonts fall back to ImGui's own.
const Fonts& load_fonts();
const Fonts& fonts();

} // namespace md::ui
