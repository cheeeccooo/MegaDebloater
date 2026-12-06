#include "ui/widgets.h"

#include "ui/fonts.h"
#include "ui/theme.h"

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
    ImGui::Dummy({ 0, px(12) });
}

void begin_card(const char* id, const ImVec4& background)
{
    const bool custom = background.w > 0.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, custom ? background : color::kCard);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(20), px(16) });
    ImGui::BeginChild(id, { ImGui::CalcItemWidth(), 0 },
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void end_card()
{
    ImGui::EndChild();
    ImGui::Dummy({ 0, px(4) });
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
    ImGui::PushStyleColor(ImGuiCol_Text, color::rgb(255, 255, 255));
    const bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor(4);
    return pressed;
}

bool secondary_button(const char* label)
{
    return ImGui::Button(label);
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
        dl->AddRectFilled(pos, end, ImGui::GetColorU32(bg), px(6));
    }
    if (selected) {
        const float pill_h = px(16);
        const float cy = pos.y + size.y * 0.5f;
        dl->AddRectFilled({ pos.x + px(1), cy - pill_h * 0.5f }, { pos.x + px(4), cy + pill_h * 0.5f },
                          ImGui::GetColorU32(color::kAccentText), px(2));
    }

    const float font = ImGui::GetFontSize();
    const float ty = pos.y + (size.y - font) * 0.5f;
    const std::string icon_utf8 = glyph(cp);
    dl->AddText({ pos.x + px(14), ty }, ImGui::GetColorU32(selected ? color::kAccentText : color::kText), icon_utf8.c_str());
    dl->AddText({ pos.x + px(46), ty }, ImGui::GetColorU32(color::kText), label);
    return pressed;
}

} // namespace md::ui
