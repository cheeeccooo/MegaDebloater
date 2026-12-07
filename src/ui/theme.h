#pragma once

#include <imgui.h>

namespace md::ui {

// Dark-only Fluent palette (plan, 3 "Stile visivo").
namespace color {
inline constexpr ImVec4 rgb(int r, int g, int b, int a = 255) { return { r / 255.f, g / 255.f, b / 255.f, a / 255.f }; }

inline constexpr ImVec4 kBackground = rgb(20, 20, 22);       // almost black
inline constexpr ImVec4 kSidebar = rgb(20, 20, 22);
inline constexpr ImVec4 kCard = rgb(32, 32, 35);
inline constexpr ImVec4 kCardHover = rgb(40, 40, 44);
inline constexpr ImVec4 kBorder = rgb(50, 50, 55);
inline constexpr ImVec4 kNavHover = rgb(255, 255, 255, 14);
inline constexpr ImVec4 kNavSelected = rgb(255, 255, 255, 22);

inline constexpr ImVec4 kText = rgb(242, 242, 242);
inline constexpr ImVec4 kTextSecondary = rgb(165, 165, 170);
inline constexpr ImVec4 kTextTertiary = rgb(118, 118, 124);

inline constexpr ImVec4 kAccent = rgb(56, 132, 255);         // primary buttons
inline constexpr ImVec4 kAccentHover = rgb(82, 150, 255);
inline constexpr ImVec4 kAccentPressed = rgb(40, 108, 220);
inline constexpr ImVec4 kAccentText = rgb(110, 175, 255);    // accent used on text and the nav pill

inline constexpr ImVec4 kOk = rgb(108, 203, 95);             // green: "a posto"
inline constexpr ImVec4 kAttention = rgb(247, 162, 59);      // orange: "da sistemare", "da guardare"
inline constexpr ImVec4 kRemovable = rgb(242, 201, 76);      // yellow: "si può togliere"
inline constexpr ImVec4 kWarning = rgb(242, 201, 76);        // yellow: "avviso", less than "da sistemare"
inline constexpr ImVec4 kInfo = rgb(130, 130, 136);          // gray: informational
inline constexpr ImVec4 kDanger = rgb(255, 99, 99);          // red: "Avanzato" badge
} // namespace color

// Current DPI scale (1.0 = 96 DPI). Every hard-coded size in the UI goes through px().
float dpi_scale();
inline float px(float logical) { return logical * dpi_scale(); }

// Rebuilds ImGui's style for the given DPI scale. Call between frames.
void apply_theme(float scale);

} // namespace md::ui
