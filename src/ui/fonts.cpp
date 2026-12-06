#include "ui/fonts.h"

#include "platform/strings.h"
#include "platform/system.h"

#include <filesystem>
#include <initializer_list>

namespace md::ui {
namespace {

Fonts g_fonts;

// First file of the list that exists in the fonts folder.
std::filesystem::path find_font(const std::filesystem::path& dir, std::initializer_list<const wchar_t*> names,
                                std::wstring& chosen)
{
    for (const wchar_t* name : names) {
        std::filesystem::path path = dir / name;
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) {
            chosen = name;
            return path;
        }
    }
    return {};
}

ImFont* add_font(const std::filesystem::path& file, const std::filesystem::path& icons)
{
    ImGuiIO& io = ImGui::GetIO();
    ImFont* font = nullptr;
    if (!file.empty()) {
        ImFontConfig cfg;
        cfg.OversampleH = 2; // crisper sub-pixel positioning for body text
        font = io.Fonts->AddFontFromFileTTF(to_utf8(file.wstring()).c_str(), font_size::kBody, &cfg);
    }
    if (!font)
        font = io.Fonts->AddFontDefault();

    if (font && !icons.empty()) {
        // Icons live in the Private Use Area: the text font has no glyphs there, so lookups fall through.
        ImFontConfig cfg;
        cfg.MergeMode = true;
        cfg.GlyphOffset = { 0, 2.0f };          // icon glyphs sit slightly high next to Segoe UI text
        cfg.GlyphMinAdvanceX = font_size::kBody; // same width for every icon, so labels line up
        io.Fonts->AddFontFromFileTTF(to_utf8(icons.wstring()).c_str(), font_size::kBody, &cfg);
    }
    return font;
}

} // namespace

const Fonts& load_fonts()
{
    const std::filesystem::path dir = fonts_directory();
    const auto body = find_font(dir, { L"SegUIVar.ttf", L"segoeui.ttf" }, g_fonts.body_file);
    const auto semibold = find_font(dir, { L"seguisb.ttf", L"segoeuib.ttf", L"SegUIVar.ttf", L"segoeui.ttf" }, g_fonts.semibold_file);
    const auto icons = find_font(dir, { L"SegoeIcons.ttf", L"segmdl2.ttf" }, g_fonts.icon_file);

    g_fonts.body = add_font(body, icons);
    g_fonts.semibold = add_font(semibold, icons);
    if (body.empty())
        g_fonts.body_file = L"(font interno di ImGui)";
    if (semibold.empty())
        g_fonts.semibold_file = L"(font interno di ImGui)";
    if (icons.empty())
        g_fonts.icon_file = L"(nessuno: icone non disponibili)";
    return g_fonts;
}

const Fonts& fonts() { return g_fonts; }

} // namespace md::ui
