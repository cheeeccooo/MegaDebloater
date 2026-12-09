#pragma once

#include "core/status.h"

#include <imgui.h>

#include <array>
#include <initializer_list>
#include <string>
#include <vector>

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
inline constexpr char32_t kDebloat = 0xE71C;  // Filter
inline constexpr char32_t kSettings = 0xE713;
inline constexpr char32_t kInfo = 0xE946;
inline constexpr char32_t kWarning = 0xE7BA;
inline constexpr char32_t kCheckMark = 0xE73E;
inline constexpr char32_t kFolderOpen = 0xE838;
inline constexpr char32_t kShield = 0xEA18;
inline constexpr char32_t kAdmin = 0xE7EF;
inline constexpr char32_t kChevronDown = 0xE70D;
inline constexpr char32_t kChevronUp = 0xE70E;
inline constexpr char32_t kChevronRight = 0xE76C;
inline constexpr char32_t kRefresh = 0xE72C;
inline constexpr char32_t kSave = 0xE74E;
inline constexpr char32_t kCompare = 0xE8AB;
inline constexpr char32_t kOpenExternal = 0xE8A7;
inline constexpr char32_t kMonitor = 0xE9D9;      // Diagnostic (pulse)
inline constexpr char32_t kLock = 0xE72E;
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
// Text-only button for actions repeated on every row of a list: no fill and no edge until hovered.
bool ghost_button(const char* label);

// Sidebar entry: rounded highlight, accent pill when selected, icon and label.
bool nav_item(const char* id, char32_t code_point, const char* label, bool selected);

// Title inside a card (semibold, subtitle size).
void card_title(const char* text);

// Dot colour of a status: green, orange, grey.
ImVec4 status_color(Status s);

// Row of text tabs with an accent underline under the current one. Returns true when it changes.
bool tab_bar(const char* id, const std::vector<std::string>& labels, int& current);

// 30 small bars, one per day, oldest on the left; days with events are taller and coloured.
void timeline(const char* id, const std::array<int, 30>& per_day, const ImVec4& color, ImVec2 size);

struct BarSegment {
    double fraction = 0;   // of the whole bar
    ImVec4 color;
    std::string label;     // drawn inside when it fits
};
// Rounded bar split into segments; what is left on the right is free space, hatched.
void segment_bar(const char* id, const std::vector<BarSegment>& segments, float height);

// Small coloured square (or hatched) followed by a label, on the same line as what follows.
void legend_item(const ImVec4& color, const char* label, bool hatched = false);

// Clickable full-width row: status dot, title on the left, value on the right (both wrap),
// chevron. Returns true when clicked. `value_color` defaults to the secondary text colour.
bool expandable_row(const char* id, const ImVec4& dot, const char* title, const char* value, bool expanded,
                    const ImVec4& value_color = ImVec4(0, 0, 0, 0));

// Heading for a block inside an expanded row ("Cosa significa").
void small_heading(const char* text);

// ---------------------------------------------------------------- details of an expanded row
// One look for every expanded row: an inset panel with its own padding, small uppercase labels for
// its sections, readable text for the explanation, smaller text for technical things, notes with
// an icon. Pair begin_details with end_details.
void begin_details(const char* id);
void end_details();
void detail_label(const char* text);       // «COSA FA», «IN WINDOWS»: small, uppercase, tertiary
void detail_text(const char* text);        // the explanation: secondary, wrapped
void detail_code(const char* text);        // a path, a registry value, a command: small, tertiary
void detail_gap();                         // space between two sections

enum class NoteKind { Info, Warning, Danger, Ok };
// A short note with its icon: ⓘ blue, ⚠ orange, red for risks, ✓ green.
void note(NoteKind kind, const char* text);

// An explanation of a page or a card: ⓘ and secondary text (instead of loose grey lines).
void hint(const char* text);

// Small pill label (small font, tinted background) drawn at `pos` with the draw list; returns its width.
float draw_badge(ImVec2 pos, const char* text, const ImVec4& color);
ImVec2 badge_size(const char* text);

// A modal dialog: centered, dimmed background, its title (the part of `id` before "##") drawn
// large inside. Call ImGui::EndPopup() when it returns true, like BeginPopupModal.
bool begin_modal(const char* id);

// Checkbox: filled with the accent and a white mark when checked, outlined when not.
bool checkbox(const char* label, bool* value);

// On/off switch, as tall as a frame. Flips *on and returns true when clicked.
bool toggle_switch(const char* id, bool* on);
float toggle_switch_width();

} // namespace md::ui
