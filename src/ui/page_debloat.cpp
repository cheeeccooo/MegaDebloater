// Debloat (plan, 5.7): tabs by topic. «Avvio» lists the programs that start with Windows; the
// other tabs hold the catalog. Every row has a switch (on = the change, or "starts with Windows" in
// Avvio) and, for the catalog, three dots for how much the effect is noticed. The risky items of
// each tab sit at the bottom, in its danger zone. Nothing changes until «Applica»: the preview,
// the restore file and the restore point come from page_tweaks.cpp and the TweakRunner.

#include "core/format.h"
#include "core/log.h"
#include "core/settings_link.h"
#include "platform/system.h"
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
using tweaks::StartupEntry;

constexpr uint64_t kReservedStorageMinFree = 50ull * 1000 * 1000 * 1000;
const ImVec4 kDangerCard = color::rgb(46, 27, 29);

float dot_radius() { return px(4.5f); }
float impact_width() { return tweaks::kMaxImpact * 2 * dot_radius() + (tweaks::kMaxImpact - 1) * px(5); }

const char* impact_text(int impact)
{
    switch (impact) {
    case 3: return "Impatto: si nota molto";
    case 2: return "Impatto: si nota";
    case 1: return "Impatto: si nota poco";
    default: return "Impatto: superfluo";
    }
}

// Filled dots up to `impact`, empty rings after.
void draw_impact(ImDrawList* dl, ImVec2 pos, float line_h, int impact)
{
    const float r = dot_radius();
    for (int i = 0; i < tweaks::kMaxImpact; ++i) {
        const ImVec2 c = { pos.x + r + i * (2 * r + px(5)), pos.y + line_h * 0.5f + px(1) };
        if (i < impact)
            dl->AddCircleFilled(c, r, ImGui::GetColorU32(color::kAccentText));
        else
            dl->AddCircle(c, r - px(0.75f), ImGui::GetColorU32(color::kTextSecondary), 0, px(1.5f));
    }
}

struct Row {
    std::string title;
    std::string detail;            // tertiary text after the title (publisher)
    const char* badge = nullptr;
    ImVec4 badge_color;
    int impact = -1;               // -1: no dots
    std::string state;
    ImVec4 state_color = color::kTextSecondary;
    std::string link_tip;          // non-empty: an icon that opens the same switch in Windows
};

enum class RowClick { None, Row, Link };

// Switch, dots, title, badge, state on the right, link icon, chevron.
RowClick switch_row(const std::string& id, bool& on, bool enabled, bool expanded, const Row& r)
{
    ImGui::BeginDisabled(!enabled);
    toggle_switch(("##sw" + id).c_str(), &on);
    ImGui::EndDisabled();
    ImGui::SameLine(0, px(10));

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float frame_h = ImGui::GetFrameHeight();
    const bool pressed = ImGui::InvisibleButton(("##row" + id).c_str(), { width, frame_h });
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered)
        dl->AddRectFilled({ pos.x - px(6), pos.y - px(2) }, { pos.x + width + px(8), pos.y + frame_h + px(2) },
                          ImGui::GetColorU32(color::kNavHover), px(6));
    const float line_h = ImGui::GetTextLineHeight();
    const float ty = pos.y + (frame_h - line_h) * 0.5f;

    // Right side first: the left texts are clipped before it.
    const std::string chevron = glyph(expanded ? icon::kChevronUp : icon::kChevronDown);
    const float cw = ImGui::CalcTextSize(chevron.c_str()).x;
    dl->AddText({ pos.x + width - cw, ty }, ImGui::GetColorU32(color::kTextTertiary), chevron.c_str());
    // The slot of the link icon is always there, so the states line up in every row.
    float right_x = pos.x + width - cw - px(18);
    bool on_link = false;
    const std::string link = glyph(icon::kOpenExternal);
    const float lw = ImGui::CalcTextSize(link.c_str()).x;
    if (!r.link_tip.empty()) {
        const ImVec2 a = { right_x - lw - px(6), pos.y }, b = { right_x + px(2), pos.y + frame_h };
        const ImVec2 m = ImGui::GetMousePos();
        on_link = hovered && m.x >= a.x && m.x < b.x;
        if (on_link) {
            dl->AddRectFilled({ a.x, pos.y + px(2) }, { b.x, pos.y + frame_h - px(2) }, ImGui::GetColorU32(color::kNavSelected), px(4));
            ImGui::SetTooltip("Apri in Windows: %s", r.link_tip.c_str());
        }
        dl->AddText({ right_x - lw - px(2), ty }, ImGui::GetColorU32(on_link ? color::kAccentText : color::kTextTertiary), link.c_str());
    }
    right_x -= lw + px(18);
    // The state as a pill, right-aligned: the one place that says what the switch means now.
    const ImVec2 bs = badge_size(r.state.c_str());
    const float state_x = right_x - bs.x;
    draw_badge({ state_x, pos.y + (frame_h - bs.y) * 0.5f }, r.state.c_str(), r.state_color);
    const ImVec4 clip = { pos.x, pos.y, state_x - px(14), pos.y + frame_h };

    float x = pos.x;
    if (r.impact >= 0) {
        draw_impact(dl, { x, ty }, line_h, r.impact);
        if (hovered && ImGui::GetMousePos().x < x + impact_width() + px(4))
            ImGui::SetTooltip("%s", impact_text(r.impact));
        x += impact_width() + px(12);
    }
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    dl->AddText(font, size, { x, ty }, ImGui::GetColorU32(enabled ? color::kText : color::kTextSecondary), r.title.c_str(), nullptr, 0, &clip);
    x += ImGui::CalcTextSize(r.title.c_str()).x + px(10);
    if (r.badge && x < clip.z)
        x += draw_badge({ x, ty }, r.badge, r.badge_color) + px(8);
    if (!r.detail.empty() && x < clip.z)
        dl->AddText(font, size, { x, ty }, ImGui::GetColorU32(color::kTextTertiary), r.detail.c_str(), nullptr, 0, &clip);
    if (!pressed)
        return RowClick::None;
    return on_link ? RowClick::Link : RowClick::Row;
}

void open_in_windows(const std::wstring& link)
{
    if (!open_windows_setting(link))
        log::warning(L"Non si apre in Windows: " + link);
}

// Expanded item: where Windows shows the same switch, with a button that opens it.
void where_in_windows(const std::wstring& link, const std::wstring& path, const std::string& id)
{
    detail_gap();
    detail_label("In Windows");
    if (link.empty()) {
        detail_text("Windows non ha un interruttore per questa voce: si cambia solo con un criterio o nel registro.");
        return;
    }
    detail_text(u8(path).c_str());
    if (ghost_button((glyph(icon::kOpenExternal) + "  Apri in Windows##win" + id).c_str()))
        open_in_windows(link);
}

std::wstring windows_free_space(const SystemSnapshot& s, uint64_t* free_bytes)
{
    for (const auto& v : s.volumes)
        if (v.system) {
            *free_bytes = v.free;
            return v.letter;
        }
    *free_bytes = 0;
    return {};
}

void danger_title(const char* note)
{
    ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
    ImGui::PushStyleColor(ImGuiCol_Text, color::kDanger);
    ImGui::TextUnformatted((glyph(icon::kWarning) + "  Zona pericolosa").c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
    text_secondary(note);
    ImGui::Dummy({ 0, px(2) });
}

} // namespace

void AppShell::draw_debloat_page()
{
    page_header("Debloat", "Togli quello che non ti serve. Ogni voce ha un interruttore e si rimette com'era.");
    draw_account_banner();
    draw_tweak_progress_and_result();
    draw_outside_change_banner();
    if (!catalog_) {
        begin_card("##catalog_error", color::rgb(60, 44, 24));
        status_dot(color::kAttention);
        ImGui::TextWrapped("Il catalogo non si legge: %s", u8(catalog_error_).c_str());
        end_card();
    }
    const auto a = analysis_.result();
    const unsigned long build = a ? a->snapshot.windows.version.build : 0;
    const bool busy = tweaks_.busy();
    const bool outside = tweaks_.changed_outside();

    // Counter and buttons, for every tab.
    int to_fix = 0, ok = 0, total = 0, starting = 0;
    if (catalog_)
        for (const auto& it : catalog_->items) {
            if (build && !it.valid_for(build))
                continue;
            ++total;
            const auto* st = tweak_state(it.id);
            if (st && st->active)
                ++ok;
            else if (it.suggested && st && st->readable)
                ++to_fix;
        }
    if (tweak_states_)
        for (const auto& e : tweak_states_->startup)
            starting += e.enabled ? 1 : 0;
    begin_card("##debloat_head");
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::BeginGroup();
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextUnformatted(std::format("{} {} da attivare · {} {} su {} · {} {} all'avvio", to_fix, to_fix == 1 ? "consigliata" : "consigliate",
                                           ok, ok == 1 ? "attiva" : "attive", total, starting, starting == 1 ? "programma" : "programmi")
                                   .c_str());
        ImGui::PopFont();
        if (busy && !tweaks_.applying())
            text_tertiary(u8(tweaks_.progress()).c_str());
        else if (tweak_states_)
            text_tertiary(("Stato letto " + u8(fmt::when_utc_ticks(tweak_states_->read_at)) +
                           ". Interruttore acceso = modifica attiva; nella scheda Avvio = parte all'accensione.")
                              .c_str());
        ImGui::EndGroup();
        const int pending = static_cast<int>(tweak_choice_.size() + startup_choice_.size());
        // «Applica» is always the same button: disabled, with the reason beside it, when nothing is chosen.
        const std::string label = pending <= 1 ? std::string("Applica") : std::format("Applica {} modifiche", pending);
        const char* hint = pending == 0 ? "Nessuna modifica scelta" : nullptr;
        const float w = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
        const float hw = hint ? ImGui::CalcTextSize(hint).x + px(14) : 0.0f;
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w - hw));
        if (hint) {
            ImGui::AlignTextToFramePadding();
            ImGui::PushStyleColor(ImGuiCol_Text, color::kTextTertiary);
            ImGui::TextUnformatted(hint);
            ImGui::PopStyleColor();
            ImGui::SameLine(0, px(14));
        }
        ImGui::BeginDisabled(pending == 0 || busy || outside);
        if (primary_button(label.c_str())) {
            TweakRequest req;
            req.title = L"Debloat";
            for (const auto& [id, wanted] : tweak_choice_) {
                const Item* it = catalog_ ? catalog_->find(id) : nullptr;
                if (!it)
                    continue;
                if (wanted) {
                    req.items.push_back(*it);
                } else {
                    Item back = *it;
                    back.title = L"Come Windows: " + it->title;
                    back.steps = it->windows_default;
                    back.advanced = false;  // going back to Windows' state never needs the second confirmation
                    req.items.push_back(std::move(back));
                }
            }
            if (tweak_states_)
                for (const auto& [id, on] : startup_choice_)
                    for (const auto& e : tweak_states_->startup)
                        if (e.id == id)
                            req.items.push_back(tweaks::startup_item(e, on));
            ask_tweak_confirmation(std::move(req));
        }
        ImGui::EndDisabled();

        ImGui::BeginDisabled(busy || outside || !tweak_states_ || !catalog_);
        if (secondary_button("Scegli le consigliate")) {
            for (const auto& it : catalog_->items) {
                const auto* st = tweak_state(it.id);
                if (it.suggested && (!build || it.valid_for(build)) && st && st->readable && !st->active)
                    tweak_choice_[it.id] = true;
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(busy);
        if (secondary_button((glyph(icon::kRefresh) + "  Ricarica").c_str()))
            reload_system_state();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (secondary_button("File di ripristino")) {
            std::error_code ec;
            std::filesystem::create_directories(tweaks_.restore_dir(), ec);
            open_folder(tweaks_.restore_dir());
        }
        if (pending) {
            ImGui::SameLine();
            if (secondary_button("Lascia tutto com'è")) {
                tweak_choice_.clear();
                startup_choice_.clear();
            }
        }
    }
    end_card();

    draw_settings_reference_card();

    if (!tweak_states_) {
        begin_card("##tweaks_loading");
        icon_text(icon::kRefresh, color::kAccentText, "Sto leggendo lo stato delle impostazioni e dei programmi all'avvio…");
        text_secondary("La lettura non cambia niente.");
        end_card();
        return;
    }

    std::vector<std::string> labels = { "Avvio" };
    if (catalog_)
        for (const auto& t : catalog_->tabs)
            labels.push_back(u8(t.title));
    debloat_tab_ = std::clamp(debloat_tab_, 0, static_cast<int>(labels.size()) - 1);
    tab_bar("##debloat_tabs", labels, debloat_tab_);
    if (debloat_tab_ == 0)
        draw_startup_tab();
    else
        draw_catalog_tab(catalog_->tabs[debloat_tab_ - 1].id);
}

void AppShell::draw_catalog_tab(const std::wstring& tab)
{
    const auto a = analysis_.result();
    const unsigned long build = a ? a->snapshot.windows.version.build : 0;
    const bool busy = tweaks_.busy() || tweaks_.changed_outside();  // switches locked until «Ricarica»
    uint64_t free_bytes = 0;
    const std::wstring windows_letter = a ? windows_free_space(a->snapshot, &free_bytes) : L"";

    if (tab == L"gaming")
        draw_nvidia_card();
    hint("I pallini dicono quanto si nota l'effetto: tre pieni = molto, nessuno = superfluo. Clicca una voce per vedere cosa fa e cosa cambia.");
    ImGui::Dummy({ 0, px(2) });

    auto draw_item = [&](const Item& it, const std::string& gid) {
        const auto* st = tweak_state(it.id);
        const bool active = st && st->active;
        const auto choice = tweak_choice_.find(it.id);
        const bool pending = choice != tweak_choice_.end();
        bool on = pending ? choice->second : active;
        const std::string id = gid + ":" + u8(it.id);
        const bool open = is_expanded(id);
        const bool enabled = st && st->readable && !busy;
        Row r;
        r.title = u8(it.title);
        r.impact = it.impact;
        // One state, in words, where the eye looks: no separate «Consigliata» label that could
        // contradict it.
        if (pending) {
            r.state = on ? "Verrà attivata" : "Tornerà come Windows";
            r.state_color = color::kAccentText;
        } else if (!st) {
            r.state = "…";
        } else if (!st->readable) {
            r.state = "Non letta";
        } else if (st->active) {
            r.state = "Attiva";
            r.state_color = color::kOk;
        } else if (st->partial) {
            r.state = "In parte";
            r.state_color = color::kWarning;
        } else if (it.suggested) {
            r.state = "Consigliata";
            r.state_color = color::kAttention;
        } else {
            r.state = "Come Windows";
        }
        if (!it.settings_link.empty())
            r.link_tip = u8(it.settings_path);
        switch (switch_row(id, on, enabled, open, r)) {
        case RowClick::Row: toggle(id); break;
        case RowClick::Link: open_in_windows(it.settings_link); break;
        case RowClick::None: break;
        }
        if (enabled) {
            if (on == active)
                tweak_choice_.erase(it.id);
            else
                tweak_choice_[it.id] = on;
        }
        if (!open)
            return;
        const float indent = toggle_switch_width() + px(10);
        ImGui::Indent(indent);
        begin_details(("##det" + id).c_str());
        // What it does, then what to know (notes), then the risky parts, then where and how.
        detail_label("Cosa fa");
        detail_text(u8(it.explanation).c_str());
        if (st && !st->readable)
            note(NoteKind::Warning, ("Non letta: " + u8(st->error) + ".").c_str());
        if (st && st->partial)
            note(NoteKind::Info, "In parte: alcuni valori sono già come li vuole la voce, altri no (per esempio l'interruttore di Impostazioni è "
                                 "già spento ma manca il criterio). Accendendo la voce si completano.");
        if (it.id == L"adv.reserved-storage" && free_bytes && free_bytes < kReservedStorageMinFree)
            note(NoteKind::Warning, std::format("Su {} restano {} liberi: sotto i 50 GB è sconsigliato.", u8(windows_letter),
                                                u8(fmt::bytes(free_bytes))).c_str());
        if (it.id == L"adv.hibernation" && a && a->snapshot.laptop)
            note(NoteKind::Warning, "Questo è un portatile: senza ibernazione, a batteria scarica il PC si spegne e il lavoro non salvato si perde.");
        if (!it.warning.empty())
            note(NoteKind::Warning, u8(it.warning).c_str());
        if (const std::wstring rs = tweaks::restart_text(it.restart); !rs.empty())
            note(NoteKind::Info, (u8(rs) + ".").c_str());
        if (it.advanced) {
            detail_gap();
            detail_label("Effetto");
            detail_text(u8(it.effect).c_str());
            detail_gap();
            detail_label("Rischio");
            detail_text(u8(it.drawback).c_str());
            detail_gap();
            detail_label("Come si torna indietro");
            detail_text(u8(it.undo_text).c_str());
        }
        where_in_windows(it.settings_link, it.settings_path, id);
        detail_gap();
        detail_label("Cosa cambia in Windows");
        for (size_t i = 0; i < it.steps.size(); ++i) {
            const auto& step = it.steps[i];
            const bool known = st && i < st->current.size() && st->current[i];
            const std::string now = known ? u8(tweaks::describe_value(step.op, *st->current[i])) : "non letto";
            const std::string want = u8(tweaks::describe_value(step.op, step.value));
            const bool same = known && st->steps.size() > i && st->steps[i] == tweaks::StepState::Matches;
            detail_code(u8(tweaks::describe_target(step.op)).c_str());
            ImGui::Indent(px(14));
            detail_text((same ? "Adesso: " + now + "  ·  già come lo vuole la voce" : "Adesso: " + now + "   →   con la voce: " + want).c_str());
            ImGui::Unindent(px(14));
        }
        end_details();
        ImGui::Unindent(indent);
    };

    std::vector<const Item*> danger;
    int shown = 0;
    for (const auto& g : catalog_->groups) {
        if (g.tab != tab)
            continue;
        std::vector<const Item*> items;
        for (const auto& it : catalog_->items)
            if (it.group == g.id && (!build || it.valid_for(build)))
                (it.advanced ? danger : items).push_back(&it);
        if (items.empty())
            continue;
        ++shown;
        const std::string gid = "tw:" + u8(g.id);
        begin_card(("##card" + gid).c_str());
        {
            const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
            ImGui::TextUnformatted(u8(g.title).c_str());
            ImGui::PopFont();
            const char* select_label = "Seleziona tutto";
            const float w = ImGui::CalcTextSize(select_label).x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SameLine();
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w));
            ImGui::BeginDisabled(busy);
            if (secondary_button((std::string(select_label) + "##" + gid).c_str()))
                for (const Item* it : items) {
                    const auto* st = tweak_state(it->id);
                    if (st && st->readable && !st->active)
                        tweak_choice_[it->id] = true;
                }
            ImGui::EndDisabled();
        }
        if (!g.note.empty())
            text_tertiary(u8(g.note).c_str());
        for (const Item* it : items)
            draw_item(*it, gid);
        end_card();
    }
    if (shown == 0 && danger.empty())
        text_secondary("Niente in questa scheda per questa versione di Windows.");
    if (shown == 0 && !danger.empty())
        text_secondary("Per ora qui ci sono solo voci della zona pericolosa.");
    if (!danger.empty()) {
        begin_card(("##danger:" + u8(tab)).c_str(), kDangerCard);
        danger_title("Effetto concreto ma anche un rischio. Mai preselezionate: prima di applicarle servono un punto di ripristino riuscito "
                     "e una seconda conferma.");
        for (const Item* it : danger)
            draw_item(*it, "tw:danger");
        end_card();
    }
}

void AppShell::draw_startup_tab()
{
    const bool busy = tweaks_.busy() || tweaks_.changed_outside();  // switches locked until «Ricarica»
    const auto& list = tweak_states_->startup;

    auto draw_entry = [&](const StartupEntry& e) {
        const auto choice = startup_choice_.find(e.id);
        const bool pending = choice != startup_choice_.end();
        bool on = pending ? choice->second : e.enabled;
        const std::string id = "su:" + u8(e.id);
        const bool open = is_expanded(id);
        const bool enabled = !busy && !e.policy;
        Row r;
        r.title = u8(e.display_name());
        r.detail = u8(e.publisher);
        if (pending) {
            r.state = on ? "Ripartirà all'avvio" : "Non partirà più";
            r.state_color = color::kAccentText;
        } else if (e.policy) {
            r.state = e.enabled ? "Parte (criterio)" : "Non parte (criterio)";
        } else if (e.enabled) {
            r.state = "Parte all'avvio";
            r.state_color = color::kAttention;
        } else {
            r.state = "Non parte";
        }
        r.link_tip = "Impostazioni › App › Avvio";
        switch (switch_row(id, on, enabled, open, r)) {
        case RowClick::Row: toggle(id); break;
        case RowClick::Link: open_in_windows(kStartupAppsLink); break;
        case RowClick::None: break;
        }
        if (enabled) {
            if (on == e.enabled)
                startup_choice_.erase(e.id);
            else
                startup_choice_[e.id] = on;
        }
        if (!open)
            return;
        const float indent = toggle_switch_width() + px(10);
        ImGui::Indent(indent);
        begin_details(("##det" + id).c_str());
        detail_label("Da dove parte");
        detail_text(u8(tweaks::startup_source_text(e.source)).c_str());
        if (e.description != e.name)
            detail_code(("Nome della voce: " + u8(e.name)).c_str());
        if (e.policy)
            note(NoteKind::Info, "Lo decide un criterio di Windows: si cambia solo togliendo il criterio.");
        detail_gap();
        detail_label("Comando");
        detail_code(u8(e.command).c_str());
        where_in_windows(kStartupAppsLink, L"Impostazioni › App › Avvio (lo stesso interruttore di Gestione attività › App di avvio)", id);
        detail_gap();
        detail_label("Valore che cambia");
        detail_code(u8(tweaks::describe_target(e.approval)).c_str());
        end_details();
        ImGui::Unindent(indent);
    };

    std::vector<const StartupEntry*> normal, danger;
    for (const auto& e : list)
        (e.windows_component ? danger : normal).push_back(&e);

    begin_card("##startup");
    ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
    ImGui::TextUnformatted("Programmi all'accensione");
    ImGui::PopFont();
    text_tertiary("Acceso = parte quando accendi il PC. Spegnerlo non disinstalla niente: è lo stesso interruttore di Gestione attività. "
                  "Vale dal prossimo avvio.");
    ImGui::Dummy({ 0, px(2) });
    if (normal.empty())
        text_secondary("Nessun programma parte all'accensione, a parte i componenti di Windows qui sotto.");
    for (const StartupEntry* e : normal)
        draw_entry(*e);
    end_card();

    if (!danger.empty()) {
        begin_card("##danger:startup", kDangerCard);
        danger_title("Componenti di Windows o dei driver: spegnerli può togliere icone (come Sicurezza di Windows) o funzioni dei driver. "
                     "Servono un punto di ripristino riuscito e una seconda conferma.");
        for (const StartupEntry* e : danger)
            draw_entry(*e);
        end_card();
    }
}

} // namespace md::ui
