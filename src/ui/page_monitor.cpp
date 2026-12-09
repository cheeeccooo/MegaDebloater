// Monitor (plan, 5.11): what runs now and what weighed most, with the steps to stop it by hand.
// Information only: no button here stops, kills or disables anything; the buttons open the place
// in Windows (Servizi, Utilità di pianificazione, Impostazioni, Gestione attività) or a Debloat item.

#include "core/claude.h"
#include "core/data_dir.h"
#include "core/format.h"
#include "core/log.h"
#include "core/monitor.h"
#include "platform/claude.h"
#include "platform/fileops.h"
#include "platform/system.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <format>

namespace md::ui {
namespace {

using monitor::Kind;

ImVec4 kind_color(Kind k)
{
    switch (k) {
    case Kind::Bloat: return color::kAttention;
    case Kind::Optional: return color::kWarning;
    case Kind::Unknown: return color::kAccentText;
    default: return color::kInfo;
    }
}

const char* kind_label(Kind k)
{
    switch (k) {
    case Kind::Essential: return "Essenziale";
    case Kind::Windows: return "Di Windows";
    case Kind::Optional: return "Facoltativo";
    case Kind::Bloat: return "Da fermare";
    default: return "Da valutare";
    }
}

const char* verdict_label(const std::wstring& v)
{
    if (v == L"ferma")
        return "Claude: fermalo";
    if (v == L"facoltativo")
        return "Claude: dipende";
    return "Claude: lascialo";
}

ImVec4 verdict_color(const std::wstring& v)
{
    if (v == L"ferma")
        return color::kAttention;
    if (v == L"facoltativo")
        return color::kWarning;
    return color::kOk;
}

std::string cpu_text(double cpu)
{
    if (cpu < 0.05)
        return "0%";
    return u8(fmt::decimal(cpu, cpu < 10 ? 1 : 0)) + "%";
}

std::string mb_text(double mb)
{
    return u8(fmt::bytes(static_cast<uint64_t>(std::max(0.0, mb) * 1048576.0)));
}

const monitor::Advice* find_advice(const ClaudeJob& job, const std::wstring& key)
{
    if (job.status != ClaudeJob::Status::Done || !job.answer)
        return nullptr;
    for (const auto& a : job.answer->advice)
        if (a.key == key)
            return &a;
    return nullptr;
}

// Claude never makes an essential process stoppable.
bool advice_applies(const monitor::Advice* a, Kind k)
{
    return a && k != Kind::Essential;
}

void open_place(const std::wstring& link)
{
    if (!open_windows_setting(link))
        log::warning(L"Monitor: non si apre in Windows: " + link);
}

std::string clock_of(int64_t unix_seconds)
{
    const int64_t ticks = unix_seconds * 10'000'000 + 116444736000000000LL;
    return u8(fmt::when_utc_ticks(ticks));
}

// A row: title and detail on the left, pills, then CPU / memory / disk in fixed columns, chevron.
bool monitor_row(const std::string& id, const std::string& title, const std::string& detail, const std::vector<std::pair<std::string, ImVec4>>& pills,
                 const std::string& c1, const std::string& c2, const std::string& c3, bool expanded, bool dim)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float frame_h = ImGui::GetFrameHeight();
    const bool pressed = ImGui::InvisibleButton(("##row" + id).c_str(), { width, frame_h });
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered)
        dl->AddRectFilled({ pos.x - px(6), pos.y - px(2) }, { pos.x + width + px(6), pos.y + frame_h + px(2) }, ImGui::GetColorU32(color::kNavHover),
                          px(6));
    const float line_h = ImGui::GetTextLineHeight();
    const float ty = pos.y + (frame_h - line_h) * 0.5f;
    const std::string chevron = glyph(expanded ? icon::kChevronUp : icon::kChevronDown);
    const float cw = ImGui::CalcTextSize(chevron.c_str()).x;
    dl->AddText({ pos.x + width - cw, ty }, ImGui::GetColorU32(color::kTextTertiary), chevron.c_str());
    // Columns, right-aligned: disk, memory, CPU.
    const float col = px(86);
    float right = pos.x + width - cw - px(16);
    for (const std::string* v : { &c3, &c2, &c1 }) {
        const float w = ImGui::CalcTextSize(v->c_str()).x;
        dl->AddText({ right - w, ty }, ImGui::GetColorU32(color::kTextSecondary), v->c_str());
        right -= col;
    }
    right += col - px(70);
    // Pills right before the columns.
    float pill_x = right;
    for (auto it = pills.rbegin(); it != pills.rend(); ++it) {
        const ImVec2 bs = badge_size(it->first.c_str());
        pill_x -= bs.x;
        draw_badge({ pill_x, pos.y + (frame_h - bs.y) * 0.5f }, it->first.c_str(), it->second);
        pill_x -= px(6);
    }
    const ImVec4 clip = { pos.x, pos.y, pill_x - px(10), pos.y + frame_h };
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    dl->AddText(font, size, { pos.x, ty }, ImGui::GetColorU32(dim ? color::kTextSecondary : color::kText), title.c_str(), nullptr, 0, &clip);
    const float x = pos.x + ImGui::CalcTextSize(title.c_str()).x + px(10);
    if (!detail.empty() && x < clip.z)
        dl->AddText(font, size, { x, ty }, ImGui::GetColorU32(color::kTextTertiary), detail.c_str(), nullptr, 0, &clip);
    return pressed;
}

void column_header(const char* c1, const char* c2, const char* c3)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const std::string chevron = glyph(icon::kChevronDown);
    const float cw = ImGui::CalcTextSize(chevron.c_str()).x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(nullptr, font_size::kSmall);
    float right = pos.x + width - cw - px(16);
    for (const char* v : { c3, c2, c1 }) {
        const float w = ImGui::CalcTextSize(v).x;
        dl->AddText({ right - w, pos.y }, ImGui::GetColorU32(color::kTextTertiary), v);
        right -= px(86);
    }
    ImGui::Dummy({ width, ImGui::GetTextLineHeight() });
    ImGui::PopFont();
}

} // namespace

// ------------------------------------------------------------------ Claude

void AppShell::monitor_ask_claude(bool analysis, const std::wstring& prompt)
{
    if (!monitor_)
        return;
    const std::filesystem::path dir = monitor_->claude_dir();
    const std::string processes = monitor_->processes_markdown();
    if (processes.empty()) {
        claude_message_ = L"Il Monitor non ha ancora letto i processi: aspetta qualche secondo e riprova.";
        claude_dialog_ = true;
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::wstring error;
    if (!write_file_atomically(dir / L"processi.md", processes, &error) ||
        !write_file_atomically(dir / L"storico.md", monitor_->history_markdown(), &error) ||
        !write_file_atomically(dir / L"CLAUDE.md", monitor::claude_md_for_monitor(executable_path().wstring()), &error)) {
        claude_message_ = L"Non riesco a preparare la cartella " + dir.wstring() + L": " + error;
        claude_dialog_ = true;
        log::error(L"Monitor con Claude: " + claude_message_);
        return;
    }
    const auto claude = find_claude();
    if (claude.empty()) {
        claude_missing_ = true;
        claude_dialog_ = true;
        claude_message_.clear();
        return;
    }
    if (!analysis) {
        if (open_claude(dir, claude, prompt))
            log::info(L"Monitor: Claude Code aperto in " + dir.wstring());
        else {
            claude_message_ = L"Non riesco ad aprire il terminale con Claude Code. I file sono comunque in " + dir.wstring() + L".";
            claude_dialog_ = true;
        }
        return;
    }
    for (const wchar_t* name : { L"fine.txt", L"risposta.json", L"risposta.tmp", L"errori.txt" })
        std::filesystem::remove(dir / name, ec);
    if (start_claude_background(dir, claude, prompt)) {
        monitor_->claude_started();
        log::info(L"Monitor: analisi di Claude avviata in " + dir.wstring());
    } else {
        claude_message_ = L"Non riesco ad avviare Claude Code in background. Prova «Parla con Claude».";
        claude_dialog_ = true;
        log::warning(L"Monitor: analisi di Claude non avviata");
    }
}

void AppShell::draw_monitor_claude_card(const ClaudeJob& job)
{
    if (job.status == ClaudeJob::Status::None)
        return;
    begin_card("##monitor_claude");
    if (job.status == ClaudeJob::Status::Running) {
        const int64_t elapsed = std::max<int64_t>(0, static_cast<int64_t>(std::time(nullptr)) - job.started_at);
        icon_text(icon::kRefresh, color::kAccentText,
                  std::format("Claude sta analizzando i processi… ({}:{:02})", elapsed / 60, elapsed % 60).c_str());
        text_tertiary("Gira in background con i tuoi diritti normali e può solo leggere i file della cartella e cercare sul web. Di solito ci "
                      "mette uno o due minuti.");
    } else if (job.status == ClaudeJob::Status::Failed) {
        status_dot(color::kAttention);
        ImGui::TextWrapped("L'analisi di Claude non è riuscita.");
        text_secondary(u8(job.error).c_str());
    } else if (job.answer) {
        card_title("Il parere di Claude");
        if (job.finished_at)
            text_tertiary(("Analisi " + clock_of(job.finished_at) + ". I consigli sono anche accanto alle righe (etichetta «Claude»).").c_str());
        if (!job.answer->summary.empty())
            ImGui::TextWrapped("%s", u8(job.answer->summary).c_str());
    }
    if (job.status != ClaudeJob::Status::Running) {
        ImGui::Dummy({ 0, px(2) });
        if (ghost_button("Nascondi##claude_monitor"))
            monitor_->forget_claude_answer();
    }
    end_card();
}

void AppShell::open_debloat_item(const std::wstring& id)
{
    if (!catalog_)
        return;
    const tweaks::Item* it = catalog_->find(id);
    if (!it)
        return;
    const std::wstring tab = catalog_->tab_of(*it);
    for (size_t i = 0; i < catalog_->tabs.size(); ++i)
        if (catalog_->tabs[i].id == tab)
            debloat_tab_ = static_cast<int>(i) + 1;
    expand(it->advanced ? "tw:danger:" + u8(id) : "tw:" + u8(it->group) + ":" + u8(id));
    select(Section::Debloat);
}

// ------------------------------------------------------------------ page

void AppShell::draw_monitor_page()
{
    page_header("Monitor", "Cosa gira sul PC, quanto pesa e come fermare a mano quello che non serve.");
    if (!monitor_) {
        text_secondary("Il Monitor non è disponibile.");
        return;
    }
    monitor_->set_visible();
    const auto s = monitor_->state();
    const ClaudeJob job = monitor_->claude_job();
    if (!monitor_->knowledge()) {
        begin_card("##monitor_kb", color::rgb(60, 44, 24));
        status_dot(color::kAttention);
        ImGui::TextWrapped("La base di conoscenza del Monitor non si legge: %s", u8(monitor_->knowledge_error()).c_str());
        end_card();
    }
    if (!s) {
        begin_card("##monitor_loading");
        icon_text(icon::kRefresh, color::kAccentText, "Sto leggendo i processi…");
        end_card();
        return;
    }

    // Head: totals and Claude.
    int counts[monitor::kKindCount] = {};
    int suspicious = 0, processes = 0;
    double cpu = 0;
    for (const auto& g : s->groups) {
        ++counts[static_cast<int>(g.kind)];
        suspicious += g.suspicious ? 1 : 0;
        processes += static_cast<int>(g.pids.size());
        cpu += g.cpu;
    }
    begin_card("##monitor_head");
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::BeginGroup();
        ImGui::PushFont(fonts().semibold, 0.0f);
        const uint64_t used = s->sample.ram_total - std::min(s->sample.ram_total, s->sample.ram_available);
        ImGui::TextUnformatted(std::format("CPU {} · Memoria {} su {} · {} processi in {} gruppi", cpu_text(std::min(100.0, cpu)), u8(fmt::bytes(used)),
                                           u8(fmt::bytes(s->sample.ram_total)), processes, s->groups.size())
                                   .c_str());
        ImGui::PopFont();
        std::string line = std::format("Da fermare: {} · Da valutare: {} · Facoltativi: {}", counts[static_cast<int>(Kind::Bloat)],
                                       counts[static_cast<int>(Kind::Unknown)], counts[static_cast<int>(Kind::Optional)]);
        if (suspicious)
            line += std::format(" · Sospetti: {}", suspicious);
        text_secondary(line.c_str());
        ImGui::EndGroup();
        const char* analyze = "Analizza con Claude";
        const char* chat = "Parla con Claude";
        const float pad = ImGui::GetStyle().FramePadding.x * 2;
        const float w = ImGui::CalcTextSize(analyze).x + ImGui::CalcTextSize(chat).x + pad * 2 + px(8);
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right - w));
        ImGui::BeginDisabled(job.status == ClaudeJob::Status::Running);
        if (primary_button(analyze))
            monitor_ask_claude(true, monitor::prompt_monitor_analysis());
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Claude Code legge l'elenco dei processi e lo storico (senza il tuo nome utente) e dice cosa fermare e come. "
                              "Gira in background, non cambia niente e ci mette uno o due minuti. Consuma una parte del tuo limite d'uso di Claude.");
        ImGui::SameLine(0, px(8));
        if (secondary_button(chat))
            monitor_ask_claude(false, monitor::prompt_monitor_chat());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Apre Claude Code in un terminale con l'elenco dei processi, per fargli domande.");
    }
    hint("Solo informazioni: l'app non ferma e non disattiva niente da qui. Per ogni voce ti dice come farlo a mano e apre il punto "
         "giusto di Windows. Gli «Essenziali» non vanno mai fermati.");
    end_card();
    draw_monitor_claude_card(job);

    tab_bar("##monitor_tabs", { "In tempo reale", "Cosa mi sta bloatando" }, monitor_tab_);
    if (monitor_tab_ == 0)
        draw_monitor_live(*s, job);
    else
        draw_monitor_bloat(*s, job);
}

void AppShell::draw_monitor_group(const monitor::Group& g, const monitor::Advice* advice, const std::string& id)
{
    const monitor::Knowledge* kb = monitor_->knowledge();
    const monitor::Known* k = kb && !g.known_id.empty() ? kb->find(g.known_id) : nullptr;
    begin_details(("##det" + id).c_str());
    if (g.suspicious)
        note(NoteKind::Danger, u8(g.reason).c_str());
    detail_label("Cos'è");
    if (k) {
        detail_text(u8(k->explanation).c_str());
        if (!k->advice.empty())
            detail_text(u8(k->advice).c_str());
    } else if (!g.reason.empty() && !g.suspicious) {
        detail_text(u8(g.reason).c_str());
    } else if (!g.suspicious) {
        detail_text("La base dell'app non lo descrive.");
    }
    if (g.kind == Kind::Essential) {
        note(NoteKind::Ok, "Essenziale: serve a Windows per funzionare. Non va fermato, e l'app non lo consiglia mai.");
    }
    if (advice_applies(advice, g.kind)) {
        detail_gap();
        detail_label("Il parere di Claude");
        detail_text((std::string(verdict_label(advice->verdict)) + ". " + u8(advice->reason)).c_str());
        if (!advice->how.empty())
            detail_text(("Come: " + u8(advice->how)).c_str());
        if (g.kind == Kind::Windows && advice->verdict == L"ferma")
            note(NoteKind::Warning, "È un componente di Windows: prima di cambiarlo crea un punto di ripristino (Sistema › Protezione sistema).");
    }

    if (!g.launchers.empty()) {
        detail_gap();
        detail_label("Cosa lo fa partire");
        for (const auto& l : g.launchers) {
            std::wstring t;
            switch (l.type) {
            case monitor::LauncherType::Service: t = L"Servizio «" + l.text + L"» (" + l.id + L")"; break;
            case monitor::LauncherType::Startup: t = L"Avvio di Windows: «" + l.text + L"», " + l.state; break;
            case monitor::LauncherType::Task: t = L"Attività pianificata " + l.id + L", " + l.state; break;
            case monitor::LauncherType::Background: t = L"App dello Store in background: " + l.state; break;
            case monitor::LauncherType::Parent: t = L"Lo apre «" + l.text + L"» (" + l.state + L")"; break;
            }
            detail_text(("• " + u8(t)).c_str());
        }
    }

    if (g.kind != Kind::Essential && kb) {
        std::map<std::wstring, std::wstring> titles;
        if (catalog_)
            for (const auto& it : catalog_->items)
                titles[it.id] = it.title;
        const auto steps = monitor::manual_steps(g, *kb, titles);
        if (!steps.empty()) {
            detail_gap();
            detail_label("Come fermarlo a mano");
            int n = 0;
            for (const auto& st : steps) {
                ++n;
                detail_text(std::format("{}. {}", n, u8(st.text)).c_str());
                if (!st.link.empty()) {
                    ImGui::Indent(px(14));
                    if (ghost_button((glyph(icon::kOpenExternal) + "  " + u8(st.link_label) + "##" + id + std::to_string(n)).c_str()))
                        open_place(st.link);
                    ImGui::Unindent(px(14));
                }
                if (!st.catalog_item.empty()) {
                    ImGui::Indent(px(14));
                    if (ghost_button((glyph(icon::kChevronRight) + "  Vai alla voce del Debloat##" + id + std::to_string(n)).c_str()))
                        open_debloat_item(st.catalog_item);
                    ImGui::Unindent(px(14));
                }
            }
            if (std::any_of(steps.begin(), steps.end(), [](const monitor::ManualStep& s) { return s.warning; }))
                note(NoteKind::Warning, "È un componente di Windows o di un driver: cambialo solo se sai cosa fa, e prima crea un punto di ripristino.");
        }
    }

    detail_gap();
    detail_label("Dettagli");
    if (!g.path.empty())
        detail_code(u8(g.path).c_str());
    std::string who;
    if (!g.company.empty())
        who = u8(g.company);
    if (!g.signer.empty())
        who += (who.empty() ? "" : " · ") + std::string("firmato da ") + u8(g.signer);
    if (!who.empty())
        detail_code(who.c_str());
    if (!g.services.empty()) {
        std::wstring names;
        for (const auto& sv : g.services)
            names += (names.empty() ? L"" : L", ") + sv.name;
        detail_code(("Servizi: " + u8(names)).c_str());
    }
    if (!g.package_family.empty())
        detail_code(("Pacchetto: " + u8(g.package_family)).c_str());
    std::string pids;
    for (size_t i = 0; i < g.pids.size() && i < 12; ++i)
        pids += (i ? ", " : "") + std::to_string(g.pids[i]);
    if (g.pids.size() > 12)
        pids += std::format(" e altri {}", g.pids.size() - 12);
    if (!g.pids.empty())
        detail_code(std::format("{} {}: {}", g.pids.size(), g.pids.size() == 1 ? "processo, PID" : "processi, PID", pids).c_str());
    if (g.kind != Kind::Essential) {
        ImGui::Dummy({ 0, px(2) });
        if (ghost_button(("Chiedi a Claude su questo##" + id).c_str()))
            monitor_ask_claude(false, monitor::prompt_monitor_group(g.title, g.key));
    }
    end_details();
}

void AppShell::draw_monitor_live(const MonitorState& s, const ClaudeJob& job)
{
    // Filters: what to look at first. «Da fermare» also holds what Claude says to stop and the suspicious ones.
    auto stop_list = [&](const monitor::Group& g) {
        if (g.kind == Kind::Essential)
            return false;
        const auto* a = find_advice(job, g.key);
        return g.kind == Kind::Bloat || g.suspicious || (a && a->verdict == L"ferma");
    };
    int n_stop = 0, n_eval = 0, n_opt = 0, n_win = 0, n_ess = 0;
    for (const auto& g : s.groups) {
        if (stop_list(g))
            ++n_stop;
        else if (g.kind == Kind::Unknown)
            ++n_eval;
        else if (g.kind == Kind::Optional)
            ++n_opt;
        else if (g.kind == Kind::Windows)
            ++n_win;
        else if (g.kind == Kind::Essential)
            ++n_ess;
    }
    if (!monitor_filter_chosen_) {
        monitor_filter_ = n_stop > 0 ? 0 : 5;
        monitor_filter_chosen_ = true;
    }
    const std::vector<std::string> labels = { std::format("Da fermare ({})", n_stop), std::format("Da valutare ({})", n_eval),
                                              std::format("Facoltativi ({})", n_opt), std::format("Di Windows ({})", n_win),
                                              std::format("Essenziali ({})", n_ess), std::format("Tutti ({})", s.groups.size()) };
    tab_bar("##monitor_filter", labels, monitor_filter_);
    auto shown = [&](const monitor::Group& g) {
        switch (monitor_filter_) {
        case 0: return stop_list(g);
        case 1: return !stop_list(g) && g.kind == Kind::Unknown;
        case 2: return !stop_list(g) && g.kind == Kind::Optional;
        case 3: return !stop_list(g) && g.kind == Kind::Windows;
        case 4: return g.kind == Kind::Essential;
        default: return true;
        }
    };

    begin_card("##monitor_live");
    static const char* kNotes[] = {
        "Superflui per la base dell'app, quelli che Claude consiglia di fermare e i sospetti. Apri una riga per i passi da fare a mano.",
        "Programmi che l'app non conosce: apri la riga per i dettagli, o premi «Analizza con Claude».",
        "Servono solo se usi quello che fanno: la riga dice cosa.",
        "Componenti di Windows o dei driver: lasciali, salvo un motivo preciso.",
        "Servono a Windows per funzionare: non vanno mai fermati.",
        "Tutto quello che gira, dal più pesante.",
    };
    text_tertiary(kNotes[std::clamp(monitor_filter_, 0, 5)]);
    ImGui::Dummy({ 0, px(2) });
    column_header("CPU", "Memoria", "Disco");
    int rows = 0;
    for (const auto& g : s.groups) {
        if (!shown(g))
            continue;
        ++rows;
        const std::string id = "mon:" + u8(g.key);
        const bool open = is_expanded(id);
        const auto* advice = find_advice(job, g.key);
        std::vector<std::pair<std::string, ImVec4>> pills;
        if (g.suspicious)
            pills.push_back({ "Sospetto", color::kDanger });
        if (advice_applies(advice, g.kind))
            pills.push_back({ verdict_label(advice->verdict), verdict_color(advice->verdict) });
        pills.push_back({ kind_label(g.kind), kind_color(g.kind) });
        const std::string disk = g.io_per_second < 1024 ? "-" : u8(fmt::bytes(static_cast<uint64_t>(g.io_per_second))) + "/s";
        std::string detail = u8(g.detail);
        if (g.pids.size() > 1)
            detail += std::format("  ·  {} processi", g.pids.size());
        if (g.has_window)
            detail += "  ·  finestra aperta";
        if (monitor_row(id, u8(g.title), detail, pills, cpu_text(g.cpu), u8(fmt::bytes(g.private_bytes)), disk, open, g.kind == Kind::Essential))
            toggle(id);
        if (open)
            draw_monitor_group(g, advice, id);
    }
    if (rows == 0)
        text_secondary(monitor_filter_ == 0 ? "Niente da fermare adesso: bene così." : "Niente in questo elenco.");
    end_card();
}

void AppShell::draw_monitor_bloat(const MonitorState& s, const ClaudeJob& job)
{
    tab_bar("##monitor_period", { "Da quando è acceso il PC", "Ultime 24 ore", "Ultimi 7 giorni" }, monitor_period_);
    const auto& list = monitor_period_ == 0 ? s.since_start : monitor_period_ == 1 ? s.day : s.week;
    const double hours = monitor_period_ == 1 ? s.day_hours : s.week_hours;

    begin_card("##monitor_bloat");
    card_title("Cosa pesa di più");
    if (monitor_period_ == 0)
        hint("Dai contatori di Windows: la CPU media e il disco da quando ogni programma è partito (di solito dall'accensione), la memoria di "
             "adesso. Conta di più quello che lavora senza finestre aperte. Gli essenziali di Windows non compaiono.");
    else
        hint(std::format("Dallo storico dell'app: nel periodo ha osservato il PC per {} ore. Registra solo mentre MegaDebloater è aperto, ogni "
                         "10 secondi, e i dati restano sul PC (MegaDebloater_data\\monitor). Più a lungo resta aperta, più la classifica è fedele.",
                         u8(fmt::decimal(hours, 1)))
                 .c_str());
    ImGui::Dummy({ 0, px(2) });
    if (list.empty()) {
        text_secondary(monitor_period_ == 0 ? "Niente di rilevante." : "Ancora nessun dato per questo periodo: lascia l'app aperta un po'.");
        end_card();
        return;
    }

    // Totals of what is not essential nor Windows: what the user can act on.
    double cpu = 0, mem_total = 0;
    int counted = 0;
    for (const auto& c : list)
        if ((c.kind == Kind::Bloat || c.kind == Kind::Optional || c.kind == Kind::Unknown) && counted < 10) {
            cpu += c.cpu_avg;
            mem_total += c.mem_avg_mb * c.presence;
            ++counted;
        }
    if (counted)
        text_secondary(std::format("I primi {} tra superflui, facoltativi e da valutare pesano in media {} di CPU e {} di memoria.", counted,
                                   cpu_text(cpu), mb_text(mem_total))
                           .c_str());
    ImGui::Dummy({ 0, px(2) });
    column_header("CPU media", "Memoria", "Disco");

    std::map<std::wstring, const monitor::Group*> now;
    for (const auto& g : s.groups)
        now[g.key] = &g;
    const double top = list.front().score > 0 ? list.front().score : 1;
    int rank = 0;
    for (const auto& c : list) {
        if (++rank > 25)
            break;
        const std::string id = std::format("bl{}:{}", monitor_period_, u8(c.key));
        const bool open = is_expanded(id);
        const auto* advice = find_advice(job, c.key);
        std::vector<std::pair<std::string, ImVec4>> pills;
        if (advice_applies(advice, c.kind))
            pills.push_back({ verdict_label(advice->verdict), verdict_color(advice->verdict) });
        pills.push_back({ kind_label(c.kind), kind_color(c.kind) });
        std::string detail;
        if (c.background >= 0.95)
            detail = "in background";
        else if (c.background <= 0.05)
            detail = "con finestra";
        else
            detail = std::format("in background {}%", static_cast<int>(std::lround(c.background * 100)));
        if (monitor_period_ != 0)
            detail += std::format("  ·  presente {}%", static_cast<int>(std::lround(c.presence * 100)));
        if (!c.running_now)
            detail += "  ·  ora chiuso";
        const std::string mem = mb_text(c.mem_avg_mb);
        const std::string disk = c.io_mb < 1 ? "-" : mb_text(c.io_mb);
        // The weight as a thin bar under the row.
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        if (monitor_row(id, std::format("{}. {}", rank, u8(c.title)), detail, pills, cpu_text(c.cpu_avg), mem, disk, open, false))
            toggle(id);
        const float w = ImGui::GetContentRegionAvail().x * 0.35f * static_cast<float>(std::clamp(c.score / top, 0.0, 1.0));
        ImGui::GetWindowDrawList()->AddRectFilled({ p0.x, p0.y + ImGui::GetFrameHeight() + px(1) }, { p0.x + std::max(w, px(2)), p0.y + ImGui::GetFrameHeight() + px(3) },
                                                  ImGui::GetColorU32(kind_color(c.kind)), px(1));
        ImGui::Dummy({ 0, px(2) });
        if (!open)
            continue;
        if (const auto g = now.find(c.key); g != now.end()) {
            draw_monitor_group(*g->second, advice, id);
        } else {
            // Not running now: what the knowledge base and Claude say.
            monitor::Group ghost;
            ghost.key = c.key;
            ghost.title = c.title;
            ghost.kind = c.kind;
            ghost.known_id = c.known_id;
            begin_details(("##ghost" + id).c_str());
            note(NoteKind::Info, "Ora non è in esecuzione: i passi qui sotto valgono quando riparte; nell'elenco «In tempo reale» vedrai anche cosa "
                                 "lo fa partire.");
            end_details();
            draw_monitor_group(ghost, advice, id);
        }
    }
    end_card();
}

} // namespace md::ui
