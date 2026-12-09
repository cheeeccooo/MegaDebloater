#pragma once

#include <imgui.h>

namespace md::ui {

// Dark-only Fluent palette (plan, 3 "Stile visivo").
namespace color {
inline constexpr ImVec4 rgb(int r, int g, int b, int a = 255) { return { r / 255.f, g / 255.f, b / 255.f, a / 255.f }; }

// Slightly cool dark greys: the content is darkest, the sidebar a step lighter, cards above both.
inline constexpr ImVec4 kBackground = rgb(16, 17, 20);
inline constexpr ImVec4 kSidebar = rgb(22, 23, 27);
inline constexpr ImVec4 kCard = rgb(27, 28, 33);
inline constexpr ImVec4 kCardHover = rgb(35, 37, 43);
inline constexpr ImVec4 kBorder = rgb(45, 47, 55);
inline constexpr ImVec4 kControl = rgb(34, 36, 42);          // checkboxes, fields, combos
inline constexpr ImVec4 kInset = rgb(21, 22, 27);            // the panel under an expanded row
inline constexpr ImVec4 kControlBorder = rgb(66, 70, 82);
inline constexpr ImVec4 kNavHover = rgb(255, 255, 255, 12);
inline constexpr ImVec4 kNavSelected = rgb(76, 141, 255, 38); // accent-tinted: the current page

inline constexpr ImVec4 kText = rgb(240, 242, 246);
inline constexpr ImVec4 kTextSecondary = rgb(186, 190, 200);  // readable on cards (was too dark)
inline constexpr ImVec4 kTextTertiary = rgb(142, 148, 160);

inline constexpr ImVec4 kAccent = rgb(66, 133, 255);         // primary buttons
inline constexpr ImVec4 kAccentHover = rgb(96, 155, 255);
inline constexpr ImVec4 kAccentPressed = rgb(50, 112, 228);
inline constexpr ImVec4 kAccentText = rgb(128, 180, 255);    // accent used on text and the nav pill

inline constexpr ImVec4 kOk = rgb(88, 204, 122);             // green: "a posto"
inline constexpr ImVec4 kAttention = rgb(255, 160, 72);      // orange: "da sistemare", "da guardare"
inline constexpr ImVec4 kRemovable = rgb(245, 202, 82);      // yellow: "si può togliere"
inline constexpr ImVec4 kWarning = rgb(245, 202, 82);        // yellow: "avviso", less than "da sistemare"
inline constexpr ImVec4 kInfo = rgb(142, 148, 160);          // gray: informational
inline constexpr ImVec4 kDanger = rgb(255, 110, 110);        // red: "Avanzato" badge
} // namespace color

// Current DPI scale (1.0 = 96 DPI). Every hard-coded size in the UI goes through px().
float dpi_scale();
inline float px(float logical) { return logical * dpi_scale(); }

// Rebuilds ImGui's style for the given DPI scale. Call between frames.
void apply_theme(float scale);

} // namespace md::ui
