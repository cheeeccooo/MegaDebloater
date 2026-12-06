// Posta (plan, 5.8): the boxes, the analysis by sender and the actions (unsubscribe, trash, block).
// Every action that changes something has a confirmation listing what will happen; nothing talks to
// Gmail without a click.

#include "core/format.h"
#include "core/log.h"
#include "platform/http.h"
#include "platform/system.h"
#include "ui/app_shell.h"
#include "ui/fonts.h"
#include "ui/mail_runner.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

#include <imgui_internal.h>

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <format>

namespace md::ui {
namespace {

using namespace md::mail;

constexpr int kMonths[] = { 3, 6, 12 };
constexpr size_t kPageRows = 150;

void open_link(const std::wstring& url)
{
    if (!open_https_url(url))
        log::warning(L"Posta: il browser non si è aperto per " + url);
}

// Gmail in the browser, on the right box, searching the sender: from there a filter takes two clicks.
std::wstring gmail_search_url(const std::string& account, const std::string& sender)
{
    return to_wide("https://mail.google.com/mail/u/?authuser=" + url_encode(account) + "#search/" + url_encode("from:" + sender));
}

// Button aligned to the right edge of the current line.
bool right_button(const char* label, bool primary, float right_edge)
{
    const char* visible_end = ImGui::FindRenderedTextEnd(label);
    const float w = ImGui::CalcTextSize(label, visible_end).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right_edge - w));
    return primary ? primary_button(label) : secondary_button(label);
}

std::string method_text(const Unsubscribe& u)
{
    if (u.one_click)
        return "One-click";
    if (!u.https.empty())
        return "Link";
    if (!u.mailto.empty())
        return "Solo email";
    return {};
}

std::string sender_title(const SenderSummary& s)
{
    return s.from.name.empty() ? s.from.email : s.from.name;
}

std::string percent_unread(const SenderSummary& s)
{
    if (s.count == 0)
        return {};
    const int p = static_cast<int>((s.unread * 100 + s.count / 2) / s.count);
    return std::format("{}% mai aperte", p);
}

// Unix ms -> UTC FILETIME ticks.
int64_t ticks_of_ms(int64_t ms)
{
    return ms * 10'000 + 116444736000000000LL;
}

bool is_blocked(const Settings& settings, const std::string& account, const std::string& email)
{
    return std::find(settings.blocked_senders.begin(), settings.blocked_senders.end(), BlockedSender{ account, email }) !=
           settings.blocked_senders.end();
}

// One sender: checkbox, name, address, badges, count on the right. Returns true when the row
// (not the checkbox) is clicked.
bool sender_row(const SenderSummary& s, const SenderStatus* status, bool blocked, bool show_account, bool& checked, bool expanded,
                bool enabled)
{
    const std::string id = s.account + "|" + s.from.email;
    ImGui::BeginDisabled(!enabled);
    ImGui::Checkbox(("##chk" + id).c_str(), &checked);
    ImGui::EndDisabled();
    ImGui::SameLine(0, px(10));

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float line = ImGui::GetTextLineHeight();
    const float height = line * 2 + px(6);
    const bool pressed = ImGui::InvisibleButton(("##row" + id).c_str(), { width, height });
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered())
        dl->AddRectFilled({ pos.x - px(6), pos.y - px(2) }, { pos.x + width + px(8), pos.y + height + px(2) }, ImGui::GetColorU32(color::kNavHover),
                          px(6));

    // Right block: count and unread share.
    const std::string chevron = glyph(expanded ? icon::kChevronUp : icon::kChevronDown);
    const float cw = ImGui::CalcTextSize(chevron.c_str()).x;
    dl->AddText({ pos.x + width - cw, pos.y + px(2) }, ImGui::GetColorU32(color::kTextTertiary), chevron.c_str());
    const std::string count = s.count == 1 ? "1 mail" : u8(fmt::number(s.count)) + " mail";
    ImGui::PushFont(fonts().semibold, 0.0f);
    const float count_w = ImGui::CalcTextSize(count.c_str()).x;
    const float right = pos.x + width - cw - px(18);
    dl->AddText({ right - count_w, pos.y + px(1) }, ImGui::GetColorU32(color::kText), count.c_str());
    ImGui::PopFont();
    const std::string unread = percent_unread(s);
    ImGui::PushFont(nullptr, font_size::kSmall);
    const float unread_w = ImGui::CalcTextSize(unread.c_str()).x;
    const bool mostly_unread = s.count && s.unread * 10 >= s.count * 8;
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), { right - unread_w, pos.y + line + px(5) },
                ImGui::GetColorU32(mostly_unread ? color::kAttention : color::kTextTertiary), unread.c_str());
    ImGui::PopFont();

    // Left: name, then address (and box) with the badges.
    const float text_right = right - std::max(count_w, unread_w) - px(16);
    const std::string title = sender_title(s);
    dl->PushClipRect({ pos.x, pos.y }, { text_right, pos.y + height }, true);
    dl->AddText({ pos.x, pos.y + px(1) }, ImGui::GetColorU32(color::kText), title.c_str());
    ImGui::PushFont(nullptr, font_size::kSmall);
    std::string sub = s.from.name.empty() ? std::string() : s.from.email;
    if (show_account)
        sub += (sub.empty() ? "" : "  ·  ") + std::string("in ") + s.account;
    float x = pos.x;
    const float y2 = pos.y + line + px(5);
    if (!sub.empty()) {
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), { x, y2 }, ImGui::GetColorU32(color::kTextTertiary), sub.c_str());
        x += ImGui::CalcTextSize(sub.c_str()).x + px(10);
    }
    ImGui::PopFont();
    const float by = y2 - px(2);
    const std::string method = method_text(s.unsubscribe);
    if (!method.empty())
        x += draw_badge({ x, by }, method.c_str(), s.unsubscribe.one_click ? color::kAccentText : color::kTextSecondary) + px(6);
    if (s.tab != Tab::Primary)
        x += draw_badge({ x, by }, u8(tab_name(s.tab)).c_str(), color::kInfo) + px(6);
    if (blocked)
        x += draw_badge({ x, by }, "Bloccato", color::kAttention) + px(6);
    if (status) {
        if (status->unsubscribed)
            x += draw_badge({ x, by }, "Disiscritto", color::kOk) + px(6);
        if (status->trashed)
            x += draw_badge({ x, by }, "Nel cestino", color::kOk) + px(6);
    }
    dl->PopClipRect();
    return pressed;
}

// Numbered circle for a step.
void step_marker(int number)
{
    const float d = ImGui::GetTextLineHeight() + px(4);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 c = { pos.x + d * 0.5f, pos.y + d * 0.5f };
    dl->AddCircle(c, d * 0.5f - px(1), ImGui::GetColorU32(color::kAccentText), 0, px(1.5f));
    const std::string n = std::to_string(number);
    const ImVec2 ts = ImGui::CalcTextSize(n.c_str());
    dl->AddText({ c.x - ts.x * 0.5f, c.y - ts.y * 0.5f }, ImGui::GetColorU32(color::kAccentText), n.c_str());
    ImGui::Dummy({ d, d });
}

} // namespace

void AppShell::poll_mail()
{
    if (mail_history_seen_ != mail_.history_changes()) {
        mail_history_seen_ = mail_.history_changes();
        reload_history();
    }
    if (mail_connections_seen_ != mail_.connections()) {
        mail_connections_seen_ = mail_.connections();
        mail_adding_ = false;
        mail_email_[0] = '\0';
    }
}

bool AppShell::save_mail_settings(const std::wstring& what)
{
    if (settings_load_ == SettingsLoad::Invalid) {
        mail_message_ = L"Le impostazioni non si leggono: " + settings_error_ + L" Finché il file non si sistema, l'elenco dei bloccati non cambia.";
        return false;
    }
    std::wstring error;
    if (!save_settings(settings_path(), settings_, &error)) {
        mail_message_ = L"Non riesco a salvare le impostazioni: " + error;
        log::error(L"Posta: " + mail_message_);
        return false;
    }
    settings_load_ = SettingsLoad::Ok;
    log::info(L"Posta: " + what);
    return true;
}

void AppShell::draw_mail_connect_card(const MailState& s)
{
    const bool connecting = mail_.connecting();
    begin_card("##mail_connect");
    card_title(s.accounts.empty() ? "Collega la tua casella Gmail" : "Aggiungi o ricollega una casella");
    if (!mail_guide_) {
        status_dot(color::kAttention);
        ImGui::TextWrapped("I testi della guida non si caricano: è un errore dell'app.");
    } else {
        if (!mail_guide_note_.empty()) {
            status_dot(color::kWarning);
            ImGui::TextWrapped("%s", u8(mail_guide_note_).c_str());
        }
        text_secondary(u8(mail_guide_->intro).c_str());
        ImGui::Dummy({ 0, px(4) });
        for (size_t i = 0; i < mail_guide_->steps.size(); ++i) {
            const GuideStep& step = mail_guide_->steps[i];
            ImGui::PushID(static_cast<int>(i));
            step_marker(static_cast<int>(i) + 1);
            ImGui::SameLine(0, px(12));
            ImGui::PushFont(fonts().semibold, 0.0f);
            ImGui::TextUnformatted(u8(step.title).c_str());
            ImGui::PopFont();
            ImGui::Indent(px(38));
            for (const auto& line : step.text)
                text_secondary(u8(line).c_str());
            for (size_t l = 0; l < step.links.size(); ++l) {
                if (l)
                    ImGui::SameLine();
                if (secondary_button((glyph(icon::kOpenExternal) + "  " + u8(step.links[l].label) + "##link" + std::to_string(l)).c_str()))
                    open_link(step.links[l].url);
            }
            if (step.kind == GuideStepKind::Connect) {
                ImGui::BeginDisabled(connecting || mail_.busy());
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted("Indirizzo");
                ImGui::SameLine(px(130) + ImGui::GetStyle().IndentSpacing);
                ImGui::SetNextItemWidth(px(320));
                ImGui::InputTextWithHint("##email", "nome@gmail.com", mail_email_, sizeof(mail_email_));
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted("Codice");
                ImGui::SameLine(px(130) + ImGui::GetStyle().IndentSpacing);
                ImGui::SetNextItemWidth(px(320));
                ImGui::InputTextWithHint("##password", "16 lettere", mail_password_, sizeof(mail_password_), ImGuiInputTextFlags_Password);
                std::string email = mail_email_;
                email.erase(std::remove_if(email.begin(), email.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)); }),
                            email.end());
                const std::string code = normalize_app_password(mail_password_);
                const bool valid = email.find('@') != std::string::npos && email.find('.') != std::string::npos && code.size() >= 16;
                ImGui::BeginDisabled(!valid);
                if (primary_button((glyph(icon::kMail) + "  Collega").c_str())) {
                    for (auto& c : email)
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    mail_.clear_result();
                    mail_.start_connect(email, code);
                    SecureZeroMemory(mail_password_, sizeof(mail_password_));
                }
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                if (!s.accounts.empty() && !connecting) {
                    ImGui::SameLine();
                    if (secondary_button("Annulla##add")) {
                        mail_adding_ = false;
                        SecureZeroMemory(mail_password_, sizeof(mail_password_));
                    }
                }
                if (connecting)
                    icon_text(icon::kRefresh, color::kAccentText, u8(mail_.progress()).c_str());
            }
            ImGui::Unindent(px(38));
            ImGui::Dummy({ 0, px(6) });
            ImGui::PopID();
        }
    }
    end_card();
}

void AppShell::draw_mail_page()
{
    const auto state = mail_.state();
    const MailState& s = *state;
    const bool busy = mail_.busy();
    const bool show_connect = s.accounts.empty() || mail_adding_ || mail_.connecting();

    // Header.
    const float right_edge = ImGui::GetCursorPosX() + ImGui::CalcItemWidth();
    ImGui::PushFont(fonts().semibold, font_size::kTitle);
    ImGui::TextUnformatted("Posta");
    ImGui::PopFont();
    std::string status;
    if (busy && !mail_.connecting())
        status = u8(mail_.progress());
    else if (s.accounts.empty())
        status = "Fai ordine nelle tue caselle Gmail: iscrizioni e mittenti che non leggi mai.";
    else
        status = s.accounts.size() == 1 ? "1 casella collegata" : std::format("{} caselle collegate", s.accounts.size());
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(status.c_str());
    ImGui::PopStyleColor();
    if (!s.accounts.empty() && !show_connect) {
        ImGui::BeginDisabled(busy);
        if (right_button("+  Aggiungi casella", false, right_edge))
            mail_adding_ = true;
        ImGui::EndDisabled();
    }
    ImGui::Dummy({ 0, px(10) });

    // Result of the last operation.
    if (!s.result_title.empty() && !mail_.connecting()) {
        begin_card("##mail_result");
        status_dot(s.result_ok ? color::kOk : color::kAttention);
        ImGui::PushFont(fonts().semibold, 0.0f);
        ImGui::TextWrapped("%s", u8(s.result_title).c_str());
        ImGui::PopFont();
        const size_t shown = std::min<size_t>(s.result_lines.size(), 12);
        for (size_t i = 0; i < shown; ++i) {
            status_dot(s.result_lines[i].ok ? color::kOk : color::kAttention);
            ImGui::TextWrapped("%s", u8(s.result_lines[i].text).c_str());
        }
        if (s.result_lines.size() > shown)
            text_tertiary(std::format("…e altre {}: le trovi tutte in Cronologia.", s.result_lines.size() - shown).c_str());
        if (secondary_button("Chiudi##mail_result"))
            mail_.clear_result();
        end_card();
    }
    if (!mail_message_.empty()) {
        begin_card("##mail_message");
        status_dot(color::kAttention);
        ImGui::TextWrapped("%s", u8(mail_message_).c_str());
        if (secondary_button("Chiudi##mail_message"))
            mail_message_.clear();
        end_card();
    }

    // Boxes whose password Google refused: a new code from the same page.
    for (const auto& a : s.accounts) {
        if (!a.needs_reconnect)
            continue;
        begin_card(("##expired" + a.email).c_str(), color::rgb(60, 44, 24));
        status_dot(color::kAttention);
        ImGui::TextWrapped("Google non accetta più il codice di %s", a.email.c_str());
        text_secondary("Succede se la password per le app è stata revocata o se hai cambiato la password dell'account. Crea un nuovo "
                       "codice e inseriscilo: la casella si ricollega.");
        ImGui::BeginDisabled(busy);
        if (secondary_button(("Inserisci un nuovo codice##" + a.email).c_str())) {
            mail_adding_ = true;
            std::snprintf(mail_email_, sizeof(mail_email_), "%s", a.email.c_str());
        }
        ImGui::EndDisabled();
        end_card();
    }
    for (const auto& e : s.account_errors) {
        begin_card(("##accerr" + u8(e)).c_str());
        status_dot(color::kWarning);
        ImGui::TextWrapped("%s", u8(e).c_str());
        end_card();
    }

    if (show_connect)
        draw_mail_connect_card(s);
    if (s.accounts.empty())
        return;

    // Toolbar: box, period, analyse.
    begin_card("##mail_toolbar");
    {
        if (!mail_account_.empty() && !s.account(mail_account_))
            mail_account_.clear();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Casella");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(280));
        if (ImGui::BeginCombo("##account", mail_account_.empty() ? "Tutte le caselle" : mail_account_.c_str())) {
            if (ImGui::Selectable("Tutte le caselle", mail_account_.empty()))
                mail_account_.clear();
            for (const auto& a : s.accounts)
                if (ImGui::Selectable(a.email.c_str(), a.email == mail_account_))
                    mail_account_ = a.email;
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, px(18));
        ImGui::TextUnformatted("Periodo");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(130));
        const std::string period = std::format("{} mesi", kMonths[mail_months_index_]);
        if (ImGui::BeginCombo("##months", period.c_str())) {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(std::format("{} mesi", kMonths[i]).c_str(), i == mail_months_index_))
                    mail_months_index_ = i;
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, px(18));
        std::vector<std::string> targets;
        for (const auto& a : s.accounts)
            if (!a.needs_reconnect && (mail_account_.empty() || a.email == mail_account_))
                targets.push_back(a.email);
        ImGui::BeginDisabled(busy || targets.empty());
        if (primary_button((glyph(icon::kRefresh) + "  Analizza").c_str())) {
            mail_.clear_result();
            mail_selected_.clear();
            mail_rows_shown_ = kPageRows;
            mail_.start_analyze(targets, kMonths[mail_months_index_]);
        }
        ImGui::EndDisabled();
        text_tertiary(std::format("Fino a {} mail per casella. L'app legge solo mittente, oggetto, data, dimensione e stato letto, mai il "
                                  "testo, e non le segna come lette. Il risultato resta in memoria e non viene salvato.",
                                  u8(fmt::number(kMaxMessagesPerBox)))
                          .c_str());
    }
    end_card();

    if (busy && !mail_.connecting()) {
        begin_card("##mail_progress");
        icon_text(icon::kRefresh, color::kAccentText, u8(mail_.progress()).c_str());
        if (mail_.cancel_requested())
            text_tertiary("Mi fermo appena finisce la richiesta in corso…");
        else if (secondary_button("Interrompi##mail"))
            mail_.cancel();
        end_card();
    }

    draw_mail_results(s);
}

void AppShell::draw_mail_results(const MailState& s)
{
    const bool busy = mail_.busy();
    // Senders of the chosen box (or of all), with the filters.
    std::vector<const SenderSummary*> all;
    std::vector<const AccountAnalysis*> analyses;
    for (const auto& [email, a] : s.analyses)
        if (mail_account_.empty() || email == mail_account_) {
            analyses.push_back(a.get());
            for (const auto& sender : a->senders)
                all.push_back(&sender);
        }
    if (analyses.empty()) {
        if (!busy) {
            begin_card("##mail_empty");
            icon_text(icon::kInfo, color::kTextSecondary, "Nessuna analisi ancora");
            text_secondary("Premi «Analizza»: per un anno di posta serve circa un minuto per casella.");
            end_card();
        }
        return;
    }

    const std::string filter = [&] {
        std::string f = mail_filter_;
        for (auto& c : f)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return f;
    }();
    std::vector<const SenderSummary*> visible;
    for (const SenderSummary* x : all) {
        if (mail_only_subscriptions_ && !x->unsubscribe.any())
            continue;
        if (!filter.empty()) {
            std::string name = x->from.name;
            for (auto& c : name)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (x->from.email.find(filter) == std::string::npos && name.find(filter) == std::string::npos)
                continue;
        }
        visible.push_back(x);
    }
    std::stable_sort(visible.begin(), visible.end(), [&](const SenderSummary* a, const SenderSummary* b) {
        switch (mail_sort_) {
        case 1:
            return a->unread != b->unread ? a->unread > b->unread : a->count > b->count;
        case 2:
            return a->bytes > b->bytes;
        case 3:
            return a->last_ms > b->last_ms;
        default:
            return a->count != b->count ? a->count > b->count : a->last_ms > b->last_ms;
        }
    });

    // Summary.
    begin_card("##mail_summary");
    {
        const Totals t = totals_of(all);
        ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
        ImGui::TextWrapped("%s", u8(totals_text(t)).c_str());
        ImGui::PopFont();
        std::string when;
        for (const AccountAnalysis* a : analyses) {
            when += std::format("{}{}: ultimi {} mesi, analizzata {}{}", when.empty() ? "" : " · ", a->account, a->months,
                                u8(fmt::when_utc_ticks(a->analyzed_at)), a->truncated ? " (solo le 5.000 più recenti)" : "");
        }
        text_tertiary(std::format("{} · in tutto {}", when, u8(fmt::bytes(t.bytes))).c_str());
    }
    end_card();

    // Blocked senders with mails in the period: offered for the trash, never moved by themselves.
    {
        std::vector<const SenderSummary*> blocked;
        size_t mails = 0;
        for (const SenderSummary* x : all) {
            const auto st = s.done.find({ x->account, x->from.email });
            if (is_blocked(settings_, x->account, x->from.email) && (st == s.done.end() || st->second.trashed == 0)) {
                blocked.push_back(x);
                mails += x->ids.size();
            }
        }
        if (!blocked.empty()) {
            begin_card("##mail_blocked", color::rgb(60, 44, 24));
            const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            status_dot(color::kAttention);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(std::format("Mittenti bloccati: {} con {} mail", blocked.size(), u8(fmt::number(mails))).c_str());
            ImGui::BeginDisabled(busy);
            if (right_button("Scegli e sposta nel cestino…", true, right)) {
                mail_selected_.clear();
                for (const SenderSummary* x : blocked)
                    mail_selected_.insert({ x->account, x->from.email });
                mail_confirm_ = MailConfirm::Trash;
            }
            ImGui::EndDisabled();
            end_card();
        }
    }

    // Selection and actions.
    for (auto it = mail_selected_.begin(); it != mail_selected_.end();) {
        const bool present = std::any_of(all.begin(), all.end(), [&](const SenderSummary* x) { return x->account == it->account && x->from.email == it->email; });
        it = present ? std::next(it) : mail_selected_.erase(it);
    }
    std::vector<const SenderSummary*> chosen;
    for (const SenderSummary* x : all)
        if (mail_selected_.count({ x->account, x->from.email }))
            chosen.push_back(x);

    begin_card("##mail_actions");
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(chosen.empty() ? "Scegli i mittenti con la casella a sinistra"
                               : chosen.size() == 1 ? "1 mittente scelto"
                                                    : std::format("{} mittenti scelti", chosen.size()).c_str());
        ImGui::SameLine(0, px(16));
        ImGui::BeginDisabled(busy || chosen.empty());
        if (secondary_button("Disiscrivi"))
            mail_confirm_ = MailConfirm::Unsubscribe;
        ImGui::SameLine();
        if (secondary_button("Nel cestino"))
            mail_confirm_ = MailConfirm::Trash;
        ImGui::SameLine();
        if (secondary_button("Blocca"))
            mail_confirm_ = MailConfirm::Block;
        ImGui::EndDisabled();
        ImGui::BeginDisabled(chosen.empty());
        if (right_button("Deseleziona", false, right))
            mail_selected_.clear();
        ImGui::EndDisabled();

        // Filters and order.
        ImGui::Checkbox("Solo iscrizioni", &mail_only_subscriptions_);
        ImGui::SameLine(0, px(18));
        ImGui::SetNextItemWidth(px(240));
        ImGui::InputTextWithHint("##filter", "Cerca mittente…", mail_filter_, sizeof(mail_filter_));
        ImGui::SameLine(0, px(18));
        ImGui::AlignTextToFramePadding();
        text_tertiary("Ordina per");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(170));
        const char* sorts[] = { "Più mail", "Più mai aperte", "Più spazio", "Più recenti" };
        if (ImGui::BeginCombo("##sort", sorts[mail_sort_])) {
            for (int i = 0; i < 4; ++i)
                if (ImGui::Selectable(sorts[i], i == mail_sort_))
                    mail_sort_ = i;
            ImGui::EndCombo();
        }
    }
    end_card();

    // The senders.
    begin_card("##mail_list");
    {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
        ImGui::TextUnformatted(visible.size() == 1 ? "1 mittente" : std::format("{} mittenti", u8(fmt::number(visible.size()))).c_str());
        ImGui::PopFont();
        const size_t limit = std::min(visible.size(), mail_rows_shown_);
        const bool all_visible_chosen = limit > 0 && std::all_of(visible.begin(), visible.begin() + static_cast<std::ptrdiff_t>(limit),
                                                                 [&](const SenderSummary* x) {
                                                                     return mail_selected_.count({ x->account, x->from.email }) != 0;
                                                                 });
        ImGui::BeginDisabled(busy || visible.empty());
        if (right_button(all_visible_chosen ? "Deseleziona quelli mostrati" : "Scegli quelli mostrati", false, right)) {
            for (size_t i = 0; i < limit; ++i) {
                const SenderKey k{ visible[i]->account, visible[i]->from.email };
                if (all_visible_chosen)
                    mail_selected_.erase(k);
                else
                    mail_selected_.insert(k);
            }
        }
        ImGui::EndDisabled();
        if (visible.empty())
            text_tertiary("Nessun mittente con questi filtri.");
        const bool show_account = mail_account_.empty() && analyses.size() > 1;
        const float indent = ImGui::GetFrameHeight() + px(10);
        for (size_t i = 0; i < limit; ++i) {
            const SenderSummary& x = *visible[i];
            const SenderKey key{ x.account, x.from.email };
            const auto st = s.done.find(key);
            bool checked = mail_selected_.count(key) != 0;
            const std::string id = "mail:" + x.account + "|" + x.from.email;
            const bool open = is_expanded(id);
            if (sender_row(x, st == s.done.end() ? nullptr : &st->second, is_blocked(settings_, x.account, x.from.email), show_account, checked,
                           open, !busy))
                toggle(id);
            if (checked)
                mail_selected_.insert(key);
            else
                mail_selected_.erase(key);
            if (!open)
                continue;
            ImGui::Indent(indent);
            ImGui::PushID(id.c_str());
            if (begin_info_table("##sender", 150.0f)) {
                info_row("Ultima mail", u8(fmt::when_utc_ticks(ticks_of_ms(x.last_ms))) + (x.last_subject.empty() ? "" : " · «" + x.last_subject + "»"));
                info_row("Mai aperte", std::format("{} su {}", u8(fmt::number(x.unread)), u8(fmt::number(x.count))));
                info_row("Spazio", u8(fmt::bytes(x.bytes)));
                info_row("Scheda", u8(tab_name(x.tab)));
                info_row("Casella", x.account);
                if (!x.unsubscribe.https.empty())
                    info_row("Disiscrizione", x.unsubscribe.one_click ? "one-click: l'app la invia per te" : "con un link da aprire nel browser");
                else if (!x.unsubscribe.mailto.empty())
                    info_row("Disiscrizione", "solo scrivendo una email a " +
                                                  x.unsubscribe.mailto.substr(7, x.unsubscribe.mailto.find('?') - 7) + ": l'app non invia email");
                else
                    info_row("Disiscrizione", "il mittente non la offre: usa «Blocca»");
                ImGui::EndTable();
            }
            if (!x.unsubscribe.https.empty()) {
                const std::wstring url = to_wide(x.unsubscribe.https);
                const bool safe = is_public_https_url(url);
                const std::wstring host = parse_url(url).value_or(UrlParts{}).host;
                ImGui::BeginDisabled(!safe);
                if (secondary_button((glyph(icon::kOpenExternal) + "  Apri il link di disiscrizione (" + u8(host) + ")").c_str())) {
                    log::info(L"Posta: aperto nel browser il link di disiscrizione di " + to_wide(x.from.email) + L" (" + host + L")");
                    open_link(url);
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
            }
            if (secondary_button((glyph(icon::kOpenExternal) + "  Apri in Gmail").c_str()))
                open_link(gmail_search_url(x.account, x.from.email));
            if (!x.unsubscribe.https.empty() && !is_public_https_url(to_wide(x.unsubscribe.https)))
                text_tertiary("Il link di disiscrizione punta a un indirizzo locale o privato: non si apre.");
            ImGui::PopID();
            ImGui::Unindent(indent);
            ImGui::Dummy({ 0, px(4) });
        }
        if (visible.size() > limit) {
            ImGui::Dummy({ 0, px(2) });
            if (secondary_button(std::format("Mostra altri {} (ne restano {})", std::min(kPageRows, visible.size() - limit),
                                             u8(fmt::number(visible.size() - limit)))
                                     .c_str()))
                mail_rows_shown_ += kPageRows;
        }
    }
    end_card();

    ImGui::Dummy({ 0, px(4) });
    icon_text(icon::kShield, color::kOk, "Niente viene cambiato nella tua posta senza la tua conferma.");

    draw_mail_confirmations(s, chosen);
}

void AppShell::draw_mail_confirmations(const MailState& s, const std::vector<const SenderSummary*>& chosen)
{
    const char* titles[] = { "", "Disiscriverti da questi mittenti?", "Spostare queste mail nel cestino?", "Bloccare questi mittenti?" };
    if (mail_confirm_ != MailConfirm::None) {
        ImGui::OpenPopup(titles[static_cast<int>(mail_confirm_)]);
        mail_block_trash_too_ = true;
        mail_confirm_ = MailConfirm::None;
    }
    std::vector<SenderKey> keys;
    for (const SenderSummary* x : chosen)
        keys.push_back({ x->account, x->from.email });
    const bool many_boxes = mail_account_.empty() && s.accounts.size() > 1;
    auto list_child = [&](auto&& row) {
        const float h = std::min(px(300), ImGui::GetTextLineHeightWithSpacing() * 2.3f * static_cast<float>(chosen.size()));
        ImGui::BeginChild("##confirm_list", { 0, h }, ImGuiChildFlags_None);
        for (const SenderSummary* x : chosen)
            row(*x);
        ImGui::EndChild();
    };
    size_t mails = 0;
    for (const SenderSummary* x : chosen)
        mails += x->ids.size();
    const std::string mails_text = mails == 1 ? "1 mail" : u8(fmt::number(mails)) + " mail";

    ImGui::SetNextWindowSize({ px(620), 0 });
    if (ImGui::BeginPopupModal(titles[1], nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        size_t automatic = 0;
        for (const SenderSummary* x : chosen)
            automatic += x->unsubscribe.one_click ? 1 : 0;
        ImGui::TextWrapped("Per ogni mittente, il metodo che offre:");
        list_child([](const SenderSummary& x) {
            ImGui::Bullet();
            ImGui::TextUnformatted(sender_title(x).c_str());
            ImGui::Indent(px(22));
            if (x.unsubscribe.one_click)
                text_tertiary(("Automatica (one-click): l'app invia la richiesta a " +
                               u8(parse_url(to_wide(x.unsubscribe.https)).value_or(UrlParts{}).host))
                                  .c_str());
            else if (!x.unsubscribe.https.empty())
                text_tertiary("Con un link: aprilo dalla riga del mittente e conferma sul sito.");
            else if (!x.unsubscribe.mailto.empty())
                text_tertiary("Solo via email: l'app non invia email. Puoi usare «Blocca».");
            else
                text_tertiary("Nessun metodo: puoi usare «Blocca».");
            ImGui::Unindent(px(22));
        });
        text_secondary(automatic == 0 ? "Nessuno di questi mittenti offre la disiscrizione automatica."
                                      : std::format("L'app invierà {} disiscrizioni automatiche. Le altre si fanno dal link o con «Blocca».",
                                                    automatic)
                                            .c_str());
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##u"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        ImGui::BeginDisabled(automatic == 0);
        if (primary_button(automatic == 1 ? "Invia 1 disiscrizione" : std::format("Invia {} disiscrizioni", automatic).c_str())) {
            log::info(std::format(L"Posta: disiscrizione confermata per {} mittenti", automatic));
            mail_.clear_result();
            mail_.start_unsubscribe(keys, history_path());
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize({ px(580), 0 });
    if (ImGui::BeginPopupModal(titles[2], nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::TextWrapped("%s di %s, trovate nel periodo analizzato:", mails_text.c_str(),
                           chosen.size() == 1 ? "1 mittente" : std::format("{} mittenti", chosen.size()).c_str());
        list_child([&](const SenderSummary& x) {
            ImGui::Bullet();
            ImGui::TextUnformatted(
                std::format("{} · {} mail{}", sender_title(x), u8(fmt::number(x.ids.size())), many_boxes ? " · " + x.account : std::string()).c_str());
        });
        text_secondary("Vanno nel Cestino di Gmail: si recuperano da lì per 30 giorni, poi Gmail le cancella.");
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##t"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button(("Sposta " + mails_text + " nel cestino").c_str())) {
            log::info(std::format(L"Posta: cestino confermato, {} mail di {} mittenti", mails, chosen.size()));
            mail_.clear_result();
            mail_.start_trash(keys, history_path());
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize({ px(600), 0 });
    if (ImGui::BeginPopupModal(titles[3], nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::TextWrapped("L'app ricorda questi mittenti: dopo ogni analisi, se hanno mandato altre mail, te le propone per il cestino.");
        list_child([&](const SenderSummary& x) {
            ImGui::Bullet();
            ImGui::TextUnformatted((x.from.email + (many_boxes ? " · in " + x.account : std::string())).c_str());
        });
        ImGui::Checkbox(("Sposta subito nel cestino anche le " + mails_text + " già arrivate").c_str(), &mail_block_trash_too_);
        text_tertiary("Per un blocco che vale anche ad app chiusa, crea un filtro in Gmail: «Apri in Gmail» dalla riga del mittente, poi "
                      "nella barra di ricerca «Mostra opzioni di ricerca» → «Crea filtro» → «Eliminalo».");
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##b"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (primary_button(chosen.size() == 1 ? "Blocca 1 mittente" : std::format("Blocca {} mittenti", chosen.size()).c_str())) {
            for (const SenderSummary* x : chosen)
                if (!is_blocked(settings_, x->account, x->from.email))
                    settings_.blocked_senders.push_back({ x->account, x->from.email });
            if (save_mail_settings(std::format(L"{} mittenti bloccati", chosen.size()))) {
                HistoryEntry e;
                e.time = fmt::now_utc_ticks();
                e.section = L"posta";
                e.title = L"Posta: blocco";
                e.summary = std::format(L"{} mittenti bloccati (si tolgono da Impostazioni)", chosen.size());
                for (const SenderSummary* x : chosen)
                    e.items.push_back({ to_wide(x->from.email), to_wide("in " + x->account), 0, true });
                std::wstring error;
                if (!append_history(history_path(), e, &error))
                    log::error(L"Non riesco a scrivere la cronologia: " + error);
                reload_history();
                if (mail_block_trash_too_ && mails > 0) {
                    mail_.clear_result();
                    mail_.start_trash(keys, history_path());
                }
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AppShell::draw_mail_settings_card()
{
    const auto state = mail_.state();
    const MailState& s = *state;
    begin_card("##mail_settings");
    card_title("Posta");
    if (s.accounts.empty())
        text_tertiary("Nessuna casella collegata.");
    std::optional<std::string> disconnect;
    for (const auto& a : s.accounts) {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        status_dot(a.needs_reconnect ? color::kAttention : color::kOk);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(
            std::format("{}{}", a.email, a.needs_reconnect ? " · codice non più valido" : " · collegata " + u8(fmt::when_utc_ticks(a.connected_at)))
                .c_str());
        ImGui::BeginDisabled(mail_.busy());
        if (right_button(("Scollega##" + a.email).c_str(), false, right))
            disconnect = a.email;
        ImGui::EndDisabled();
    }
    ImGui::Dummy({ 0, px(2) });
    ImGui::BeginDisabled(mail_.busy());
    if (secondary_button("+  Aggiungi o ricollega una casella")) {
        mail_adding_ = true;
        select(Section::Mail);
    }
    ImGui::EndDisabled();
    text_tertiary("Le password per le app stanno in MegaDebloater_data\\mail, cifrate: solo il tuo account Windows su questo PC le può "
                  "leggere. Le analisi non vengono salvate.");

    ImGui::Dummy({ 0, px(4) });
    small_heading("Mittenti bloccati");
    if (settings_.blocked_senders.empty())
        text_tertiary("Nessuno. Si bloccano dalla pagina Posta, dopo un'analisi.");
    std::optional<size_t> unblock;
    for (size_t i = 0; i < settings_.blocked_senders.size(); ++i) {
        const BlockedSender& b = settings_.blocked_senders[i];
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(std::format("{}  ·  in {}", b.email, b.account).c_str());
        if (right_button(("Togli##blk" + std::to_string(i)).c_str(), false, right))
            unblock = i;
    }
    if (unblock) {
        const BlockedSender b = settings_.blocked_senders[*unblock];
        settings_.blocked_senders.erase(settings_.blocked_senders.begin() + static_cast<std::ptrdiff_t>(*unblock));
        save_mail_settings(L"sbloccato " + to_wide(b.email) + L" in " + to_wide(b.account));
    }

    if (disconnect) {
        mail_disconnect_ = *disconnect;
        ImGui::OpenPopup("Scollegare la casella?");
    }
    ImGui::SetNextWindowSize({ px(520), 0 });
    if (ImGui::BeginPopupModal("Scollegare la casella?", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::TextWrapped("%s", mail_disconnect_.c_str());
        text_secondary("L'app cancella dal PC la password per le app. La posta non cambia. Per togliere ogni accesso, revoca il codice anche "
                       "nella pagina di Google.");
        ImGui::Dummy({ 0, px(4) });
        if (secondary_button("Annulla##d"))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (secondary_button((glyph(icon::kOpenExternal) + "  Pagina di Google").c_str()))
            open_link(L"https://myaccount.google.com/apppasswords");
        ImGui::SameLine();
        if (primary_button("Scollega")) {
            mail_.clear_result();
            mail_.disconnect(mail_disconnect_, history_path());
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    end_card();
}

} // namespace md::ui
