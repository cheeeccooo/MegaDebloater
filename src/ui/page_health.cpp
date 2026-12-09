// Salute (plan, 5.5): errors of the last 30 days grouped by cause, disks, security.

#include "core/format.h"
#include "core/log.h"
#include "core/settings_link.h"
#include "platform/system.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "core/claude.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <format>

namespace md::ui {
namespace {

constexpr size_t kMessageMax = 300;

std::string short_message(const std::wstring& message)
{
    std::wstring m;
    for (wchar_t c : message) {
        const wchar_t d = (c == L'\r' || c == L'\n' || c == L'\t') ? L' ' : c;
        if (!(d == L' ' && !m.empty() && m.back() == L' '))
            m += d;
    }
    if (m.size() > kMessageMax)
        m = m.substr(0, kMessageMax) + L"…";
    return u8(m);
}

// Reliability Monitor: read-only Windows tool.
void open_reliability_history()
{
    const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"perfmon.exe", L"/rel", nullptr, SW_SHOWNORMAL));
    if (r <= 32)
        log::warning(std::format(L"Impossibile aprire la cronologia di affidabilità (codice {})", r));
}

// Groups that make "Niente di grave" false when they need attention.
bool is_serious(const HealthGroup& g)
{
    return g.status == Status::Attention &&
           (g.id == L"bugcheck" || g.id == L"whea" || g.id == L"disk" || g.id == L"gpu-driver" || g.id == L"power-loss");
}

} // namespace

void AppShell::draw_check_groups(const std::vector<CheckGroup>& groups, const char* id_prefix, bool fixes)
{
    for (const auto& g : groups) {
        const std::string gid = std::string(id_prefix) + ":" + u8(g.id);
        begin_card(("##card" + gid).c_str());
        card_title(u8(g.title).c_str());
        for (const auto& item : g.items) {
            const std::string id = gid + ":" + u8(item.id);
            std::string value = u8(item.current);
            const bool needs_action = item.status == Status::Attention || item.status == Status::Warning;
            const bool show_expected = needs_action && !item.expected.empty() && item.expected != item.current;
            if (show_expected)
                value += "  →  " + u8(item.expected);
            const bool open = is_expanded(id);
            const auto* fix = fixes ? setup_action_for(item.id) : nullptr;
            if (fix) {
                // Checkbox aligned with the first text line of the row.
                const float y = ImGui::GetCursorPosY();
                ImGui::SetCursorPosY(y + px(8) - ImGui::GetStyle().FramePadding.y);
                bool chosen = setup_chosen_.count(fix->item.id) != 0;
                ImGui::BeginDisabled(tweaks_.busy());
                if (checkbox(("##fix" + id).c_str(), &chosen)) {
                    if (chosen)
                        setup_chosen_.insert(fix->item.id);
                    else
                        setup_chosen_.erase(fix->item.id);
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0, px(8));
                ImGui::SetCursorPosY(y);
            }
            if (expandable_row(("##row" + id).c_str(), status_color(item.status), u8(item.title).c_str(), value.c_str(), open,
                               needs_action ? status_color(item.status) : ImVec4(0, 0, 0, 0)))
                toggle(id);
            if (!open)
                continue;
            ImGui::Indent(px(22));
            begin_details(("##det" + id).c_str());
            // Value now and what it should be; what it means; what to do; the fix; where; source.
            detail_label("Adesso");
            detail_text((u8(item.current.empty() ? L"non letto" : item.current) +
                         (!item.expected.empty() && item.expected != item.current ? "   →   atteso: " + u8(item.expected)
                          : !item.expected.empty()                               ? "  ·  come atteso"
                                                                                 : ""))
                            .c_str());
            if (!item.explanation.empty()) {
                detail_gap();
                detail_label("Cosa significa");
                detail_text(u8(item.explanation).c_str());
            }
            if (!item.action.empty()) {
                detail_gap();
                detail_label("Cosa fare");
                detail_text(u8(item.action).c_str());
            }
            if (fixes)
                draw_check_fix(item);
            if (const std::wstring link = check_settings_link(item.id); !link.empty()) {
                detail_gap();
                if (ghost_button((glyph(icon::kOpenExternal) + "  Apri in Windows##win" + id).c_str()) && !open_windows_setting(link))
                    log::warning(L"Non si apre in Windows: " + link);
            }
            if (!item.source.empty()) {
                detail_gap();
                detail_code(("Fonte: " + u8(item.source)).c_str());
            }
            end_details();
            ImGui::Unindent(px(22));
        }
        end_card();
    }
}

void AppShell::mark_health_resolved(const HealthGroup& g, bool resolved)
{
    if (resolved)
        settings_.health_resolved[g.id] = g.last;
    else
        settings_.health_resolved.erase(g.id);
    std::wstring error;
    if (save_settings(settings_path(), settings_, &error)) {
        settings_load_ = SettingsLoad::Ok;
        log::info(std::wstring(L"Salute: «") + g.title + (resolved ? L"» segnato come risolto" : L"» di nuovo da guardare"));
    } else {
        log::error(L"Salute: impostazioni non salvate: " + error);
    }
    analysis_.reclassify(settings_.health_resolved);
}

void AppShell::draw_health_page()
{
    const auto a = analysis_.result();
    std::string summary;
    int errors_attention = 0, disks_attention = 0, security_attention = 0, warnings = 0;
    bool serious = false;
    if (a) {
        for (const auto& g : a->health) {
            if (g.status == Status::Attention)
                ++errors_attention;
            if (g.status == Status::Warning)
                ++warnings;
            serious = serious || is_serious(g);
        }
        disks_attention = count_checks(a->disk_health).attention;
        security_attention = count_checks(a->security).attention;
        warnings += count_checks(a->disk_health).warning + count_checks(a->security).warning;
        serious = serious || disks_attention > 0;
        const int total = errors_attention + disks_attention + security_attention;
        summary = serious ? "Qualcosa da controllare" : "Niente di grave";
        if (total == 1)
            summary += " · 1 cosa da guardare";
        else if (total > 1)
            summary += std::format(" · {} cose da guardare", total);
        if (warnings == 1)
            summary += " · 1 avviso";
        else if (warnings > 1)
            summary += std::format(" · {} avvisi", warnings);
    }
    if (!draw_analysis_header("Salute", summary, "Analizza di nuovo", prompt_health()))
        return;

    auto tab_label = [](const char* name, int n) { return n ? std::format("{} ({})", name, n) : std::string(name); };
    tab_bar("##health_tabs",
            { tab_label("Errori", errors_attention), tab_label("Dischi", disks_attention),
              tab_label("Sicurezza e aggiornamenti", security_attention) },
            health_tab_);

    if (health_tab_ == 1) {
        draw_check_groups(a->disk_health, "hd");
        return;
    }
    if (health_tab_ == 2) {
        draw_check_groups(a->security, "sec");
        return;
    }

    const SystemSnapshot& s = a->snapshot;
    if (s.events_state != ReadState::Ok) {
        begin_card("##events_state");
        status_dot(color::kInfo);
        ImGui::TextUnformatted(s.events_state == ReadState::NeedsAdmin ? "Registro eventi non letto: serve amministratore"
                                                                       : "Registro eventi non letto");
        end_card();
    }
    if (a->health.empty() && s.events_state == ReadState::Ok) {
        begin_card("##no_errors");
        status_dot(color::kOk);
        ImGui::TextUnformatted("Nessun errore negli ultimi 30 giorni.");
        end_card();
    }

    hint("Errori, avvisi ed eventi critici degli ultimi 30 giorni, raggruppati per causa. Il grafico a destra ha una tacca per giorno: oggi è l'ultima. Clicca un gruppo per sapere cosa significa e cosa fare.");
    ImGui::Dummy({ 0, px(2) });

    for (const auto& g : a->health) {
        const std::string id = "err:" + u8(g.id);
        const bool open = is_expanded(id);
        begin_card(("##card" + id).c_str());

        // Header: dot, title, "N volte · l'ultima ...", timeline, chevron. The whole header toggles.
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float line = ImGui::GetTextLineHeight();
        const float header_h = line * 2 + px(6);
        if (ImGui::InvisibleButton(("##hdr" + id).c_str(), { width, header_h }))
            toggle(id);
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (hovered)
            dl->AddRectFilled({ pos.x - px(8), pos.y - px(4) }, { pos.x + width + px(8), pos.y + header_h + px(4) },
                              ImGui::GetColorU32(color::kNavHover), px(6));
        const float radius = px(4.5f);
        dl->AddCircleFilled({ pos.x + radius, pos.y + line * 0.5f + px(1) }, radius, ImGui::GetColorU32(status_color(g.status)));
        ImGui::PushFont(fonts().semibold, 0.0f);
        dl->AddText({ pos.x + px(22), pos.y }, ImGui::GetColorU32(color::kText), u8(g.title).c_str());
        ImGui::PopFont();
        const std::string sub = std::format("{} · {} {} · l'ultima {}", u8(g.verdict), g.count, g.count == 1 ? "volta" : "volte",
                                            u8(fmt::when_utc_ticks(g.last)));
        dl->AddText({ pos.x + px(22), pos.y + line + px(4) }, ImGui::GetColorU32(color::kTextSecondary), sub.c_str());

        const std::string chevron = glyph(open ? icon::kChevronUp : icon::kChevronDown);
        const float cw = ImGui::CalcTextSize(chevron.c_str()).x;
        dl->AddText({ pos.x + width - cw, pos.y + (header_h - line) * 0.5f }, ImGui::GetColorU32(color::kTextTertiary), chevron.c_str());
        const ImVec2 tl_size = { px(210), px(24) };
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos({ pos.x + width - cw - px(20) - tl_size.x, pos.y + (header_h - tl_size.y) * 0.5f });
        timeline(("##tl" + id).c_str(), g.per_day, status_color(g.status), tl_size);
        ImGui::SetCursorScreenPos(after);
        ImGui::Dummy({ 0, 0 });

        if (open) {
            ImGui::Dummy({ 0, px(8) });
            begin_details(("##det" + id).c_str());
            if (g.resolved == HealthGroup::Resolved::SinceBoot)
                note(NoteKind::Ok, ("Risolto: non è più successo da quando Windows è partito, " + u8(fmt::when_utc_ticks(s.boot_time)) + ".").c_str());
            else if (g.resolved == HealthGroup::Resolved::ByUser)
                note(NoteKind::Ok, "Segnato come risolto da te: se succede di nuovo, torna da guardare.");
            if (g.resolved != HealthGroup::Resolved::No)
                detail_gap();
            detail_label("Cosa significa");
            detail_text(u8(g.meaning).c_str());
            detail_gap();
            detail_label("Cosa fare");
            detail_text(u8(g.action).c_str());
            if (!g.details.empty()) {
                detail_gap();
                detail_label(g.id == L"bugcheck" ? "Codici" : "Dettagli");
                for (const auto& d : g.details)
                    detail_text(("•  " + u8(d)).c_str());
            }
            end_details();
            if (secondary_button((glyph(icon::kOpenExternal) + "  Apri la cronologia di affidabilità##" + id).c_str()))
                open_reliability_history();
            if (g.resolved == HealthGroup::Resolved::ByUser) {
                ImGui::SameLine(0, px(8));
                if (secondary_button(("Non è risolto##" + id).c_str()))
                    mark_health_resolved(g, false);
            } else if (g.resolved == HealthGroup::Resolved::No && (g.status == Status::Attention || g.status == Status::Warning)) {
                ImGui::SameLine(0, px(8));
                if (secondary_button(("Segna come risolto##" + id).c_str()))
                    mark_health_resolved(g, true);
            }
            ImGui::SameLine(0, px(8));
            claude_button(id.c_str(), prompt_health_group(g.title));
            ImGui::Dummy({ 0, px(10) });
            begin_details(("##log" + id).c_str());
            detail_label("Dal registro di Windows");
            for (const auto& e : g.samples) {
                detail_gap();
                const std::string head = std::format("{} · {} {} · {}", u8(fmt::timestamp_utc_ticks(e.time)), u8(e.provider), e.id,
                                                     e.level == 1 ? "critico" : (e.level == 2 ? "errore" : "avviso"));
                detail_code(head.c_str());
                if (!e.message.empty())
                    detail_text(short_message(e.message).c_str());
            }
            if (static_cast<size_t>(g.count) > g.samples.size()) {
                detail_gap();
                detail_code(std::format("Mostrati i {} più recenti su {}.", g.samples.size(), g.count).c_str());
            }
            end_details();
        }
        end_card();
    }
}

} // namespace md::ui
