#include "ui/theme.h"

#include "ui/fonts.h"

namespace md::ui {
namespace {
float g_scale = 1.0f;
} // namespace

float dpi_scale() { return g_scale; }

void apply_theme(float scale)
{
    g_scale = scale;

    ImGuiStyle style; // start from the defaults, then scale once
    style.FontSizeBase = font_size::kBody;
    style.FontScaleDpi = scale;

    style.WindowPadding = { 0, 0 };
    style.WindowRounding = 0;
    style.WindowBorderSize = 0;
    style.ChildRounding = 8;
    style.ChildBorderSize = 1;
    style.PopupRounding = 8;
    style.PopupBorderSize = 1;
    style.FramePadding = { 14, 7 };
    style.FrameRounding = 6;
    style.FrameBorderSize = 0;
    style.ItemSpacing = { 8, 8 };
    style.ItemInnerSpacing = { 8, 6 };
    style.CellPadding = { 8, 6 };
    style.IndentSpacing = 20;
    style.ScrollbarSize = 12;
    style.ScrollbarRounding = 6;
    style.GrabMinSize = 12;
    style.GrabRounding = 4;
    style.TabRounding = 6;
    style.SeparatorTextBorderSize = 1;
    style.ScaleAllSizes(scale);

    using namespace color;
    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kTextTertiary;
    c[ImGuiCol_WindowBg] = kBackground;
    c[ImGuiCol_ChildBg] = { 0, 0, 0, 0 };
    c[ImGuiCol_PopupBg] = kCard;
    c[ImGuiCol_Border] = kBorder;
    c[ImGuiCol_BorderShadow] = { 0, 0, 0, 0 };
    c[ImGuiCol_FrameBg] = kCardHover;
    c[ImGuiCol_FrameBgHovered] = rgb(48, 48, 53);
    c[ImGuiCol_FrameBgActive] = rgb(56, 56, 62);
    c[ImGuiCol_TitleBg] = kBackground;
    c[ImGuiCol_TitleBgActive] = kBackground;
    c[ImGuiCol_TitleBgCollapsed] = kBackground;
    c[ImGuiCol_MenuBarBg] = kBackground;
    c[ImGuiCol_ScrollbarBg] = { 0, 0, 0, 0 };
    c[ImGuiCol_ScrollbarGrab] = rgb(255, 255, 255, 40);
    c[ImGuiCol_ScrollbarGrabHovered] = rgb(255, 255, 255, 70);
    c[ImGuiCol_ScrollbarGrabActive] = rgb(255, 255, 255, 95);
    c[ImGuiCol_CheckMark] = kAccentText;
    c[ImGuiCol_SliderGrab] = kAccent;
    c[ImGuiCol_SliderGrabActive] = kAccentHover;
    c[ImGuiCol_Button] = rgb(255, 255, 255, 18);
    c[ImGuiCol_ButtonHovered] = rgb(255, 255, 255, 28);
    c[ImGuiCol_ButtonActive] = rgb(255, 255, 255, 12);
    c[ImGuiCol_Header] = kNavSelected;
    c[ImGuiCol_HeaderHovered] = kNavHover;
    c[ImGuiCol_HeaderActive] = kNavSelected;
    c[ImGuiCol_Separator] = kBorder;
    c[ImGuiCol_SeparatorHovered] = kBorder;
    c[ImGuiCol_SeparatorActive] = kBorder;
    c[ImGuiCol_ResizeGrip] = { 0, 0, 0, 0 };
    c[ImGuiCol_ResizeGripHovered] = { 0, 0, 0, 0 };
    c[ImGuiCol_ResizeGripActive] = { 0, 0, 0, 0 };
    c[ImGuiCol_Tab] = { 0, 0, 0, 0 };
    c[ImGuiCol_TabHovered] = kNavHover;
    c[ImGuiCol_TabSelected] = kNavSelected;
    c[ImGuiCol_TabSelectedOverline] = kAccentText;
    c[ImGuiCol_TableHeaderBg] = kCard;
    c[ImGuiCol_TableBorderStrong] = kBorder;
    c[ImGuiCol_TableBorderLight] = kBorder;
    c[ImGuiCol_TableRowBg] = { 0, 0, 0, 0 };
    c[ImGuiCol_TableRowBgAlt] = rgb(255, 255, 255, 6);
    c[ImGuiCol_TextSelectedBg] = rgb(56, 132, 255, 90);
    c[ImGuiCol_NavCursor] = kAccentText;
    c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 150);

    ImGui::GetStyle() = style;
}

} // namespace md::ui
