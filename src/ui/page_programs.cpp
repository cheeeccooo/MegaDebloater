// Programmi (plan, 5.4): «Installati» lists the desktop programs and the Store apps of the user,
// with search, sort and «Disinstalla»; «Aggiornamenti» uses winget. The programs at startup are in
// Debloat › Avvio. Nothing is removed without the confirmation, and a verified restore point comes
// first (plan, 5.9).

#include "core/format.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/programs_runner.h"
#include "ui/widgets.h"

#include <algorithm>
#include <format>

namespace md::ui {
namespace {

constexpr const char* kConfirmTitle = "Disinstallare?";
constexpr const char* kRestoreTitle = "Punto di ripristino non riuscito##programs";

std::string size_text(const Program& p)
{
    return p.size_known ? u8(fmt::bytes(p.size)) : std::string();
}

std::string detail_text(const Program& p)
{
    std::wstring d = p.publisher;
    if (!p.version.empty())
        d += (d.empty() ? L"" : L" · ") + std::wstring(L"versione ") + p.version;
    if (!p.install_date.empty())
        d += (d.empty() ? L"" : L" · ") + std::wstring(L"installato il ") + fmt::date_ymd(p.install_date);
    return u8(d);
}

// Two lines (name and badge; publisher, version, date), size and «Disinstalla» on the right.
// Returns true when the row (not the button) is clicked; `uninstall` when the button is.
bool program_row(const Program& p, bool expanded, bool can_act, bool& uninstall)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float line_h = ImGui::GetTextLineHeight();
    const float row_h = line_h * 2 + px(10);
    ImGui::SetNextItemAllowOverlap();
    const bool pressed = ImGui::InvisibleButton("##row", { width, row_h });
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered)
        dl->AddRectFilled({ pos.x - px(8), pos.y }, { pos.x + width + px(8), pos.y + row_h }, ImGui::GetColorU32(color::kNavHover), px(6));

    // Right side: chevron, button, size.
    const std::string chevron = glyph(expanded ? icon::kChevronUp : icon::kChevronDown);
    const float cw = ImGui::CalcTextSize(chevron.c_str()).x;
    const float mid = pos.y + row_h * 0.5f;
    dl->AddText({ pos.x + width - cw, mid - line_h * 0.5f }, ImGui::GetColorU32(color::kTextTertiary), chevron.c_str());
    const char* label = "Disinstalla";
    const float bw = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2;
    const float bx = pos.x + width - cw - px(16) - bw;
    ImGui::SetCursorScreenPos({ bx, mid - ImGui::GetFrameHeight() * 0.5f });
    ImGui::BeginDisabled(!can_act || !p.can_uninstall);
    uninstall = secondary_button(label);
    ImGui::EndDisabled();
    if (!p.can_uninstall && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", u8(p.cannot_reason).c_str());
    // Back to the row's own layout: an item of the same size closes it.
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy({ width, row_h });
    const std::string size = size_text(p);
    const float sw = ImGui::CalcTextSize(size.c_str()).x;
    const float size_x = bx - px(16) - sw;
    dl->AddText({ size_x, mid - line_h * 0.5f }, ImGui::GetColorU32(color::kTextSecondary), size.c_str());

    // Left: name, badge, details, clipped before the size.
    const ImVec4 clip = { pos.x, pos.y, size_x - px(14), pos.y + row_h };
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const float y1 = pos.y + px(4), y2 = y1 + line_h + px(2);
    const std::string name = u8(p.name);
    dl->AddText(fonts().semibold, fs, { pos.x, y1 }, ImGui::GetColorU32(color::kText), name.c_str(), nullptr, 0, &clip);
    float x = pos.x + ImGui::CalcTextSize(name.c_str()).x + px(10);
    if (p.store_app && x < clip.z)
        x += draw_badge({ x, y1 }, "App dello Store", color::kAccentText) + px(6);
    if (!p.can_uninstall && x < clip.z)
        draw_badge({ x, y1 }, "Non si toglie", color::kInfo);
    const std::string detail = detail_text(p);
    dl->AddText(font, fs, { pos.x, y2 }, ImGui::GetColorU32(color::kTextTertiary), detail.c_str(), nullptr, 0, &clip);
    return pressed && !uninstall;
}

} // namespace

void AppShell::poll_programs()
{
    if (programs_uninstalls_seen_ != programs_.uninstalls_finished()) {
        programs_uninstalls_seen_ = programs_.uninstalls_finished();
        show_uninstall_result_ = true;
        leftovers_unchecked_.clear();
        if (const auto run = programs_.last_uninstall(); run && run->stopped_for_restore)
            programs_restore_dialog_ = true;
    }
    if (programs_leftovers_seen_ != programs_.leftovers_finished()) {
        programs_leftovers_seen_ = programs_.leftovers_finished();
        show_leftover_result_ = true;
        show_uninstall_result_ = false;
    }
    if (programs_upgrades_seen_ != programs_.upgrades_finished()) {
        programs_upgrades_seen_ = programs_.upgrades_finished();
        show_upgrade_result_ = true;
    }
}

void AppShell::draw_programs_page()
{
    const auto state = programs_.state();
    const bool busy = programs_.busy();
    const bool uninstalling = programs_.uninstalling();

    // Header: title, counts or progress, «Ricarica».
    const float right_edge = ImGui::GetCursorPosX() + ImGui::CalcItemWidth();
    ImGui::PushFont(fonts().semibold, font_size::kTitle);
    ImGui::TextUnformatted("Programmi");
    ImGui::PopFont();
    std::string status;
    if (state) {
        status = std::format("{} programmi installati", state->programs.size());
        if (tweak_states_) {
            int on = 0;
            for (const auto& e : tweak_states_->startup)
                on += e.enabled ? 1 : 0;
            status += on == 1 ? std::string(" · 1 parte all'accensione") : std::format(" · {} partono all'accensione", on);
        }
        if (busy)
            status += " · " + u8(programs_.progress());
    } else if (busy) {
        status = u8(programs_.progress());
    }
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(status.c_str());
    ImGui::PopStyleColor();
    const std::string reload = glyph(icon::kRefresh) + "  Ricarica";
    const float rw = ImGui::CalcTextSize(reload.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right_edge - rw));
    ImGui::BeginDisabled(busy);
    if (secondary_button(reload.c_str()))
        programs_.start_read();
    ImGui::EndDisabled();
    ImGui::Dummy({ 0, px(10) });
    draw_account_banner();

    // Preinstalled apps the catalog suggests removing (plan, 5.4): removed from Debloat › App.
    if (catalog_ && tweak_states_) {
        int removable = 0;
        for (const auto& it : catalog_->items)
            if (it.group == L"apps.bloat")
                if (const auto st = tweak_states_->items.find(it.id); st != tweak_states_->items.end() && st->second.readable && !st->second.active)
                    ++removable;
        if (removable > 0) {
            begin_card("##programs_bloat");
            const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            status_dot(color::kRemovable);
            ImGui::TextUnformatted(removable == 1 ? "1 app arrivata con Windows si può togliere"
                                                  : std::format("{} app arrivate con Windows si possono togliere", removable).c_str());
            const char* label = "Apri Debloat › App";
            const float w = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SameLine();
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w));
            if (secondary_button(label)) {
                int tab = 1;  // «Avvio» comes first
                for (const auto& t : catalog_->tabs) {
                    if (t.id == L"apps")
                        break;
                    ++tab;
                }
                set_debloat_tab(tab);
                select(Section::Debloat);
            }
            text_tertiary("Si tolgono per tutti gli utenti, ognuna con il suo interruttore, e si rimettono dal Microsoft Store.");
            end_card();
        }
    }

    tab_bar("##programs_tabs", { "Installati", "Aggiornamenti" }, programs_tab_);
    ImGui::Dummy({ 0, px(4) });
    if (programs_tab_ == 1) {
        draw_updates_tab();
        return;
    }

    // Running, or the result of the last uninstall.
    if (uninstalling) {
        begin_card("##uninstall_progress");
        card_title(("Disinstallazione di " + u8(programs_pending_ ? programs_pending_->name : L"")).c_str());
        text_secondary(u8(programs_.progress()).c_str());
        end_card();
    } else if (const auto run = programs_.last_uninstall(); run && show_uninstall_result_ && !run->stopped_for_restore) {
        begin_card("##uninstall_result");
        status_dot(run->ok ? color::kOk : color::kAttention);
        ImGui::PushFont(fonts().semibold, 0.0f);
        if (run->ok)
            ImGui::TextUnformatted(("«" + u8(run->name) + "» è stato disinstallato").c_str());
        else if (!run->error.empty())
            ImGui::TextUnformatted(("«" + u8(run->name) + "» non è stato disinstallato").c_str());
        else
            ImGui::TextUnformatted(("«" + u8(run->name) + "» risulta ancora installato").c_str());
        ImGui::PopFont();
        if (!run->error.empty())
            text_secondary(u8(run->error).c_str());
        else if (run->still_installed)
            text_secondary("Se il programma di disinstallazione è ancora aperto, finisci i suoi passi e premi «Ricarica». Se l'hai "
                           "annullato, il programma resta com'era.");
        if (run->restore_requested && run->restore_verified)
            text_tertiary("Prima è stato creato un punto di ripristino, verificato nell'elenco di Windows.");
        else if (!run->restore_requested)
            text_tertiary("Senza punto di ripristino, come hai scelto.");
        if (run->ok && !run->leftovers.empty()) {
            uint64_t chosen_bytes = 0;
            size_t chosen = 0;
            for (const auto& l : run->leftovers)
                if (!leftovers_unchecked_.count(l.path)) {
                    chosen_bytes += l.bytes;
                    ++chosen;
                }
            ImGui::Dummy({ 0, px(4) });
            small_heading("Cosa ha lasciato");
            text_secondary("Il programma di disinstallazione ha lasciato queste cartelle e chiavi del registro, anche negli altri account del PC. "
                           "Sono state cercate con il nome esatto del programma e non contengono altri programmi installati.");
            for (const auto& l : run->leftovers) {
                bool on = !leftovers_unchecked_.count(l.path);
                const std::string label = u8(l.label) + (l.kind == Leftover::Kind::Folder ? "  ·  " + u8(fmt::bytes(l.bytes)) : std::string("  ·  registro"));
                ImGui::PushID(u8(l.path).c_str());
                if (ImGui::Checkbox(label.c_str(), &on)) {
                    if (on)
                        leftovers_unchecked_.erase(l.path);
                    else
                        leftovers_unchecked_.insert(l.path);
                }
                ImGui::PopID();
            }
            ImGui::BeginDisabled(chosen == 0 || programs_.busy());
            if (primary_button(std::format("Togli i residui scelti ({})", u8(fmt::bytes(chosen_bytes))).c_str()))
                leftovers_confirm_ = true;
            ImGui::EndDisabled();
            ImGui::SameLine();
        } else {
            ImGui::Dummy({ 0, px(2) });
        }
        if (secondary_button("Chiudi##uninstall"))
            show_uninstall_result_ = false;
        end_card();
    } else if (const auto lr = programs_.last_leftovers(); lr && show_leftover_result_) {
        const auto& o = lr->outcome;
        begin_card("##leftover_result");
        status_dot(o.problems.empty() && o.file_error.empty() ? color::kOk : color::kAttention);
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextUnformatted(std::format("Residui di «{}»: tolte {} cartelle ({}) e {} chiavi del registro", u8(lr->name), o.folders,
                                           u8(fmt::bytes(o.bytes)), o.keys)
                                   .c_str());
        ImGui::PopFont();
        if (!o.file_error.empty())
            text_secondary(("Il file di ripristino non si scrive, quindi le chiavi del registro sono rimaste: " + u8(o.file_error)).c_str());
        for (const auto& p : o.problems)
            text_tertiary(u8(p).c_str());
        if (!o.restore_file.empty())
            text_tertiary(("Le chiavi tolte sono nel file di ripristino «" + u8(o.restore_file.filename().wstring()) +
                           "»: doppio clic per rimetterle. Le cartelle tolte non si recuperano.")
                              .c_str());
        ImGui::Dummy({ 0, px(2) });
        if (secondary_button("Chiudi##leftovers"))
            show_leftover_result_ = false;
        end_card();
    }

    if (!state) {
        begin_card("##programs_loading");
        icon_text(icon::kRefresh, color::kAccentText, "Sto leggendo i programmi installati…");
        text_secondary("Legge soltanto: non cambia niente.");
        end_card();
        return;
    }
    if (!state->error.empty()) {
        begin_card("##programs_error", color::rgb(60, 44, 24));
        status_dot(color::kAttention);
        ImGui::TextWrapped("%s", u8(state->error).c_str());
        end_card();
    }

    // Search, sort, total of what is shown.
    std::vector<const Program*> shown;
    const std::wstring filter = fold_case(to_wide(programs_filter_));
    uint64_t total = 0;
    for (const auto& p : state->programs) {
        if (!filter.empty() && fold_case(p.name).find(filter) == std::wstring::npos && fold_case(p.publisher).find(filter) == std::wstring::npos)
            continue;
        shown.push_back(&p);
        total += p.size_known ? p.size : 0;
    }
    std::stable_sort(shown.begin(), shown.end(), [this](const Program* a, const Program* b) {
        switch (programs_sort_) {
        case 0: return a->size > b->size;
        case 2: return a->install_date > b->install_date;
        default: return false;  // already by name
        }
    });

    begin_card("##programs_list");
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(px(300));
        ImGui::InputTextWithHint("##programs_filter", "Cerca per nome o editore", programs_filter_, sizeof(programs_filter_));
        ImGui::SameLine(0, px(12));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Ordina per");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(150));
        const char* sorts[] = { "Dimensione", "Nome", "Data" };
        ImGui::Combo("##programs_sort", &programs_sort_, sorts, 3);
        const std::string sum = std::format("{} · {}{}", shown.size() == 1 ? std::string("1 programma") : std::format("{} programmi", shown.size()),
                                            state->sizes_done ? "" : "almeno ", u8(fmt::bytes(total)));
        const float tw = ImGui::CalcTextSize(sum.c_str()).x;
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - tw));
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
        ImGui::TextUnformatted(sum.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Dummy({ 0, px(4) });
    if (shown.empty())
        text_tertiary("Nessun programma corrisponde alla ricerca.");
    for (const Program* p : shown) {
        ImGui::PushID(u8(p->id).c_str());
        const std::string id = "prog:" + u8(p->id);
        const bool open = is_expanded(id);
        bool uninstall = false;
        if (program_row(*p, open, !busy, uninstall))
            toggle(id);
        if (uninstall) {
            programs_pending_ = *p;
            programs_confirm_ = true;
        }
        if (open) {
            ImGui::Indent(px(4));
            if (!p->cannot_reason.empty()) {
                small_heading("Perché non si toglie da qui");
                text_secondary(u8(p->cannot_reason).c_str());
            }
            if (!p->warning.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
                ImGui::TextWrapped("%s", u8(p->warning).c_str());
                ImGui::PopStyleColor();
            }
            if (!p->location.empty()) {
                small_heading("Dove");
                text_tertiary(u8(p->location).c_str());
            }
            if (p->kind == ProgramKind::Desktop) {
                small_heading("Programma di disinstallazione");
                text_tertiary(u8(p->uninstall_command).c_str());
            } else {
                small_heading("Pacchetto");
                text_tertiary(u8(p->package_full_name).c_str());
            }
            ImGui::Unindent(px(4));
            ImGui::Dummy({ 0, px(6) });
        }
        ImGui::PopID();
    }
    end_card();
    ImGui::Dummy({ 0, px(4) });
    icon_text(icon::kShield, color::kOk, "Niente viene disinstallato senza la tua conferma.");

    // Confirmation (plan, 7.1): what happens, the warning, the restore point.
    if (programs_confirm_) {
        ImGui::OpenPopup(kConfirmTitle);
        programs_confirm_ = false;
    }
    ImGui::SetNextWindowSize({ px(560), 0 });
    if (ImGui::BeginPopupModal(kConfirmTitle, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        if (programs_pending_) {
            const Program& p = *programs_pending_;
            ImGui::PushFont(fonts().semibold, 0.0f);
            ImGui::TextWrapped("%s", u8(p.name).c_str());
            ImGui::PopFont();
            const std::string d = detail_text(p) + (p.size_known ? " · " + size_text(p) : std::string());
            text_tertiary(d.c_str());
            ImGui::Dummy({ 0, px(2) });
            if (p.kind == ProgramKind::Store)
                text_secondary("L'app viene tolta per tutti gli utenti del PC e non viene più installata per gli account nuovi né dopo "
                               "gli aggiornamenti di Windows. Windows cancella anche i suoi dati. Se ti servirà di nuovo, si reinstalla dal "
                               "Microsoft Store.");
            else
                text_secondary(("Si apre il programma di disinstallazione di " + (p.publisher.empty() ? std::string("questo programma") : u8(p.publisher)) +
                                ": segui i suoi passi. L'app aspetta che finisca, controlla che il programma sia stato tolto davvero e "
                                "cerca quello che ha lasciato (cartelle e chiavi del registro, anche negli altri account): te lo mostra "
                                "prima di toglierlo. Per riaverlo andrà reinstallato.")
                                   .c_str());
            if (!p.warning.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
                ImGui::TextWrapped("%s", u8(p.warning).c_str());
                ImGui::PopStyleColor();
            }
            text_tertiary("Prima l'app crea un punto di ripristino e controlla che Windows lo elenchi (può volerci un minuto).");
        }
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##uninstall"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button("Disinstalla##confirm")) {
            show_uninstall_result_ = false;
            if (programs_pending_)
                programs_.start_uninstall(*programs_pending_, true);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Leftovers: the list, what cannot be undone.
    constexpr const char* kLeftoversTitle = "Togliere i residui?";
    if (leftovers_confirm_) {
        ImGui::OpenPopup(kLeftoversTitle);
        leftovers_confirm_ = false;
    }
    ImGui::SetNextWindowSize({ px(600), 0 });
    if (ImGui::BeginPopupModal(kLeftoversTitle, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        const auto run = programs_.last_uninstall();
        std::vector<Leftover> chosen;
        if (run)
            for (const auto& l : run->leftovers)
                if (!leftovers_unchecked_.count(l.path))
                    chosen.push_back(l);
        ImGui::TextWrapped("%s", std::format("Stai per togliere {} residui di «{}»:", chosen.size(), run ? u8(run->name) : "").c_str());
        const float list_h = std::min(px(260), ImGui::GetTextLineHeightWithSpacing() * static_cast<float>(chosen.size()) + px(4));
        ImGui::BeginChild("##leftover_list", { 0, list_h });
        for (const auto& l : chosen) {
            ImGui::Bullet();
            ImGui::TextUnformatted(u8(l.label).c_str());
        }
        ImGui::EndChild();
        text_secondary("Le cartelle e i file cancellati non si recuperano: non passano dal Cestino. I file in uso vengono saltati. "
                       "Le chiavi del registro finiscono prima in un file di ripristino.");
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##leftovers"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button("Togli")) {
            if (run)
                programs_.start_remove_leftovers(run->name, chosen);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // The restore point failed: nothing ran; the user decides (plan, 5.9).
    if (programs_restore_dialog_) {
        ImGui::OpenPopup(kRestoreTitle);
        programs_restore_dialog_ = false;
    }
    ImGui::SetNextWindowSize({ px(540), 0 });
    if (ImGui::BeginPopupModal(kRestoreTitle, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        const auto run = programs_.last_uninstall();
        ImGui::TextWrapped("Non è stato possibile creare il punto di ripristino%s, quindi non è stato disinstallato niente.",
                           run && !run->restore_error.empty() ? (": " + u8(run->restore_error)).c_str() : "");
        text_secondary("Puoi disinstallare comunque, senza punto di ripristino, oppure annullare. La Protezione sistema si attiva dalla "
                       "pagina Sistema.");
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##restore"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button("Disinstalla senza punto di ripristino")) {
            show_uninstall_result_ = false;
            if (programs_pending_)
                programs_.start_uninstall(*programs_pending_, false);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AppShell::draw_updates_tab()
{
    const auto updates = programs_.updates();
    const bool busy = programs_.busy();

    // Running, or the result of the last updates.
    if (programs_.upgrading()) {
        begin_card("##upgrade_progress");
        card_title("Aggiornamento in corso");
        text_secondary(u8(programs_.progress()).c_str());
        text_tertiary("Alcuni programmi aprono la propria finestra di installazione: lasciala finire.");
        end_card();
    } else if (const auto run = programs_.last_upgrade(); run && show_upgrade_result_) {
        begin_card("##upgrade_result");
        const bool all_ok = std::all_of(run->items.begin(), run->items.end(), [](const UpgradeRun::Item& i) { return i.ok; });
        status_dot(all_ok ? color::kOk : color::kAttention);
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextUnformatted(all_ok ? "Aggiornamenti completati" : "Alcuni aggiornamenti non sono riusciti");
        ImGui::PopFont();
        for (const auto& i : run->items) {
            status_dot(i.ok ? color::kOk : color::kAttention);
            ImGui::TextUnformatted(u8(i.name).c_str());
            if (!i.error.empty()) {
                ImGui::Indent(px(22));
                text_tertiary(u8(i.error).c_str());
                ImGui::Unindent(px(22));
            }
        }
        ImGui::Dummy({ 0, px(2) });
        if (secondary_button("Chiudi##upgrade"))
            show_upgrade_result_ = false;
        end_card();
    }

    // The search: only on the click (plan, 7.6: no network in the background).
    std::vector<WingetUpgrade> targetable;
    if (updates)
        for (const auto& u : updates->upgrades)
            if (!u.id_truncated)
                targetable.push_back(u);
    begin_card("##updates_head");
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        std::string status;
        if (programs_.checking_updates())
            status = u8(programs_.progress());
        else if (!updates)
            status = "Non ancora cercati";
        else if (!updates->error.empty())
            status = "Ricerca non riuscita";
        else
            status = (updates->upgrades.empty() ? std::string("Tutto aggiornato")
                      : updates->upgrades.size() == 1 ? std::string("1 aggiornamento")
                                                      : std::format("{} aggiornamenti", updates->upgrades.size())) +
                     " · cercati " + u8(fmt::when_utc_ticks(updates->checked_at));
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextUnformatted(status.c_str());
        ImGui::PopFont();
        const std::string search = glyph(icon::kRefresh) + "  Cerca aggiornamenti";
        const std::string all = std::format("Aggiorna tutti ({})", targetable.size());
        const float pad = ImGui::GetStyle().FramePadding.x * 2;
        const float w_search = ImGui::CalcTextSize(search.c_str()).x + pad;
        const float w_all = targetable.empty() ? 0 : ImGui::CalcTextSize(all.c_str()).x + pad + px(8);
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w_search - w_all));
        ImGui::BeginDisabled(busy);
        if (secondary_button(search.c_str()))
            programs_.start_check_updates();
        if (!targetable.empty()) {
            ImGui::SameLine(0, px(8));
            if (primary_button(all.c_str())) {
                programs_upgrade_pending_ = targetable;
                programs_upgrade_confirm_ = true;
            }
        }
        ImGui::EndDisabled();
        text_tertiary("Usa winget, il gestore di pacchetti di Windows. Si collega al suo catalogo solo quando premi «Cerca aggiornamenti».");
        if (updates && !updates->error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, color::kAttention);
            ImGui::TextWrapped("%s", u8(updates->error).c_str());
            ImGui::PopStyleColor();
        }
    }
    end_card();

    if (updates && !updates->upgrades.empty()) {
        begin_card("##updates_list");
        for (const auto& u : updates->upgrades) {
            ImGui::PushID(u8(u.id).c_str());
            const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            ImGui::BeginGroup();
            ImGui::PushFont(fonts().semibold, 0.0f);
            ImGui::TextUnformatted(u8(u.name).c_str());
            ImGui::PopFont();
            const std::string line = u8(u.version) + "  →  " + u8(u.available) + "  ·  " + u8(u.id) +
                                     (u.source.empty() ? std::string() : "  ·  " + u8(u.source));
            ImGui::PushStyleColor(ImGuiCol_Text, color::kTextTertiary);
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
            ImGui::EndGroup();
            const char* label = "Aggiorna";
            const float bw = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SameLine();
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - bw));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));
            ImGui::BeginDisabled(busy || u.id_truncated);
            if (secondary_button(label)) {
                programs_upgrade_pending_ = { u };
                programs_upgrade_confirm_ = true;
            }
            ImGui::EndDisabled();
            if (u.id_truncated && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("winget ha accorciato il nome del pacchetto: aggiornalo con «Aggiorna tutti» da winget nel terminale.");
            ImGui::Dummy({ 0, px(4) });
            ImGui::PopID();
        }
        end_card();
    }

    // Confirmation (plan, 7.1): the list, what happens.
    constexpr const char* kUpgradeTitle = "Aggiornare?";
    if (programs_upgrade_confirm_) {
        ImGui::OpenPopup(kUpgradeTitle);
        programs_upgrade_confirm_ = false;
    }
    ImGui::SetNextWindowSize({ px(560), 0 });
    if (ImGui::BeginPopupModal(kUpgradeTitle, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        const size_t n = programs_upgrade_pending_.size();
        ImGui::TextWrapped("%s", n == 1 ? "Stai per aggiornare 1 programma:" : std::format("Stai per aggiornare {} programmi:", n).c_str());
        const float list_h = std::min(px(280), ImGui::GetTextLineHeightWithSpacing() * static_cast<float>(n) + px(4));
        ImGui::BeginChild("##upgrade_list", { 0, list_h });
        for (const auto& u : programs_upgrade_pending_) {
            ImGui::Bullet();
            ImGui::TextUnformatted((u8(u.name) + " · " + u8(u.version) + " → " + u8(u.available)).c_str());
        }
        ImGui::EndChild();
        text_secondary("winget scarica ogni aggiornamento dal sito del produttore e lo installa, uno alla volta. Alcuni programmi vanno "
                       "chiusi prima, altri aprono la propria finestra di installazione.");
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##upgrade"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button("Aggiorna##confirm")) {
            show_upgrade_result_ = false;
            programs_.start_upgrade(programs_upgrade_pending_);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace md::ui
