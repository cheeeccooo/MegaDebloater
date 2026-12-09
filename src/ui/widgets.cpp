#include "ui/widgets.h"

#include "ui/fonts.h"
#include "platform/strings.h"
#include "ui/theme.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace md::ui {

std::string glyph(char32_t cp)
{
    std::string out;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return out;
}

void page_header(const char* title, const char* subtitle)
{
    ImGui::PushFont(fonts().semibold, font_size::kTitle);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (subtitle && *subtitle) {
        ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
        ImGui::TextWrapped("%s", subtitle);
        ImGui::PopStyleColor();
    }
    ImGui::Dummy({ 0, px(16) });
}

void begin_card(const char* id, const ImVec4& background)
{
    const bool custom = background.w > 0.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, custom ? background : color::kCard);
    ImGui::PushStyleColor(ImGuiCol_Border, color::kBorder);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(22), px(18) });
    ImGui::BeginChild(id, { ImGui::CalcItemWidth(), 0 },
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
}

void end_card()
{
    ImGui::EndChild();
    ImGui::Dummy({ 0, px(6) });
}

void status_dot(const ImVec4& col)
{
    const float size = ImGui::GetFontSize();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float radius = px(4.5f);
    ImGui::GetWindowDrawList()->AddCircleFilled({ pos.x + radius, pos.y + size * 0.5f + px(1) }, radius,
                                                ImGui::GetColorU32(col));
    ImGui::Dummy({ radius * 2.0f, size });
    ImGui::SameLine(0, px(10));
}

void icon_text(char32_t cp, const ImVec4& icon_color, const char* text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, icon_color);
    ImGui::TextUnformatted(glyph(cp).c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine(0, px(10));
    ImGui::TextUnformatted(text);
}

void text_secondary(const char* text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void text_tertiary(const char* text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextTertiary);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

bool primary_button(const char* label)
{
    ImGui::PushStyleColor(ImGuiCol_Button, color::kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color::kAccentHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, color::kAccentPressed);
    ImGui::PushStyleColor(ImGuiCol_Border, color::kAccent);
    ImGui::PushStyleColor(ImGuiCol_Text, color::rgb(255, 255, 255));
    const bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor(5);
    return pressed;
}

bool secondary_button(const char* label)
{
    return ImGui::Button(label);
}

bool ghost_button(const char* label)
{
    ImGui::PushStyleColor(ImGuiCol_Button, color::rgb(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color::rgb(255, 255, 255, 22));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, color::rgb(255, 255, 255, 12));
    ImGui::PushStyleColor(ImGuiCol_Border, color::rgb(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, color::kAccentText);
    const bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor(5);
    return pressed;
}

bool nav_item(const char* id, char32_t cp, const char* label, bool selected)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size = { ImGui::GetContentRegionAvail().x, px(40) };
    const bool pressed = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 end = { pos.x + size.x, pos.y + size.y };
    if (selected || hovered) {
        ImVec4 bg = selected ? color::kNavSelected : color::kNavHover;
        if (held)
            bg.w *= 0.7f;
        dl->AddRectFilled(pos, end, ImGui::GetColorU32(bg), px(8));
    }
    if (selected) {
        const float pill_h = px(18);
        const float cy = pos.y + size.y * 0.5f;
        dl->AddRectFilled({ pos.x + px(1), cy - pill_h * 0.5f }, { pos.x + px(4), cy + pill_h * 0.5f },
                          ImGui::GetColorU32(color::kAccentText), px(2));
    }

    const float font = ImGui::GetFontSize();
    const float ty = pos.y + (size.y - font) * 0.5f;
    const std::string icon_utf8 = glyph(cp);
    dl->AddText({ pos.x + px(16), ty }, ImGui::GetColorU32(selected ? color::kAccentText : color::kTextSecondary), icon_utf8.c_str());
    ImGui::PushFont(selected ? fonts().semibold : nullptr, 0.0f);
    dl->AddText({ pos.x + px(48), ty }, ImGui::GetColorU32(selected ? color::kText : color::kTextSecondary), label);
    ImGui::PopFont();
    return pressed;
}

void card_title(const char* text)
{
    ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
    ImGui::Dummy({ 0, px(4) });
}

ImVec4 status_color(Status s)
{
    switch (s) {
    case Status::Ok: return color::kOk;
    case Status::Attention: return color::kAttention;
    case Status::Warning: return color::kWarning;
    default: return color::kInfo;
    }
}

bool tab_bar(const char* id, const std::vector<std::string>& labels, int& current)
{
    ImGui::PushID(id);
    bool changed = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float gap = px(28);
    const float underline = px(3);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float line_h = ImGui::GetTextLineHeight();
    float x = origin.x;
    for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
        const bool selected = i == current;
        ImGui::PushFont(selected ? fonts().semibold : nullptr, 0.0f);
        const ImVec2 size = ImGui::CalcTextSize(labels[i].c_str());
        ImGui::SetCursorScreenPos({ x, origin.y });
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##tab", { size.x, line_h + px(12) })) {
            changed = current != i;
            current = i;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        const ImVec4 col = selected ? color::kText : (hovered ? color::kText : color::kTextSecondary);
        dl->AddText({ x, origin.y }, ImGui::GetColorU32(col), labels[i].c_str());
        if (selected)
            dl->AddRectFilled({ x, origin.y + line_h + px(6) }, { x + size.x, origin.y + line_h + px(6) + underline },
                              ImGui::GetColorU32(color::kAccentText), underline * 0.5f);
        ImGui::PopFont();
        x += size.x + gap;
    }
    // Thin line under the whole bar.
    const float y = origin.y + line_h + px(6) + underline;
    dl->AddLine({ origin.x, y }, { origin.x + ImGui::CalcItemWidth(), y }, ImGui::GetColorU32(color::kBorder), px(1));
    ImGui::SetCursorScreenPos({ origin.x, y + px(14) });
    ImGui::Dummy({ 0, 0 });
    ImGui::PopID();
    return changed;
}

void timeline(const char* id, const std::array<int, 30>& per_day, const ImVec4& col, ImVec2 size)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(size);
    (void)id;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int n = static_cast<int>(per_day.size());
    const float gap = px(2);
    const float w = (size.x - gap * (n - 1)) / n;
    int max_count = 1;
    for (int v : per_day)
        max_count = std::max(max_count, v);
    for (int i = 0; i < n; ++i) {
        const float x0 = pos.x + i * (w + gap);
        const int v = per_day[static_cast<size_t>(i)];
        if (v == 0) {
            const float h = px(3);
            dl->AddRectFilled({ x0, pos.y + size.y - h }, { x0 + w, pos.y + size.y }, ImGui::GetColorU32(color::kBorder), px(1));
        } else {
            // At least 40% of the height, so a single event is clearly visible.
            const float h = size.y * (0.4f + 0.6f * static_cast<float>(v) / static_cast<float>(max_count));
            dl->AddRectFilled({ x0, pos.y + size.y - h }, { x0 + w, pos.y + size.y }, ImGui::GetColorU32(col), px(1));
        }
    }
}

namespace {

void hatch(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col)
{
    dl->PushClipRect(a, b, true);
    const float step = px(6);
    const float h = b.y - a.y;
    for (float x = a.x - h; x < b.x; x += step)
        dl->AddLine({ x, b.y }, { x + h, a.y }, col, px(1));
    dl->PopClipRect();
}

} // namespace

void segment_bar(const char* id, const std::vector<BarSegment>& segments, float height)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy({ width, height });
    (void)id;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = px(6);
    const ImVec2 end = { pos.x + width, pos.y + height };
    dl->AddRectFilled(pos, end, ImGui::GetColorU32(color::kCardHover), r);
    hatch(dl, { pos.x + px(1), pos.y + px(1) }, { end.x - px(1), end.y - px(1) }, ImGui::GetColorU32(color::rgb(255, 255, 255, 28)));

    float x = pos.x;
    const int count = static_cast<int>(segments.size());
    for (int i = 0; i < count; ++i) {
        const BarSegment& s = segments[static_cast<size_t>(i)];
        const float w = static_cast<float>(s.fraction) * width;
        if (w <= 0.5f)
            continue;
        ImDrawFlags corners = 0;
        if (x <= pos.x + 0.5f)
            corners |= ImDrawFlags_RoundTopLeft | ImDrawFlags_RoundBottomLeft;
        if (x + w >= end.x - 0.5f)
            corners |= ImDrawFlags_RoundTopRight | ImDrawFlags_RoundBottomRight;
        if (corners == 0)
            corners = ImDrawFlags_RoundNone;
        dl->AddRectFilled({ x, pos.y }, { x + w, end.y }, ImGui::GetColorU32(s.color), r, corners);
        if (!s.label.empty()) {
            const ImVec2 ts = ImGui::CalcTextSize(s.label.c_str());
            if (ts.x + px(16) < w) {
                const float lum = 0.299f * s.color.x + 0.587f * s.color.y + 0.114f * s.color.z;
                const ImU32 text = ImGui::GetColorU32(lum > 0.6f ? color::rgb(20, 20, 22) : color::rgb(255, 255, 255));
                dl->AddText({ x + px(8), pos.y + (height - ts.y) * 0.5f }, text, s.label.c_str());
            }
        }
        x += w;
        // 1 px gap between segments.
        if (i + 1 < count)
            dl->AddLine({ x, pos.y }, { x, end.y }, ImGui::GetColorU32(color::kCard), px(1));
    }
}

void legend_item(const ImVec4& col, const char* label, bool hatched)
{
    const float size = px(10);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float y = pos.y + (ImGui::GetTextLineHeight() - size) * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hatched) {
        dl->AddRect({ pos.x, y }, { pos.x + size, y + size }, ImGui::GetColorU32(color::kTextTertiary), px(2));
        hatch(dl, { pos.x, y }, { pos.x + size, y + size }, ImGui::GetColorU32(color::kTextTertiary));
    } else {
        dl->AddRectFilled({ pos.x, y }, { pos.x + size, y + size }, ImGui::GetColorU32(col), px(2));
    }
    ImGui::Dummy({ size, ImGui::GetTextLineHeight() });
    ImGui::SameLine(0, px(6));
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::SameLine(0, px(18));
}

bool expandable_row(const char* id, const ImVec4& dot, const char* title, const char* value, bool expanded, const ImVec4& value_color)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float pad_y = px(8);
    const float dot_w = px(22);
    const float chevron_w = px(28);
    const float title_w = std::max(px(160), (width - dot_w - chevron_w) * 0.42f);
    const float value_w = width - dot_w - chevron_w - title_w - px(12);
    const ImVec2 title_size = ImGui::CalcTextSize(title, nullptr, false, title_w);
    const ImVec2 value_size = value && *value ? ImGui::CalcTextSize(value, nullptr, false, value_w) : ImVec2(0, 0);
    const float height = std::max({ title_size.y, value_size.y, ImGui::GetTextLineHeight() }) + pad_y * 2;

    const bool pressed = ImGui::InvisibleButton(id, { width, height });
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered)
        dl->AddRectFilled({ pos.x - px(8), pos.y }, { pos.x + width + px(8), pos.y + height }, ImGui::GetColorU32(color::kNavHover), px(6));

    const float line_h = ImGui::GetTextLineHeight();
    const float radius = px(4.5f);
    dl->AddCircleFilled({ pos.x + radius, pos.y + pad_y + line_h * 0.5f + px(1) }, radius, ImGui::GetColorU32(dot));
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    dl->AddText(font, fs, { pos.x + dot_w, pos.y + pad_y }, ImGui::GetColorU32(color::kText), title, nullptr, title_w);
    if (value && *value) {
        const ImVec4 vc = value_color.w > 0 ? value_color : color::kTextSecondary;
        // Single-line values are right-aligned, long ones wrap in their column.
        const float vx = value_size.y <= line_h * 1.5f ? pos.x + width - chevron_w - value_size.x
                                                        : pos.x + dot_w + title_w + px(12);
        dl->AddText(font, fs, { vx, pos.y + pad_y }, ImGui::GetColorU32(vc), value, nullptr, value_w);
    }
    const std::string chevron = glyph(expanded ? icon::kChevronUp : icon::kChevronDown);
    const ImVec2 cs = ImGui::CalcTextSize(chevron.c_str());
    dl->AddText({ pos.x + width - cs.x, pos.y + pad_y }, ImGui::GetColorU32(color::kTextTertiary), chevron.c_str());
    return pressed;
}

void small_heading(const char* text)
{
    ImGui::PushFont(fonts().semibold, 0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

ImVec2 badge_size(const char* text)
{
    ImGui::PushFont(nullptr, font_size::kSmall);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    ImGui::PopFont();
    return { ts.x + px(9) * 2, ts.y + px(2) * 2 };
}

void begin_details(const char* id)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color::kInset);
    ImGui::PushStyleColor(ImGuiCol_Border, color::kBorder);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(18), px(14) });
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, px(8));
    ImGui::BeginChild(id, { ImGui::GetContentRegionAvail().x, 0 },
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { px(8), px(6) });
}

void end_details()
{
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::Dummy({ 0, px(8) });
}

void detail_label(const char* text)
{
    std::wstring w = to_wide(text);
    if (!w.empty())
        CharUpperBuffW(w.data(), static_cast<DWORD>(w.size()));
    ImGui::PushFont(fonts().semibold, font_size::kSmall - 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextTertiary);
    ImGui::TextUnformatted(to_utf8(w).c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void detail_text(const char* text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void detail_code(const char* text)
{
    ImGui::PushFont(nullptr, font_size::kSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextTertiary);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void detail_gap()
{
    ImGui::Dummy({ 0, px(6) });
}

void note(NoteKind kind, const char* text)
{
    const char32_t cp = kind == NoteKind::Ok ? icon::kCheckMark : kind == NoteKind::Info ? icon::kInfo : icon::kWarning;
    const ImVec4 col = kind == NoteKind::Ok        ? color::kOk
                       : kind == NoteKind::Info    ? color::kAccentText
                       : kind == NoteKind::Warning ? color::kAttention
                                                   : color::kDanger;
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(glyph(cp).c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine(0, px(10));
    // Every wrapped line starts after the icon (a text block starts at the cursor).
    ImGui::PushStyleColor(ImGuiCol_Text, kind == NoteKind::Info || kind == NoteKind::Ok ? color::kTextSecondary : color::kText);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void hint(const char* text)
{
    note(NoteKind::Info, text);
    ImGui::Dummy({ 0, px(4) });
}

float draw_badge(ImVec2 pos, const char* text, const ImVec4& col)
{
    const ImVec2 size = badge_size(text);
    ImGui::PushFont(nullptr, font_size::kSmall);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec4 bg = col;
    bg.w = 0.15f;
    ImVec4 edge = col;
    edge.w = 0.28f;
    const ImVec2 end = { pos.x + size.x, pos.y + size.y };
    dl->AddRectFilled(pos, end, ImGui::GetColorU32(bg), size.y * 0.5f);
    dl->AddRect(pos, end, ImGui::GetColorU32(edge), size.y * 0.5f, px(1));
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), { pos.x + px(9), pos.y + px(2) }, ImGui::GetColorU32(col), text);
    ImGui::PopFont();
    return size.x;
}

bool begin_modal(const char* id)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, { 0.5f, 0.5f });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(26), px(22) });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { px(8), px(8) });
    const bool open = ImGui::BeginPopupModal(id, nullptr,
                                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                                                 ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    if (!open)
        return false;
    const char* end = std::strstr(id, "##");
    const std::string title = end ? std::string(id, end) : std::string(id);
    ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
    ImGui::TextUnformatted(title.c_str());
    ImGui::PopFont();
    ImGui::Dummy({ 0, px(4) });
    return true;
}

bool checkbox(const char* label, bool* value)
{
    // ImGui fills a checked box with CheckboxSelectedBg (theme); here the hover states and the edge follow.
    const bool on = *value;
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, color::kAccentHover);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, color::kAccentPressed);
        ImGui::PushStyleColor(ImGuiCol_Border, color::kAccent);
    }
    const bool changed = ImGui::Checkbox(label, value);
    if (on)
        ImGui::PopStyleColor(3);
    return changed;
}

float toggle_switch_width()
{
    return ImGui::GetFrameHeight() * 0.75f * 1.85f;
}

bool toggle_switch(const char* id, bool* on)
{
    const float frame_h = ImGui::GetFrameHeight();
    const float h = frame_h * 0.75f;
    const float w = toggle_switch_width();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(id, { w, frame_h });
    if (pressed)
        *on = !*on;
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 a = { pos.x, pos.y + (frame_h - h) * 0.5f };
    const ImVec2 b = { a.x + w, a.y + h };
    const ImVec4 track = *on ? (hovered ? color::kAccentHover : color::kAccent) : (hovered ? color::rgb(52, 55, 64) : color::kControl);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, ImGui::GetColorU32(track), h * 0.5f);
    if (!*on)
        dl->AddRect(a, b, ImGui::GetColorU32(color::kControlBorder), h * 0.5f, px(1));
    const float r = h * 0.5f - px(3);
    const float cx = *on ? b.x - h * 0.5f : a.x + h * 0.5f;
    dl->AddCircleFilled({ cx, a.y + h * 0.5f + px(1) }, r, ImGui::GetColorU32(color::rgb(0, 0, 0, 60)));
    dl->AddCircleFilled({ cx, a.y + h * 0.5f }, r, ImGui::GetColorU32(*on ? color::rgb(255, 255, 255) : color::rgb(200, 204, 214)));
    return pressed;
}

} // namespace md::ui
