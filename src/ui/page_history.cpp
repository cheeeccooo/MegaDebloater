// Cronologia (plan, 5.9): every action of the app, newest first. In M2 the cleanings, which
// cannot be undone; M4 adds the changes with "Annulla le modifiche".

#include "core/format.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

#include <algorithm>
#include <format>

namespace md::ui {

void AppShell::reload_history()
{
    history_error_.clear();
    if (!load_history(history_path(), history_, &history_error_))
        history_.clear();
}

void AppShell::draw_history_page()
{
    page_header("Cronologia", "Tutto quello che l'app ha cambiato, con il modo per tornare indietro quando c'è.");
    draw_account_banner();

    if (!history_error_.empty()) {
        begin_card("##history_error", color::rgb(60, 44, 24));
        status_dot(color::kAttention);
        ImGui::TextUnformatted("La cronologia non si legge");
        text_secondary((u8(history_error_) + " Alla prossima operazione il file viene messo da parte e se ne comincia uno nuovo.").c_str());
        end_card();
    }
    if (history_.empty()) {
        begin_card("##history_empty");
        icon_text(icon::kHistory, color::kTextSecondary, "Ancora niente");
        text_secondary("Qui compaiono le pulizie e, dalla tappa M4, le modifiche al sistema con «Annulla le modifiche».");
        end_card();
        return;
    }

    uint64_t total = 0;
    for (const auto& e : history_)
        total += e.freed_bytes;
    text_tertiary(std::format("{} operazioni · liberati in tutto {}. Lo spazio liberato non si recupera: i file cancellati non passano dal Cestino.",
                              history_.size(), u8(fmt::bytes(total)))
                      .c_str());
    ImGui::Dummy({ 0, px(2) });

    for (auto it = history_.rbegin(); it != history_.rend(); ++it) {
        const HistoryEntry& e = *it;
        const std::string id = std::format("hist:{}:{}", e.time, std::distance(history_.rbegin(), it));
        const bool open = is_expanded(id);
        begin_card(("##card" + id).c_str());
        const bool all_ok = std::all_of(e.items.begin(), e.items.end(), [](const HistoryItem& i) { return i.ok; });
        if (expandable_row(("##row" + id).c_str(), all_ok ? color::kOk : color::kAttention, u8(e.title).c_str(),
                           u8(fmt::when_utc_ticks(e.time)).c_str(), open))
            toggle(id);
        ImGui::Indent(px(22));
        text_secondary(u8(e.summary).c_str());
        if (open) {
            ImGui::Dummy({ 0, px(2) });
            for (const auto& i : e.items) {
                status_dot(i.ok ? color::kOk : color::kAttention);
                ImGui::TextUnformatted(u8(i.title).c_str());
                if (!i.detail.empty()) {
                    ImGui::Indent(px(22));
                    text_tertiary(u8(i.detail).c_str());
                    ImGui::Unindent(px(22));
                }
            }
            if (e.free_before && e.free_after)
                text_tertiary(u8(free_space_change(drive_of(cleanup_paths_.system_drive), e.free_before, e.free_after)).c_str());
            if (e.section == L"posta")
                text_tertiary("Le mail nel cestino di Gmail si recuperano da lì per 30 giorni; i filtri si tolgono da Gmail, Impostazioni → Filtri.");
            else
                text_tertiary("I file cancellati non si recuperano.");
        }
        ImGui::Unindent(px(22));
        end_card();
    }
}

} // namespace md::ui
