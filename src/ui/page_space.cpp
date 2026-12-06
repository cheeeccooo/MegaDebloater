// Spazio (plan, 5.3): the largest folders of each drive as a tree with proportional bars. A click
// opens or closes a folder; the icon opens it in File Explorer. Nothing is deleted from here.

#include "core/format.h"
#include "core/log.h"
#include "platform/system.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/space_runner.h"
#include "ui/widgets.h"

#include <algorithm>
#include <format>

namespace md::ui {
namespace {

std::string files_text(uint64_t n)
{
    return n == 1 ? std::string("1 file") : u8(fmt::number(n)) + " file";
}

// One row: chevron, name, bar (share of the parent), size, folder icon. Returns what was clicked.
enum class SpaceClick { None, Row, Open };
SpaceClick space_row(const SpaceNode& n, uint64_t parent_bytes, float indent, bool expanded)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float h = ImGui::GetFrameHeight();
    ImGui::PushID(n.kind == SpaceNode::Kind::Folder ? u8(n.path).c_str() : u8(n.name).c_str());
    const bool pressed = ImGui::InvisibleButton("##row", { width, h });
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered)
        dl->AddRectFilled({ pos.x - px(6), pos.y }, { pos.x + width + px(6), pos.y + h }, ImGui::GetColorU32(color::kNavHover), px(6));
    const float line_h = ImGui::GetTextLineHeight();
    const float ty = pos.y + (h - line_h) * 0.5f;
    const bool folder = n.kind == SpaceNode::Kind::Folder;
    const bool can_expand = folder && !n.children.empty();

    // Right: folder icon, size, bar.
    const std::string open_icon = glyph(icon::kFolderOpen);
    const float iw = ImGui::CalcTextSize(open_icon.c_str()).x;
    bool on_open = false;
    if (folder) {
        const ImVec2 a = { pos.x + width - iw - px(6), pos.y }, b = { pos.x + width + px(2), pos.y + h };
        const ImVec2 m = ImGui::GetMousePos();
        on_open = hovered && m.x >= a.x && m.x < b.x;
        if (on_open) {
            dl->AddRectFilled({ a.x, pos.y + px(2) }, { b.x, pos.y + h - px(2) }, ImGui::GetColorU32(color::kNavSelected), px(4));
            ImGui::SetTooltip("Apri in Esplora file");
        }
        dl->AddText({ pos.x + width - iw - px(2), ty }, ImGui::GetColorU32(on_open ? color::kAccentText : color::kTextTertiary), open_icon.c_str());
    }
    const std::string size = u8(fmt::bytes(n.bytes));
    const float size_w = px(80);
    const float size_x = pos.x + width - iw - px(18) - size_w;
    const float sw = ImGui::CalcTextSize(size.c_str()).x;
    dl->AddText({ size_x + size_w - sw, ty }, ImGui::GetColorU32(color::kText), size.c_str());
    const float bar_w = px(160);
    const float bar_x = size_x - px(14) - bar_w;
    const float frac = parent_bytes ? std::clamp(static_cast<float>(static_cast<double>(n.bytes) / static_cast<double>(parent_bytes)), 0.0f, 1.0f) : 0.0f;
    const float bar_h = px(6);
    const float by = pos.y + (h - bar_h) * 0.5f;
    dl->AddRectFilled({ bar_x, by }, { bar_x + bar_w, by + bar_h }, ImGui::GetColorU32(color::kBorder), px(3));
    if (frac > 0)
        dl->AddRectFilled({ bar_x, by }, { bar_x + std::max(px(2), bar_w * frac), by + bar_h },
                          ImGui::GetColorU32(folder ? color::kAccentText : color::kInfo), px(3));

    // Left: chevron and name, clipped before the bar.
    const ImVec4 clip = { pos.x, pos.y, bar_x - px(12), pos.y + h };
    float x = pos.x + indent;
    if (can_expand) {
        const std::string chev = glyph(expanded ? icon::kChevronDown : icon::kChevronRight);
        ImGui::PushFont(nullptr, font_size::kSmall);
        dl->AddText({ x, ty + px(1) }, ImGui::GetColorU32(color::kTextTertiary), chev.c_str());
        ImGui::PopFont();
    }
    x += px(20);
    const std::string name = u8(n.name);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), { x, ty }, ImGui::GetColorU32(folder ? color::kText : color::kTextSecondary), name.c_str(),
                nullptr, 0, &clip);
    x += ImGui::CalcTextSize(name.c_str()).x + px(10);
    if (folder && x < clip.z) {
        const std::string detail = files_text(n.files) + (n.skipped ? std::format(" · {} non leggibili", n.skipped) : std::string());
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), { x, ty }, ImGui::GetColorU32(color::kTextTertiary), detail.c_str(), nullptr, 0, &clip);
    }
    if (!pressed)
        return SpaceClick::None;
    if (on_open)
        return SpaceClick::Open;
    return can_expand ? SpaceClick::Row : SpaceClick::None;
}

} // namespace

void AppShell::draw_space_tree(const SpaceNode& node, float indent)
{
    for (const auto& ch : node.children) {
        const std::string id = "sp:" + u8(ch.path);
        const bool open = ch.kind == SpaceNode::Kind::Folder && is_expanded(id);
        switch (space_row(ch, node.bytes, indent, open)) {
        case SpaceClick::Row:
            toggle(id);
            break;
        case SpaceClick::Open:
            if (!open_folder(ch.path))
                log::warning(L"Cartella non aperta in Esplora file: " + ch.path);
            break;
        default:
            break;
        }
        if (open)
            draw_space_tree(ch, indent + px(22));
    }
}

void AppShell::draw_space_page()
{
    const auto a = analysis_.result();
    page_header("Spazio", "Dove finisce lo spazio dei dischi: le cartelle più grandi, una dentro l'altra. Da qui non si cancella niente.");
    draw_account_banner();
    if (!a) {
        begin_card("##space_wait");
        icon_text(icon::kRefresh, color::kAccentText, "Aspetto l'elenco dei dischi…");
        end_card();
        return;
    }
    std::vector<const VolumeInfo*> drives;
    for (const auto& v : a->snapshot.volumes)
        if (!v.letter.empty() && v.size > 0)
            drives.push_back(&v);
    if (drives.empty()) {
        text_secondary("Nessun disco da leggere.");
        return;
    }
    std::vector<std::string> labels;
    for (const auto* v : drives)
        labels.push_back(u8(v->letter) + (v->label.empty() ? std::string() : " " + u8(v->label)));
    space_drive_ = std::clamp(space_drive_, 0, static_cast<int>(drives.size()) - 1);
    tab_bar("##space_drives", labels, space_drive_);
    ImGui::Dummy({ 0, px(4) });

    const VolumeInfo& v = *drives[static_cast<size_t>(space_drive_)];
    const auto result = space_.result(v.letter);
    const bool scanning_this = space_.busy() && space_.scanning() == v.letter;
    // The first visit reads the drive (read-only).
    if (!result && !space_.busy() && !space_started_.count(v.letter)) {
        space_started_.insert(v.letter);
        space_.start_scan(v.letter);
    }

    begin_card("##space_head");
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        std::string head;
        if (scanning_this)
            head = u8(space_.progress());
        else if (result) {
            const SpaceNode* big = largest_folder(result->scan.root);
            head = big == &result->scan.root ? std::format("Su {} ci sono {} in {}", u8(v.letter), u8(fmt::bytes(result->scan.root.bytes)),
                                                           files_text(result->scan.root.files))
                                             : std::format("La tua cartella più grande è {}, {} in {}", u8(big->name), u8(fmt::bytes(big->bytes)),
                                                           files_text(big->files));
        } else if (space_.busy())
            head = "Aspetto che finisca la lettura di " + u8(space_.scanning());
        else
            head = "Non ancora letto";
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextUnformatted(head.c_str());
        ImGui::PopFont();
        const char* label = scanning_this ? "Interrompi" : "Leggi di nuovo";
        const float w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2;
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w));
        if (scanning_this) {
            if (secondary_button(label))
                space_.cancel();
        } else {
            ImGui::BeginDisabled(space_.busy());
            if (secondary_button(label))
                space_.start_scan(v.letter);
            ImGui::EndDisabled();
        }
        if (result) {
            if (const SpaceNode* big = largest_folder(result->scan.root); big != &result->scan.root)
                text_tertiary(u8(big->path).c_str());
            text_tertiary(std::format("Disco {} · {} usati su {} · letto {}. Alcune cartelle di Windows condividono gli stessi file (collegamenti "
                                      "fisici): per questo la somma può superare lo spazio usato.",
                                      u8(v.letter), u8(fmt::bytes(v.size - v.free)), u8(fmt::bytes(v.size)), u8(fmt::when_utc_ticks(result->scanned_at)))
                              .c_str());
        }
    }
    end_card();

    if (result) {
        begin_card("##space_tree");
        draw_space_tree(result->scan.root, 0);
        end_card();
    }
}

} // namespace md::ui
