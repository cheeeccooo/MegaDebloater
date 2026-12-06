// Changes to the system (plan, 5.6 "casella, se è applicabile da qui", 5.7, 5.9): the state of the
// items, the fixes of the Sistema check, the confirmations and the result, shared by Sistema and
// Debloat (page_debloat.cpp). Nothing changes without the preview dialog;
// every application first writes a restore file; Advanced items need a second confirmation and a
// verified restore point.

#include "core/format.h"
#include "platform/system.h"
#include "platform/system_ops.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/tweak_runner.h"
#include "ui/widgets.h"

#include <algorithm>
#include <format>

namespace md::ui {
namespace {

using tweaks::Item;
using tweaks::ItemState;

constexpr uint64_t kReservedStorageMinFree = 50ull * 1000 * 1000 * 1000;

std::wstring free_space_of_windows(const SystemSnapshot& s, uint64_t* free_bytes)
{
    for (const auto& v : s.volumes)
        if (v.system) {
            *free_bytes = v.free;
            return v.letter;
        }
    *free_bytes = 0;
    return {};
}

} // namespace

// ------------------------------------------------------------------ state

std::vector<tweaks::Item> AppShell::tweak_items_all() const
{
    std::vector<tweaks::Item> out;
    const auto a = analysis_.result();
    const unsigned long build = a ? a->snapshot.windows.version.build : 0;
    if (catalog_)
        for (const auto& it : catalog_->items)
            if (build == 0 || it.valid_for(build))
                out.push_back(it);
    for (const auto& act : setup_actions_)
        out.push_back(act.item);
    return out;
}

const tweaks::ItemState* AppShell::tweak_state(const std::wstring& id) const
{
    if (!tweak_states_)
        return nullptr;
    const auto it = tweak_states_->items.find(id);
    return it == tweak_states_->items.end() ? nullptr : &it->second;
}

void AppShell::poll_tweaks()
{
    tweak_states_ = tweaks_.states();
    const auto a = analysis_.result();
    if (a && a->snapshot.taken_at != setup_actions_taken_at_) {
        const bool first = setup_actions_taken_at_ == 0;
        setup_actions_taken_at_ = a->snapshot.taken_at;
        setup_actions_ = tweaks::setup_actions(a->snapshot);
        // New fixes start chosen; the ones already seen keep the user's choice.
        std::set<std::wstring> ids;
        for (const auto& act : setup_actions_) {
            ids.insert(act.item.id);
            if (setup_known_.insert(act.item.id).second)
                setup_chosen_.insert(act.item.id);
        }
        std::erase_if(setup_chosen_, [&](const std::wstring& id) { return !ids.count(id); });
        if (!first || !tweak_states_)
            tweak_read_pending_ = true;
    }
    if (tweak_read_pending_ && a && catalog_ && !tweaks_.busy() && tweaks_.start_read(tweak_items_all()))
        tweak_read_pending_ = false;

    if (tweak_runs_seen_ != tweaks_.runs_finished()) {
        tweak_runs_seen_ = tweaks_.runs_finished();
        show_tweak_result_ = true;
        tweak_choice_.clear();
        startup_choice_.clear();
        const auto run = tweaks_.last_run();
        if (run && run->stopped_for_restore)
            tweak_confirm_ = TweakConfirm::RestoreFailed;
        // The checks of Sistema and the fixes they offer are now old. Not when nothing was applied
        // because of changes outside the app: the new analysis would reload before the user asks.
        if (run && run->changed_outside.empty() && !analysis_.running())
            analysis_.start();
    }
}

void AppShell::reload_system_state()
{
    tweak_choice_.clear();
    startup_choice_.clear();
    tweak_read_pending_ = true;
    if (!analysis_.running())
        analysis_.start();  // Sistema shows the values of the analysis
}

void AppShell::draw_outside_change_banner()
{
    if (!tweaks_.changed_outside())
        return;
    const auto names = tweaks_.outside_changes();
    begin_card("##outside_change", color::rgb(60, 44, 24));
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    const char* label = "Ricarica##outside";
    const float w = ImGui::CalcTextSize("Ricarica").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::BeginGroup();
    status_dot(color::kAttention);
    ImGui::PushFont(fonts().semibold, 0.0f);
    ImGui::TextUnformatted("Qualcosa è cambiato fuori dall'app");
    ImGui::PopFont();
    ImGui::EndGroup();
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w));
    ImGui::BeginDisabled(tweaks_.busy());
    if (primary_button(label))
        reload_system_state();
    ImGui::EndDisabled();
    std::string list;
    constexpr size_t kShown = 6;
    for (size_t i = 0; i < names.size() && i < kShown; ++i)
        list += (list.empty() ? "" : ", ") + u8(names[i]);
    if (names.size() > kShown)
        list += std::format(" e altre {}", names.size() - kShown);
    if (!list.empty())
        text_secondary(("Cambiate: " + list + ".").c_str());
    text_tertiary("Per esempio da Impostazioni di Windows o da Gestione attività. Quello che vedi qui è la lettura di prima: "
                  "finché non premi «Ricarica» l'app non cambia niente.");
    end_card();
}

void AppShell::show_tweak_preview_example()
{
    if (!catalog_)
        return;
    TweakRequest req;
    req.title = L"Impostazioni di Windows";
    for (const wchar_t* id : { L"start.recommendations", L"privacy.tips", L"explorer.this-pc" })
        if (const Item* it = catalog_->find(id))
            req.items.push_back(*it);
    ask_tweak_confirmation(std::move(req));
}

void AppShell::ask_tweak_confirmation(TweakRequest request)
{
    if (request.items.empty())
        return;
    // The value now of every step, for the preview: from the last reading when there is one,
    // else read here (fast reads only; DISM is left to the worker).
    tweak_preview_now_.clear();
    SystemBackend backend;
    // Placeholders (%DisplayVersion%) resolved now: the dialog shows the real value that will be written.
    for (auto& it : request.items)
        for (auto& step : it.steps) {
            std::wstring ignored;
            if (auto v = tweaks::resolve_value(backend, step.value, &ignored))
                step.value = std::move(*v);
        }
    for (const auto& it : request.items) {
        std::vector<std::wstring> now;
        const auto* st = tweak_state(it.id);
        const Item* original = catalog_ ? catalog_->find(it.id) : nullptr;
        const auto& read_steps = original ? original->steps : it.steps;
        for (const auto& step : it.steps) {
            std::optional<tweaks::Value> v;
            for (size_t i = 0; st && i < read_steps.size() && i < st->current.size(); ++i)
                if (read_steps[i].op == step.op && st->current[i])
                    v = st->current[i];
            if (!v && step.op.type != tweaks::OpType::ReservedStorage) {
                std::wstring ignored;
                v = backend.read(step.op, &ignored);
            }
            now.push_back(v ? tweaks::describe_value(step.op, *v) : L"?");
        }
        tweak_preview_now_.push_back(std::move(now));
    }
    tweak_request_ = std::move(request);
    tweak_advanced_ack_ = false;
    tweak_confirm_ = TweakConfirm::Preview;
}

// ------------------------------------------------------------------ cards

void AppShell::draw_tweak_progress_and_result()
{
    if (tweaks_.applying()) {
        begin_card("##tweak_progress");
        card_title("Modifiche in corso");
        text_secondary(u8(tweaks_.progress()).c_str());
        text_tertiary("Non chiudere l'app finché non ha finito.");
        end_card();
        return;
    }
    const auto run = tweaks_.last_run();
    if (!run || !show_tweak_result_)
        return;
    begin_card("##tweak_result");
    status_dot(run->ok() ? color::kOk : color::kAttention);
    ImGui::PushFont(fonts().semibold, 0.0f);
    if (!run->changed_outside.empty())
        ImGui::TextUnformatted("Niente applicato: qualcosa è cambiato fuori dall'app");
    else if (!run->file_error.empty())
        ImGui::TextUnformatted("Niente applicato: il file di ripristino non si salva");
    else if (run->stopped_for_restore)
        ImGui::TextUnformatted("Niente applicato: il punto di ripristino non è riuscito");
    else
        ImGui::TextUnformatted(run->ok() ? "Modifiche applicate" : "Alcune modifiche non sono riuscite");
    ImGui::PopFont();
    if (run->restore_requested && run->restore_verified)
        text_tertiary("Prima è stato creato un punto di ripristino, verificato nell'elenco di Windows.");
    if (!run->changed_outside.empty())
        text_secondary("Dopo l'ultima lettura alcuni valori sono cambiati: l'anteprima non era più giusta. Premi «Ricarica», controlla e riprova.");
    if (!run->file_error.empty())
        text_secondary(("Motivo: " + u8(run->file_error) + ".").c_str());
    if (run->stopped_for_restore)
        text_secondary(("Motivo: " + u8(run->restore_error) + ".").c_str());
    for (const auto& r : run->items) {
        status_dot(r.ok ? color::kOk : color::kAttention);
        ImGui::TextUnformatted(u8(r.title).c_str());
        ImGui::Indent(px(22));
        if (!r.ok)
            text_secondary((u8(r.error) + " Rimessa com'era.").c_str());
        else
            text_tertiary(r.changed == 0 ? "Era già così" : r.changed == 1 ? "1 valore cambiato" : std::format("{} valori cambiati", r.changed).c_str());
        ImGui::Unindent(px(22));
    }
    if (!run->restore_file.empty()) {
        ImGui::Dummy({ 0, px(2) });
        icon_text(icon::kInfo, color::kAccentText, ("File di ripristino: «" + u8(run->restore_file.filename().wstring()) + "».").c_str());
        text_tertiary("Doppio clic sul file per rimettere i valori di prima, anche senza l'app.");
        if (secondary_button("Apri la cartella##tweak_result"))
            open_folder(run->restore_file.parent_path());
    }
    const std::wstring restart = tweaks::restart_text(run->restart);
    if (!restart.empty() && !run->stopped_for_restore) {
        ImGui::Dummy({ 0, px(2) });
        icon_text(icon::kInfo, color::kAccentText, (u8(restart) + ".").c_str());
        if (run->restart == L"explorer") {
            ImGui::BeginDisabled(tweaks_.busy());
            if (secondary_button("Riavvia Esplora file"))
                tweaks_.start_restart_explorer();
            ImGui::EndDisabled();
            ImGui::SameLine();
            text_tertiary("Chiude e riapre la barra delle applicazioni e le finestre di Esplora file.");
        }
    }
    ImGui::Dummy({ 0, px(2) });
    if (secondary_button("Chiudi##tweak_result"))
        show_tweak_result_ = false;
    end_card();
}

// ------------------------------------------------------------------ Sistema: the fixes

const tweaks::SetupAction* AppShell::setup_action_for(const std::wstring& check_id) const
{
    for (const auto& a : setup_actions_)
        if (a.check_id == check_id)
            return &a;
    return nullptr;
}

void AppShell::draw_setup_apply_card()
{
    if (setup_actions_.empty())
        return;
    int chosen = 0;
    for (const auto& a : setup_actions_)
        chosen += setup_chosen_.count(a.item.id) ? 1 : 0;
    begin_card("##setup_apply");
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    ImGui::PushFont(fonts().semibold, 0.0f);
    ImGui::TextUnformatted(setup_actions_.size() == 1 ? "1 voce si sistema da qui"
                                                      : std::format("{} voci si sistemano da qui", setup_actions_.size()).c_str());
    ImGui::PopFont();
    text_tertiary("Hanno la casella. Prima di applicarle l'app salva i valori di adesso in un file di ripristino e crea un punto di ripristino.");
    ImGui::EndGroup();
    const std::string label = chosen == 1 ? "Applica la voce scelta" : std::format("Applica le {} voci scelte", chosen);
    const float w = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w));
    ImGui::BeginDisabled(chosen == 0 || tweaks_.busy() || tweaks_.changed_outside());
    if (primary_button(label.c_str())) {
        TweakRequest req;
        req.title = L"Sistemazioni di Sistema";
        for (const auto& a : setup_actions_)
            if (setup_chosen_.count(a.item.id))
                req.items.push_back(a.item);
        ask_tweak_confirmation(std::move(req));
    }
    ImGui::EndDisabled();
    end_card();
}

// Inside an expanded check row: what the checkbox does, or the editor of the timeouts.
void AppShell::draw_check_fix(const CheckItem& check)
{
    const auto a = analysis_.result();
    if (!a)
        return;
    if (check.id == L"power.sleep" || check.id == L"power.display") {
        if (a->snapshot.power.scheme_guid.empty())
            return;
        const bool display = check.id == L"power.display";
        int& choice = display ? display_choice_ : sleep_choice_;
        const auto& choices = tweaks::timeout_choices();
        const auto current = display ? a->snapshot.power.display_ac_s : a->snapshot.power.sleep_ac_s;
        if (choice < 0 || choice >= static_cast<int>(choices.size())) {
            choice = static_cast<int>(choices.size()) - 1;
            for (size_t i = 0; current && i < choices.size(); ++i)
                if (choices[i] == *current)
                    choice = static_cast<int>(i);
        }
        auto label = [](unsigned s) { return s == 0 ? std::string("Mai") : u8(fmt::duration_seconds(s)); };
        ImGui::Dummy({ 0, px(2) });
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(display ? "Spegni lo schermo dopo" : "Sospendi dopo");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(140));
        if (ImGui::BeginCombo(display ? "##display_timeout" : "##sleep_timeout", label(choices[choice]).c_str())) {
            for (size_t i = 0; i < choices.size(); ++i)
                if (ImGui::Selectable(label(choices[i]).c_str(), static_cast<int>(i) == choice))
                    choice = static_cast<int>(i);
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        const bool same = current && *current == choices[choice] && (!a->snapshot.laptop ||
                          (display ? a->snapshot.power.display_dc_s : a->snapshot.power.sleep_dc_s) == choices[choice]);
        ImGui::BeginDisabled(same || tweaks_.busy() || tweaks_.changed_outside());
        if (secondary_button(display ? "Applica##display" : "Applica##sleep")) {
            TweakRequest req;
            req.title = display ? L"Spegnimento dello schermo" : L"Sospensione";
            req.items.push_back(tweaks::power_timeout_item(a->snapshot, display, choices[choice]));
            ask_tweak_confirmation(std::move(req));
        }
        ImGui::EndDisabled();
        if (a->snapshot.laptop)
            text_tertiary("Vale sia con l'alimentazione sia a batteria.");
        return;
    }
    if (const auto* act = setup_action_for(check.id)) {
        ImGui::Dummy({ 0, px(2) });
        small_heading("Con la casella");
        text_secondary(u8(act->item.explanation).c_str());
        if (!act->item.warning.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
            ImGui::TextWrapped("%s", u8(act->item.warning).c_str());
            ImGui::PopStyleColor();
        }
    }
}

// ------------------------------------------------------------------ dialogs

void AppShell::draw_tweak_confirmations()
{
    static constexpr const char* kPreview = "Applicare queste modifiche?";
    static constexpr const char* kAdvanced = "Voci del livello Avanzato";
    static constexpr const char* kRestoreFailed = "Punto di ripristino non riuscito";
    const char* wanted = nullptr;
    switch (tweak_confirm_) {
    case TweakConfirm::Preview: wanted = kPreview; break;
    case TweakConfirm::Advanced: wanted = kAdvanced; break;
    case TweakConfirm::RestoreFailed: wanted = kRestoreFailed; break;
    default: break;
    }
    if (wanted && !ImGui::IsPopupOpen(wanted))
        ImGui::OpenPopup(wanted);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    const ImVec2 size = { px(620), 0 };
    const float list_h = std::min(px(380), ImGui::GetMainViewport()->WorkSize.y * 0.5f);
    const auto a = analysis_.result();

    // 1. Preview: every value, before → after.
    ImGui::SetNextWindowSize(size);
    if (ImGui::BeginPopupModal(kPreview, nullptr, flags)) {
        if (!tweak_request_) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        const TweakRequest& req = *tweak_request_;
        int values = 0;
        bool advanced = false;
        for (const auto& it : req.items) {
            values += static_cast<int>(it.steps.size());
            advanced = advanced || it.advanced;
        }
        ImGui::TextWrapped("%s", values == 1 ? "1 valore di Windows può cambiare."
                                             : std::format("{} valori di Windows possono cambiare.", values).c_str());
        ImGui::BeginChild("##preview_list", { 0, list_h }, ImGuiChildFlags_Borders);
        for (size_t k = 0; k < req.items.size(); ++k) {
            const Item& it = req.items[k];
            ImGui::PushFont(fonts().semibold, 0.0f);
            ImGui::TextWrapped("%s", u8(it.title).c_str());
            ImGui::PopFont();
            for (size_t j = 0; j < it.steps.size(); ++j) {
                const auto& step = it.steps[j];
                const std::string now = k < tweak_preview_now_.size() && j < tweak_preview_now_[k].size() ? u8(tweak_preview_now_[k][j]) : "?";
                ImGui::Indent(px(12));
                ImGui::PushStyleColor(ImGuiCol_Text, color::kTextTertiary);
                ImGui::TextWrapped("%s", u8(tweaks::describe_target(step.op)).c_str());
                ImGui::PopStyleColor();
                ImGui::Indent(px(12));
                text_secondary((now + "  →  " + u8(tweaks::describe_value(step.op, step.value))).c_str());
                ImGui::Unindent(px(24));
            }
            if (!it.warning.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
                ImGui::TextWrapped("%s", u8(it.warning).c_str());
                ImGui::PopStyleColor();
            }
            ImGui::Dummy({ 0, px(4) });
        }
        ImGui::EndChild();
        const bool only_protection = std::all_of(req.items.begin(), req.items.end(), [](const Item& it) {
            return std::any_of(it.steps.begin(), it.steps.end(), [](const tweaks::Step& s) { return s.op.type == tweaks::OpType::SystemProtection; });
        });
        if (!only_protection)
            text_secondary("Prima l'app crea un punto di ripristino e controlla che ci sia (può volerci un minuto).");
        text_tertiary("Prima di cambiare, l'app salva i valori di adesso in un file di ripristino (MegaDebloater_data\\ripristino): "
                      "doppio clic sul file per rimettere tutto com'era. Per le voci del catalogo basta anche spegnere l'interruttore.");
        const bool outside = tweaks_.changed_outside();
        if (outside) {
            ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
            ImGui::TextWrapped("Mentre guardavi, qualcosa è cambiato fuori dall'app: questi valori non sono più sicuri. "
                               "Annulla e premi «Ricarica».");
            ImGui::PopStyleColor();
        }
        ImGui::Dummy({ 0, px(6) });
        if (secondary_button("Annulla##preview")) {
            tweak_confirm_ = TweakConfirm::None;
            tweak_request_.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(outside);
        const bool go = primary_button(advanced ? "Continua" : "Applica");
        ImGui::EndDisabled();
        if (go) {
            ImGui::CloseCurrentPopup();
            if (advanced) {
                tweak_confirm_ = TweakConfirm::Advanced;
            } else {
                tweak_confirm_ = TweakConfirm::None;
                tweak_request_->restore_point = !only_protection;
                show_tweak_result_ = false;
                tweaks_.start_apply(*tweak_request_);
            }
        }
        ImGui::EndPopup();
    }

    // 2. Advanced: effect, risk and the way back of each item, and an explicit "I understand".
    ImGui::SetNextWindowSize(size);
    if (ImGui::BeginPopupModal(kAdvanced, nullptr, flags)) {
        if (!tweak_request_) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        ImGui::TextWrapped("Queste voci hanno un effetto concreto ma anche un rischio. Si applicano solo se il punto di ripristino riesce.");
        ImGui::BeginChild("##adv_list", { 0, list_h }, ImGuiChildFlags_Borders);
        uint64_t free_bytes = 0;
        const std::wstring letter = a ? free_space_of_windows(a->snapshot, &free_bytes) : L"";
        for (const auto& it : tweak_request_->items) {
            if (!it.advanced)
                continue;
            ImGui::PushFont(fonts().semibold, 0.0f);
            ImGui::TextWrapped("%s", u8(it.title).c_str());
            ImGui::PopFont();
            ImGui::Indent(px(12));
            text_secondary(("Effetto: " + u8(it.effect)).c_str());
            text_secondary(("Rischio: " + u8(it.drawback)).c_str());
            text_secondary(("Per tornare indietro: " + u8(it.undo_text)).c_str());
            if (it.id == L"adv.reserved-storage" && free_bytes && free_bytes < kReservedStorageMinFree) {
                ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
                ImGui::TextWrapped("Su %s restano %s liberi: sotto i 50 GB è sconsigliato.", u8(letter).c_str(), u8(fmt::bytes(free_bytes)).c_str());
                ImGui::PopStyleColor();
            }
            if (it.id == L"adv.hibernation" && a && a->snapshot.laptop) {
                ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
                ImGui::TextWrapped("Questo è un portatile: senza ibernazione, a batteria scarica il PC si spegne e il lavoro non salvato si perde.");
                ImGui::PopStyleColor();
            }
            ImGui::Unindent(px(12));
            ImGui::Dummy({ 0, px(4) });
        }
        ImGui::EndChild();
        ImGui::Checkbox("Ho letto effetto e rischio di ogni voce: voglio applicarle", &tweak_advanced_ack_);
        ImGui::Dummy({ 0, px(6) });
        if (secondary_button("Annulla##advanced")) {
            tweak_confirm_ = TweakConfirm::None;
            tweak_request_.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!tweak_advanced_ack_ || tweaks_.changed_outside());
        if (primary_button("Applica##advanced")) {
            tweak_confirm_ = TweakConfirm::None;
            tweak_request_->restore_point = true;
            show_tweak_result_ = false;
            tweaks_.start_apply(*tweak_request_);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    // 3. The restore point failed: proceed without it only for normal items (plan, 5.9).
    ImGui::SetNextWindowSize(size);
    if (ImGui::BeginPopupModal(kRestoreFailed, nullptr, flags)) {
        const auto run = tweaks_.last_run();
        std::vector<Item> normal;
        int advanced = 0;
        if (tweak_request_)
            for (const auto& it : tweak_request_->items) {
                const bool done = run && std::any_of(run->items.begin(), run->items.end(), [&](const TweakItemResult& r) { return r.id == it.id; });
                if (done)
                    continue;
                if (it.advanced)
                    ++advanced;
                else
                    normal.push_back(it);
            }
        ImGui::TextWrapped("Il punto di ripristino non è riuscito: %s. Finora non è cambiato niente.", run ? u8(run->restore_error).c_str() : "");
        if (run && run->restore_error.find(L"Protezione sistema") != std::wstring::npos)
            text_secondary("Attiva la Protezione sistema dalla pagina Sistema (voce «Protezione sistema»), poi riprova.");
        if (advanced)
            text_secondary("Le voci del livello Avanzato non si applicano senza punto di ripristino.");
        if (!normal.empty())
            text_secondary("Puoi applicare lo stesso le altre voci: il file di ripristino c'è comunque, manca la rete di sicurezza del punto di ripristino.");
        ImGui::Dummy({ 0, px(6) });
        if (secondary_button("Non applicare niente")) {
            tweak_confirm_ = TweakConfirm::None;
            tweak_request_.reset();
            ImGui::CloseCurrentPopup();
        }
        if (!normal.empty()) {
            ImGui::SameLine();
            const std::string label = advanced ? "Applica le altre senza punto di ripristino" : "Applica senza punto di ripristino";
            ImGui::BeginDisabled(tweaks_.changed_outside());
            const bool go = primary_button(label.c_str());
            ImGui::EndDisabled();
            if (go) {
                TweakRequest req;
                req.title = tweak_request_->title;
                req.items = std::move(normal);
                req.restore_point = false;
                tweak_confirm_ = TweakConfirm::None;
                tweak_request_.reset();
                show_tweak_result_ = false;
                tweaks_.start_apply(std::move(req));
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

}

} // namespace md::ui
