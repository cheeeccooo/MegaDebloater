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
    style.ChildRounding = 10;
    style.ChildBorderSize = 1;
    style.PopupRounding = 12;
    style.PopupBorderSize = 1;
    style.FramePadding = { 14, 7 };
    style.FrameRounding = 7;
    style.FrameBorderSize = 1;  // checkboxes, fields and secondary buttons get a visible edge
    style.ItemSpacing = { 8, 8 };
    style.ItemInnerSpacing = { 8, 6 };
    style.CellPadding = { 8, 6 };
    style.IndentSpacing = 20;
    style.ScrollbarSize = 10;
    style.ScrollbarRounding = 5;
    style.GrabMinSize = 12;
    style.GrabRounding = 6;
    style.TabRounding = 6;
    style.SeparatorTextBorderSize = 1;
    style.DisabledAlpha = 0.38f;  // disabled buttons must not look clickable
    style.ScaleAllSizes(scale);

    using namespace color;
    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kTextTertiary;
    c[ImGuiCol_WindowBg] = kBackground;
    c[ImGuiCol_ChildBg] = { 0, 0, 0, 0 };
    c[ImGuiCol_PopupBg] = rgb(30, 31, 37);
    c[ImGuiCol_Border] = kControlBorder;  // cards push the softer kBorder (widgets.cpp)
    c[ImGuiCol_BorderShadow] = { 0, 0, 0, 0 };
    c[ImGuiCol_FrameBg] = kControl;
    c[ImGuiCol_FrameBgHovered] = rgb(42, 44, 52);
    c[ImGuiCol_FrameBgActive] = rgb(48, 51, 60);
    c[ImGuiCol_TitleBg] = kBackground;
    c[ImGuiCol_TitleBgActive] = kBackground;
    c[ImGuiCol_TitleBgCollapsed] = kBackground;
    c[ImGuiCol_MenuBarBg] = kBackground;
    c[ImGuiCol_ScrollbarBg] = { 0, 0, 0, 0 };
    c[ImGuiCol_ScrollbarGrab] = rgb(255, 255, 255, 40);
    c[ImGuiCol_ScrollbarGrabHovered] = rgb(255, 255, 255, 70);
    c[ImGuiCol_ScrollbarGrabActive] = rgb(255, 255, 255, 95);
    c[ImGuiCol_CheckMark] = rgb(255, 255, 255);
    c[ImGuiCol_CheckboxSelectedBg] = kAccent;  // a checked box is filled with the accent
    c[ImGuiCol_SliderGrab] = kAccent;
    c[ImGuiCol_SliderGrabActive] = kAccentHover;
    c[ImGuiCol_Button] = rgb(255, 255, 255, 14);
    c[ImGuiCol_ButtonHovered] = rgb(255, 255, 255, 26);
    c[ImGuiCol_ButtonActive] = rgb(255, 255, 255, 10);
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
    c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 175);

    ImGui::GetStyle() = style;
}

} // namespace md::ui
