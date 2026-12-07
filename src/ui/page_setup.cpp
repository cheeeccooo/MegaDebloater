// Primo avvio (plan, 5.6): the deep read-only check of the PC and the reference.

#include "core/format.h"
#include "core/log.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

#include <format>

namespace md::ui {

std::filesystem::path AppShell::reference_path() const
{
    return info_.data_dir / kReferenceFileName;
}

void AppShell::save_reference_now()
{
    const auto a = analysis_.result();
    if (!a)
        return;
    const Reference r = make_reference(a->snapshot, a->setup);
    std::wstring error;
    if (save_reference(reference_path(), r, &error)) {
        reference_message_ = std::format(L"Riferimento salvato: {} valori di questo PC.", r.items.size());
        reference_message_ok_ = true;
        log::info(std::format(L"Riferimento salvato in {} ({} valori)", reference_path().wstring(), r.items.size()));
        compare_with_reference(); // shows "Tutto come previsto" right away
    } else {
        reference_message_ = L"Non sono riuscito a salvare il riferimento: " + error;
        reference_message_ok_ = false;
        log::error(L"Salvataggio del riferimento non riuscito: " + error);
    }
}

void AppShell::compare_with_reference()
{
    const auto a = analysis_.result();
    if (!a)
        return;
    std::wstring error;
    auto r = load_reference(reference_path(), &error);
    if (!r) {
        comparison_.reset();
        compared_reference_.reset();
        reference_message_ = error.empty() ? L"Non c'è ancora un riferimento: salvane uno con «Salva come riferimento» quando il PC è come lo vuoi."
                                           : error;
        reference_message_ok_ = error.empty();
        return;
    }
    comparison_ = compare_reference(*r, a->snapshot, a->setup);
    compared_reference_ = std::move(r);
    comparison_generation_ = analysis_.generation();
    if (reference_message_.rfind(L"Riferimento salvato", 0) != 0)
        reference_message_.clear();
    log::info(std::format(L"Confronto col riferimento: {} differenze su {} valori", comparison_->differences.size(), comparison_->compared));
}

void AppShell::draw_reference_card()
{
    // A new analysis after the comparison: compare again, so the card never shows stale data.
    if (comparison_ && comparison_generation_ != analysis_.generation())
        compare_with_reference();

    if (!reference_message_.empty()) {
        begin_card("##ref_msg");
        status_dot(reference_message_ok_ ? color::kInfo : color::kAttention);
        ImGui::TextWrapped("%s", u8(reference_message_).c_str());
        end_card();
    }
    if (!comparison_ || !compared_reference_)
        return;
    const ReferenceComparison& c = *comparison_;
    const Reference& r = *compared_reference_;

    begin_card("##ref");
    if (!c.same_pc) {
        status_dot(color::kAttention);
        ImGui::TextWrapped("Il riferimento salvato è di un altro PC (%s).", u8(r.board).c_str());
        text_secondary("Il confronto non ha senso qui. Se vuoi usare l'app su questo PC, crea un nuovo riferimento: quello vecchio viene sostituito.");
        if (secondary_button("Crea un nuovo riferimento")) {
            confirm_replace_ = true;
            existing_reference_time_ = r.saved_at;
        }
    } else if (c.differences.empty()) {
        status_dot(color::kOk);
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextUnformatted("Tutto come previsto");
        ImGui::PopFont();
        text_secondary(std::format("{} valori uguali al riferimento salvato {}.", c.compared, u8(fmt::when_utc_ticks(r.saved_at))).c_str());
    } else {
        status_dot(color::kAttention);
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextUnformatted(c.differences.size() == 1 ? "1 differenza dal riferimento"
                                                         : std::format("{} differenze dal riferimento", c.differences.size()).c_str());
        ImGui::PopFont();
        text_secondary(std::format("Riferimento salvato {}. Succede spesso dopo un aggiornamento del BIOS, di Windows o dei driver.",
                                   u8(fmt::when_utc_ticks(r.saved_at)))
                           .c_str());
        if (ImGui::BeginTable("##diffs", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Voce", ImGuiTableColumnFlags_WidthStretch, 0.4f);
            ImGui::TableSetupColumn("Prima", ImGuiTableColumnFlags_WidthStretch, 0.3f);
            ImGui::TableSetupColumn("Ora", ImGuiTableColumnFlags_WidthStretch, 0.3f);
            ImGui::TableHeadersRow();
            for (const auto& d : c.differences) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", u8(d.group + L" · " + d.title).c_str());
                ImGui::TableNextColumn();
                ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
                ImGui::TextWrapped("%s", d.before.empty() ? "(non c'era)" : u8(d.before).c_str());
                ImGui::PopStyleColor();
                ImGui::TableNextColumn();
                ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
                ImGui::TextWrapped("%s", d.after.empty() ? "(non trovato)" : u8(d.after).c_str());
                ImGui::PopStyleColor();
            }
            ImGui::EndTable();
        }
        text_tertiary("Se le differenze sono volute (per esempio un BIOS nuovo), salva di nuovo il riferimento.");
    }
    end_card();
}

void AppShell::draw_setup_page()
{
    const auto a = analysis_.result();
    std::string summary;
    if (a) {
        const CheckCounts c = count_checks(a->setup);
        summary = std::format("{} {} da sistemare", c.attention, c.attention == 1 ? "voce" : "voci");
        if (c.warning)
            summary += std::format(" · {} {}", c.warning, c.warning == 1 ? "avviso" : "avvisi");
        summary += std::format(" · {} già a posto su {}", c.ok, c.total());
        if (c.unknown)
            summary += std::format(" · {} non lette", c.unknown);
    }
    if (!draw_analysis_header("Primo avvio", summary, "Rileggi"))
        return;

    // Actions on the reference. Saving writes only reference.json in the app's data folder.
    const bool running = analysis_.running();
    ImGui::BeginDisabled(running);
    if (secondary_button((glyph(icon::kSave) + "  Salva come riferimento").c_str())) {
        if (const auto existing = load_reference(reference_path())) {
            confirm_replace_ = true;
            existing_reference_time_ = existing->saved_at;
        } else {
            save_reference_now();
        }
    }
    ImGui::SameLine();
    if (secondary_button((glyph(icon::kCompare) + "  Confronta col riferimento").c_str()))
        compare_with_reference();
    ImGui::EndDisabled();
    ImGui::Dummy({ 0, px(6) });

    if (confirm_replace_) {
        ImGui::OpenPopup("Sostituire il riferimento?");
        confirm_replace_ = false;
    }
    ImGui::SetNextWindowSize({ px(460), 0 });
    if (ImGui::BeginPopupModal("Sostituire il riferimento?", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::TextWrapped("C'è già un riferimento, salvato %s. Il nuovo prende il suo posto con i valori letti adesso.",
                           u8(fmt::when_utc_ticks(existing_reference_time_)).c_str());
        text_secondary("Viene scritto solo il file reference.json nella cartella dati dell'app.");
        ImGui::Dummy({ 0, px(8) });
        if (secondary_button("Annulla"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button("Sostituisci")) {
            save_reference_now();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    draw_reference_card();

    tab_bar("##setup_tabs", { "Controllo del PC", "App preinstallate e programmi" }, setup_tab_);
    if (setup_tab_ == 1) {
        begin_card("##apps_coming");
        icon_text(icon::kInfo, color::kAccentText, "Questa scheda arriva con le tappe M4 e M5");
        text_secondary("Il catalogo delle app preinstallate e delle impostazioni da cambiare, ognuna con anteprima, conferma e annullamento.");
        end_card();
        return;
    }
    text_tertiary("Ogni valore è confrontato con quello che questo hardware può fare. Per ora il controllo legge soltanto: le modifiche arrivano con la tappa M4. Clicca una voce per i dettagli e la fonte del dato.");
    ImGui::Dummy({ 0, px(2) });
    draw_check_groups(a->setup, "setup");
}

} // namespace md::ui
