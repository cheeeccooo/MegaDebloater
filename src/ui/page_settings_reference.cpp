// Riferimento delle impostazioni (plan, 5.7): save the state of every Debloat item and of the
// programs at startup, and see what changed since (usually after an update of Windows). Saving
// writes only riferimento-impostazioni.json in the data folder; putting things back only chooses
// the switches: «Applica» does the rest with preview and confirmation.

#include "core/format.h"
#include "core/log.h"
#include "core/tweaks/settings_reference.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

#include <app/version.h>

#include <format>

namespace md::ui {
namespace {

using tweaks::DiffKind;

const char* diff_label(DiffKind k, bool enabled_now)
{
    switch (k) {
    case DiffKind::ItemLost: return "Non è più attiva";
    case DiffKind::ItemGained: return "Ora è attiva";
    case DiffKind::ItemValues: return "Valori cambiati";
    case DiffKind::StartupOn: return "Ora parte all'avvio";
    case DiffKind::StartupOff: return "Non parte più all'avvio";
    case DiffKind::StartupNew: return enabled_now ? "Nuovo all'avvio" : "Nuovo all'avvio (spento)";
    default: return "Non c'è più all'avvio";
    }
}

ImVec4 diff_color(DiffKind k, bool enabled_now)
{
    switch (k) {
    case DiffKind::ItemLost:
    case DiffKind::StartupOn: return color::kAttention;
    case DiffKind::StartupNew: return enabled_now ? color::kWarning : color::kInfo;
    case DiffKind::ItemGained:
    case DiffKind::ItemValues: return color::kWarning;
    default: return color::kInfo;
    }
}

} // namespace

std::filesystem::path AppShell::settings_reference_path() const
{
    return info_.data_dir / tweaks::kSettingsReferenceFileName;
}

std::optional<tweaks::SettingsReference> AppShell::current_settings() const
{
    const auto a = analysis_.result();
    if (!catalog_ || !tweak_states_ || !a)
        return std::nullopt;
    const auto& v = a->snapshot.windows.version;
    return tweaks::make_settings_reference(*catalog_, tweak_states_->items, tweak_states_->startup, v.build, v.revision, v.to_string(),
                                           kAppVersion, fmt::now_utc_ticks());
}

const tweaks::SettingsComparison* AppShell::settings_comparison()
{
    if (!settings_ref_loaded_) {
        settings_ref_loaded_ = true;
        settings_ref_ = tweaks::load_settings_reference(settings_reference_path(), &settings_ref_error_);
        if (!settings_ref_ && !settings_ref_error_.empty())
            log::warning(L"Riferimento delle impostazioni non leggibile: " + settings_ref_error_);
    }
    if (!settings_ref_)
        return nullptr;
    // Compared again only when the state was read again.
    if (settings_cmp_states_ != tweak_states_ || !settings_cmp_) {
        const auto now = current_settings();
        if (!now)
            return nullptr;
        settings_cmp_ = tweaks::compare_settings(*settings_ref_, *now);
        settings_cmp_states_ = tweak_states_;
        std::wstring names;
        for (const auto& d : settings_cmp_->differences)
            names += (names.empty() ? L": " : L", ") + d.title;
        log::info(std::format(L"Riferimento delle impostazioni: {} differenze su {} voci e programmi all'avvio{}{}", settings_cmp_->differences.size(),
                              settings_cmp_->compared, settings_cmp_->windows_changed ? L" (Windows aggiornato da " + settings_cmp_->windows_before + L")" : L"",
                              names));
    }
    return &*settings_cmp_;
}

void AppShell::save_settings_reference_now()
{
    const auto now = current_settings();
    if (!now) {
        settings_ref_message_ = L"Lo stato delle impostazioni non è ancora pronto: aspetta che finisca la lettura.";
        return;
    }
    std::wstring error;
    if (!tweaks::save_settings_reference(settings_reference_path(), *now, &error)) {
        settings_ref_message_ = L"Non riesco a salvare il riferimento: " + error;
        log::error(L"Riferimento delle impostazioni: " + settings_ref_message_);
        return;
    }
    settings_ref_ = *now;
    settings_ref_error_.clear();
    settings_cmp_.reset();
    int active = 0, starting = 0;
    for (const auto& it : now->items)
        active += it.active ? 1 : 0;
    for (const auto& e : now->startup)
        starting += e.enabled ? 1 : 0;
    settings_ref_message_.clear();
    log::info(std::format(L"Riferimento delle impostazioni salvato: {} voci ({} attive), {} programmi all'avvio ({} accesi), {}", now->items.size(),
                          active, now->startup.size(), starting, now->windows));
}

void AppShell::draw_settings_reference_card()
{
    const tweaks::SettingsComparison* cmp = settings_comparison();
    const bool ready = tweak_states_ && catalog_ && analysis_.result();
    const bool busy = tweaks_.busy() || tweaks_.changed_outside();

    begin_card("##settings_ref");
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    card_title("Riferimento delle impostazioni");
    if (!settings_ref_) {
        if (!settings_ref_error_.empty()) {
            status_dot(color::kAttention);
            ImGui::TextWrapped("Il riferimento salvato non si legge: %s", u8(settings_ref_error_).c_str());
        } else {
            text_secondary("Salva le impostazioni di adesso: dopo un aggiornamento di Windows l'app ti dice cosa è cambiato.");
        }
    } else {
        text_tertiary(("Salvato " + u8(fmt::when_utc_ticks(settings_ref_->saved_at)) + " con " + u8(settings_ref_->windows) + ".").c_str());
    }
    ImGui::EndGroup();
    {
        const char* label = settings_ref_ ? "Salva di nuovo" : "Salva come riferimento";
        const std::string text = glyph(icon::kSave) + "  " + label;
        const float w = ImGui::CalcTextSize(text.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w));
        ImGui::BeginDisabled(!ready || busy);
        if (secondary_button((text + "##settings_ref").c_str())) {
            if (settings_ref_)
                settings_ref_confirm_ = true;
            else
                save_settings_reference_now();
        }
        ImGui::EndDisabled();
    }
    if (!settings_ref_message_.empty())
        note(NoteKind::Warning, u8(settings_ref_message_).c_str());

    if (settings_ref_ && !cmp && !ready)
        text_tertiary("Il confronto arriva appena finisce la lettura delle impostazioni.");
    if (cmp) {
        ImGui::Dummy({ 0, px(2) });
        if (cmp->windows_changed)
            note(NoteKind::Info, ("Da allora Windows è stato aggiornato (prima: " + u8(cmp->windows_before) + ").").c_str());
        if (cmp->differences.empty()) {
            note(NoteKind::Ok, std::format("Tutto come nel riferimento: {} voci e programmi all'avvio confrontati.", cmp->compared).c_str());
        } else {
            const auto items = tweaks::items_to_restore(*cmp);
            const auto startup = tweaks::startup_to_restore(*cmp);
            const int restorable = static_cast<int>(items.size() + startup.size());
            status_dot(color::kAttention);
            ImGui::TextWrapped("%s", cmp->differences.size() == 1 ? "1 differenza dal riferimento."
                                                                 : std::format("{} differenze dal riferimento.", cmp->differences.size()).c_str());
            for (const auto& d : cmp->differences) {
                const std::string id = "sref:" + u8(d.id);
                const bool open = is_expanded(id);
                const bool details = !d.values.empty();
                const std::string title = u8(d.title) + (d.group.empty() ? "" : "  ·  " + u8(d.group));
                if (expandable_row(id.c_str(), diff_color(d.kind, d.enabled_now), title.c_str(), diff_label(d.kind, d.enabled_now), open && details,
                                   diff_color(d.kind, d.enabled_now)) &&
                    details)
                    toggle(id);
                if (open && details) {
                    begin_details(("##det" + id).c_str());
                    detail_label("Valori cambiati");
                    for (const auto& v : d.values) {
                        detail_code(u8(v.target).c_str());
                        detail_text(("    " + u8(v.before) + "  →  " + u8(v.after)).c_str());
                    }
                    end_details();
                }
            }
            ImGui::Dummy({ 0, px(4) });
            if (restorable > 0) {
                ImGui::BeginDisabled(busy);
                const std::string label = restorable == 1 ? std::string("Rimetti come nel riferimento")
                                                          : std::format("Rimetti come nel riferimento ({})", restorable);
                if (primary_button(label.c_str())) {
                    for (const auto& [id, on] : items) {
                        const auto* st = tweak_state(id);
                        if (st && st->readable && st->active != on)
                            tweak_choice_[id] = on;
                    }
                    if (tweak_states_)
                        for (const auto& [id, on] : startup)
                            for (const auto& e : tweak_states_->startup)
                                if (e.id == id && !e.policy && e.enabled != on)
                                    startup_choice_[id] = on;
                    settings_ref_message_.clear();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                text_tertiary("Sceglie gli interruttori come nel riferimento; poi premi «Applica» in alto, con anteprima e conferma.");
            }
            if (std::any_of(cmp->differences.begin(), cmp->differences.end(),
                            [](const tweaks::SettingsDifference& d) { return d.kind == DiffKind::StartupNew && d.enabled_now; }))
                text_tertiary("I programmi nuovi all'avvio non si spengono da qui: se non ti servono, spegnili nella scheda Avvio.");
        }
    }
    end_card();

    if (settings_ref_confirm_) {
        ImGui::OpenPopup("Sostituire il riferimento delle impostazioni?");
        settings_ref_confirm_ = false;
    }
    ImGui::SetNextWindowSize({ px(480), 0 });
    if (begin_modal("Sostituire il riferimento delle impostazioni?")) {
        ImGui::TextWrapped("C'è già un riferimento, salvato %s. Il nuovo prende il suo posto con le impostazioni di adesso%s.",
                           u8(fmt::when_utc_ticks(settings_ref_ ? settings_ref_->saved_at : 0)).c_str(),
                           cmp && !cmp->differences.empty() ? ", e le differenze di adesso diventano la normalità" : "");
        text_secondary("Viene scritto solo il file riferimento-impostazioni.json nella cartella dati dell'app.");
        ImGui::Dummy({ 0, px(8) });
        if (secondary_button("Annulla##settings_ref"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button("Sostituisci##settings_ref")) {
            save_settings_reference_now();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace md::ui
