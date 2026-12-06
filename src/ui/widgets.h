#pragma once

#include <imgui.h>

#include <string>

namespace md::ui {

// Segoe Fluent Icons / Segoe MDL2 Assets code points (present in both fonts).
namespace icon {
inline constexpr char32_t kHome = 0xE80F;
inline constexpr char32_t kBroom = 0xEA99;
inline constexpr char32_t kHardDrive = 0xEDA2;
inline constexpr char32_t kAllApps = 0xE71D;
inline constexpr char32_t kHealth = 0xE95E;
inline constexpr char32_t kMail = 0xE715;
inline constexpr char32_t kChecklist = 0xE9D5;
inline constexpr char32_t kHistory = 0xE81C;
inline constexpr char32_t kSettings = 0xE713;
inline constexpr char32_t kInfo = 0xE946;
inline constexpr char32_t kWarning = 0xE7BA;
inline constexpr char32_t kCheckMark = 0xE73E;
inline constexpr char32_t kFolderOpen = 0xE838;
inline constexpr char32_t kShield = 0xEA18;
inline constexpr char32_t kAdmin = 0xE7EF;
} // namespace icon

// UTF-8 encoding of a single code point, for ImGui text.
std::string glyph(char32_t code_point);

// Page title (large, semibold) and a one-line explanation below it.
void page_header(const char* title, const char* subtitle);

// Rounded card with a thin border, as wide as the current item width (the page content width);
// its height adapts to what is drawn inside.
void begin_card(const char* id, const ImVec4& background = ImVec4(0, 0, 0, 0));
void end_card();

// Status dot aligned with the text line that follows on the same row.
void status_dot(const ImVec4& color);

// Icon followed by text on the same line.
void icon_text(char32_t code_point, const ImVec4& icon_color, const char* text);

void text_secondary(const char* text);  // wrapped, secondary color
void text_tertiary(const char* text);   // wrapped, tertiary color

bool primary_button(const char* label);
bool secondary_button(const char* label);

// Sidebar entry: rounded highlight, accent pill when selected, icon and label.
bool nav_item(const char* id, char32_t code_point, const char* label, bool selected);

} // namespace md::ui
