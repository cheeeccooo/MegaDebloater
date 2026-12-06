#include "ui/mail_runner.h"

#include "core/format.h"
#include "core/history.h"
#include "core/log.h"
#include "core/mail/imap.h"
#include "platform/http.h"
#include "platform/strings.h"
#include "ui/main_window.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <optional>
#include <set>

namespace md::ui {
namespace {

using namespace md::mail;

std::wstring w(const std::string& s)
{
    return to_wide(s);
}

std::wstring sender_label(const SenderSummary& s)
{
    return s.from.name.empty() ? w(s.from.email) : w(s.from.name) + L" <" + w(s.from.email) + L">";
}

void wipe(std::string& secret)
{
    if (!secret.empty())
        SecureZeroMemory(secret.data(), secret.size());
    secret.clear();
}

struct Session {
    std::unique_ptr<GmailImap> imap;
    ImapFolders folders;
};

std::optional<Session> open_session(const std::string& email, const std::string& password, const std::atomic<bool>* cancel,
                                    LoginError& kind, std::wstring& error)
{
    auto transport = connect_gmail_imap(cancel, &error);
    if (!transport) {
        kind = LoginError::Network;
        error = L"Non riesco a raggiungere Gmail: " + error;
        return std::nullopt;
    }
    Session s;
    s.imap = std::make_unique<GmailImap>(std::move(transport));
    if (!s.imap->login(email, password, kind, &error))
        return std::nullopt;
    if (!s.imap->folders(s.folders, &error)) {
        kind = LoginError::Other;
        return std::nullopt;
    }
    return s;
}

std::vector<uint32_t> uids_of(const std::vector<std::string>& ids)
{
    std::vector<uint32_t> out;
    for (const auto& id : ids) {
        uint32_t v = 0;
        if (std::from_chars(id.data(), id.data() + id.size(), v).ec == std::errc())
            out.push_back(v);
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

const Account* MailState::account(const std::string& email) const
{
    for (const auto& a : accounts)
        if (a.email == email)
            return &a;
    return nullptr;
}

MailRunner::MailRunner(std::filesystem::path data_root)
    : data_root_(std::move(data_root)), store_(data_root_ / kMailDirName), state_(std::make_shared<MailState>())
{
}

MailRunner::~MailRunner()
{
    cancel_ = true;
    if (worker_.joinable())
        worker_.join();
}

template <class F> void MailRunner::update(F&& change)
{
    {
        std::lock_guard lock(mutex_);
        auto next = std::make_shared<MailState>(*state_);
        change(*next);
        state_ = std::move(next);
    }
    ++generation_;
    MainWindow::request_redraw();
}

void MailRunner::reload()
{
    std::vector<std::wstring> errors;
    auto accounts = store_.load_accounts(&errors);
    for (const auto& e : errors)
        log::warning(L"Posta: " + e);
    update([&](MailState& s) {
        s.accounts = std::move(accounts);
        s.account_errors = std::move(errors);
        // Analyses of boxes that are gone are dropped.
        for (auto it = s.analyses.begin(); it != s.analyses.end();)
            it = s.account(it->first) ? std::next(it) : s.analyses.erase(it);
    });
}

bool MailRunner::begin(bool connecting)
{
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true))
        return false;
    if (worker_.joinable())
        worker_.join();
    cancel_ = false;
    connecting_ = connecting;
    return true;
}

void MailRunner::finish()
{
    {
        std::lock_guard lock(mutex_);
        progress_.clear();
    }
    connecting_ = false;
    cancel_ = false;
    busy_ = false;
    ++generation_;
    MainWindow::request_redraw();
}

void MailRunner::set_progress(const std::wstring& text)
{
    {
        std::lock_guard lock(mutex_);
        progress_ = text;
    }
    MainWindow::request_redraw();
}

void MailRunner::set_result(std::wstring title, std::vector<MailResultLine> lines)
{
    const bool ok = std::all_of(lines.begin(), lines.end(), [](const MailResultLine& l) { return l.ok; });
    update([&](MailState& s) {
        s.result_title = std::move(title);
        s.result_lines = std::move(lines);
        s.result_ok = ok;
    });
}

void MailRunner::clear_result()
{
    update([](MailState& s) {
        s.result_title.clear();
        s.result_lines.clear();
        s.result_ok = true;
    });
}

void MailRunner::set_state(MailState s)
{
    update([&](MailState& current) { current = std::move(s); });
}

std::wstring MailRunner::progress() const
{
    std::lock_guard lock(mutex_);
    return progress_;
}

std::shared_ptr<const MailState> MailRunner::state() const
{
    std::lock_guard lock(mutex_);
    return state_;
}

void MailRunner::mark_reconnect(const std::string& email)
{
    const auto s = state();
    const Account* a = s->account(email);
    if (!a)
        return;
    Account changed = *a;
    changed.needs_reconnect = true;
    std::wstring error;
    if (!store_.save_account(changed, &error))
        log::warning(L"Posta: non riesco a salvare lo stato di " + w(email) + L": " + error);
    update([&](MailState& st) {
        for (auto& x : st.accounts)
            if (x.email == email)
                x.needs_reconnect = true;
    });
}

bool MailRunner::start_connect(std::string email, std::string app_password)
{
    if (!begin(true)) {
        wipe(app_password);
        return false;
    }
    worker_ = std::jthread([this, email = std::move(email), password = normalize_app_password(app_password)](std::stop_token) mutable {
        set_progress(L"Provo ad accedere a " + w(email) + L"…");
        LoginError kind = LoginError::None;
        std::wstring error;
        auto session = open_session(email, password, &cancel_, kind, error);
        if (!session) {
            wipe(password);
            log::warning(L"Posta: collegamento di " + w(email) + L" non riuscito: " + error);
            set_result(L"La casella non è stata collegata", { { false, error } });
            finish();
            return;
        }
        session->imap->logout();
        Account a;
        a.email = email;
        a.app_password = password;
        a.connected_at = fmt::now_utc_ticks();
        wipe(password);
        const bool saved = store_.save_account(a, &error);
        wipe(a.app_password);
        if (!saved) {
            log::error(L"Posta: non riesco a salvare la casella " + w(email) + L": " + error);
            set_result(L"La casella non è stata salvata", { { false, error } });
            finish();
            return;
        }
        log::info(L"Posta: casella collegata " + w(email) + L" (cartelle: " + w(session->folders.all) + L", " + w(session->folders.trash) + L")");
        reload();
        ++connections_;
        set_result(L"Casella collegata: " + w(email),
                   { { true, L"Ora puoi analizzarla. L'app legge solo mittente, oggetto, data, dimensione e stato letto, mai il testo." } });
        finish();
    });
    wipe(app_password);
    return true;
}

bool MailRunner::start_analyze(std::vector<std::string> accounts, int months)
{
    if (accounts.empty() || !begin(false))
        return false;
    worker_ = std::jthread([this, accounts = std::move(accounts), months](std::stop_token) {
        std::vector<MailResultLine> lines;
        for (const auto& email : accounts) {
            if (cancel_)
                break;
            const ULONGLONG start = GetTickCount64();
            auto fail = [&](const std::wstring& error) {
                lines.push_back({ false, w(email) + L": " + error });
                log::warning(L"Posta: analisi di " + w(email) + L" non riuscita: " + error);
            };
            std::string password;
            if (const Account* a = state()->account(email))
                password = a->app_password;
            set_progress(w(email) + L" · accesso…");
            LoginError kind = LoginError::None;
            std::wstring error;
            auto session = open_session(email, password, &cancel_, kind, error);
            wipe(password);
            if (!session) {
                if (kind == LoginError::Rejected || kind == LoginError::NeedAppPassword)
                    mark_reconnect(email);
                fail(error);
                continue;
            }
            GmailImap& imap = *session->imap;
            uint32_t uidvalidity = 0;
            std::vector<uint32_t> uids;
            set_progress(std::format(L"{} · cerco le mail degli ultimi {} mesi…", w(email), months));
            if (!imap.open(session->folders.all, true, uidvalidity, &error) || !imap.search(analysis_query(months), uids, &error)) {
                fail(error);
                continue;
            }
            const bool truncated = uids.size() > kMaxMessagesPerBox;
            if (truncated) // the highest UIDs are the most recent arrivals
                uids.erase(uids.begin(), uids.end() - static_cast<std::ptrdiff_t>(kMaxMessagesPerBox));

            // Tabs: one Gmail search per category.
            const std::pair<const char*, const char*> categories[] = { { "promotions", "CATEGORY_PROMOTIONS" },
                                                                        { "social", "CATEGORY_SOCIAL" },
                                                                        { "updates", "CATEGORY_UPDATES" },
                                                                        { "forums", "CATEGORY_FORUMS" } };
            std::map<uint32_t, const char*> tab_of_uid;
            bool ok = true;
            for (const auto& [query, label] : categories) {
                set_progress(std::format(L"{} · schede di Gmail…", w(email)));
                std::vector<uint32_t> found;
                if (!imap.search(std::format("category:{} newer_than:{}m", query, months), found, &error)) {
                    ok = false;
                    break;
                }
                for (uint32_t u : found)
                    tab_of_uid.emplace(u, label);
            }
            std::vector<MessageMeta> messages;
            ok = ok && imap.fetch_headers(
                           uids, messages,
                           [&](size_t done, size_t total) {
                               set_progress(std::format(L"{} · lette {} di {} mail", w(email), fmt::number(done), fmt::number(total)));
                           },
                           &error);
            imap.logout();
            if (!ok) {
                fail(error);
                continue;
            }
            for (auto& m : messages) {
                uint32_t uid = 0;
                std::from_chars(m.id.data(), m.id.data() + m.id.size(), uid);
                if (const auto t = tab_of_uid.find(uid); t != tab_of_uid.end())
                    m.labels.push_back(t->second);
            }
            auto analysis = std::make_shared<AccountAnalysis>(summarize(email, months, messages));
            analysis->truncated = truncated;
            analysis->folder = session->folders.all;
            analysis->uidvalidity = uidvalidity;
            std::vector<const SenderSummary*> all;
            for (const auto& s : analysis->senders)
                all.push_back(&s);
            const Totals t = totals_of(all);
            log::info(std::format(L"Posta: analizzata {} ({} mesi) in {} s: {}{}", w(email), months, (GetTickCount64() - start) / 1000,
                                  totals_text(t), truncated ? L" (limite di 5.000 mail raggiunto)" : L""));
            lines.push_back({ true, w(email) + L": " + totals_text(t) + (truncated ? L" · solo le 5.000 più recenti" : L"") });
            update([&](MailState& s) {
                s.analyses[email] = analysis;
                // Earlier marks refer to the old list.
                for (auto it = s.done.begin(); it != s.done.end();)
                    it = it->first.account == email ? s.done.erase(it) : std::next(it);
            });
        }
        if (cancel_)
            lines.push_back({ false, L"Analisi interrotta." });
        set_result(L"Analisi", std::move(lines));
        finish();
    });
    return true;
}

bool MailRunner::start_unsubscribe(std::vector<SenderKey> senders, std::filesystem::path history_file)
{
    if (senders.empty() || !begin(false))
        return false;
    worker_ = std::jthread([this, senders = std::move(senders), history_file = std::move(history_file)](std::stop_token) {
        std::vector<MailResultLine> lines;
        size_t ok_count = 0, n = 0;
        for (const SenderKey& key : senders) {
            if (cancel_)
                break;
            const auto s = state();
            const auto a = s->analyses.find(key.account);
            if (a == s->analyses.end())
                continue;
            const auto it = std::find_if(a->second->senders.begin(), a->second->senders.end(),
                                         [&](const SenderSummary& x) { return x.from.email == key.email; });
            if (it == a->second->senders.end() || !it->unsubscribe.one_click)
                continue;
            set_progress(std::format(L"Disiscrizione {} di {} · {}", ++n, senders.size(), w(key.email)));
            std::wstring error;
            const bool ok = one_click_unsubscribe(it->unsubscribe.https, &error);
            const std::wstring host = parse_url(w(it->unsubscribe.https)).value_or(UrlParts{}).host;
            log::info(std::format(L"Posta: disiscrizione one-click da {} ({}) via {}: {}", w(key.email), w(key.account), host,
                                  ok ? L"fatta" : error));
            lines.push_back({ ok, sender_label(*it) + (ok ? L": disiscritto" : L": " + error) });
            if (ok) {
                ++ok_count;
                update([&](MailState& st) { st.done[key].unsubscribed = true; });
            }
        }
        const size_t attempted = lines.size();
        if (cancel_)
            lines.push_back({ false, L"Interrotta: le altre disiscrizioni non sono state inviate." });
        const std::wstring summary = std::format(L"{} disiscrizioni fatte su {}", ok_count, attempted);
        write_history(history_file, L"Posta: disiscrizione", summary, lines);
        set_result(L"Disiscrizione: " + summary, std::move(lines));
        finish();
    });
    return true;
}

bool MailRunner::start_trash(std::vector<SenderKey> senders, std::filesystem::path history_file)
{
    if (senders.empty() || !begin(false))
        return false;
    worker_ = std::jthread([this, senders = std::move(senders), history_file = std::move(history_file)](std::stop_token) {
        std::vector<MailResultLine> lines;
        size_t total = 0;
        std::set<std::string> accounts;
        for (const auto& k : senders)
            accounts.insert(k.account);
        for (const auto& email : accounts) {
            if (cancel_)
                break;
            const auto s = state();
            const auto a = s->analyses.find(email);
            const Account* account = s->account(email);
            if (a == s->analyses.end() || !account)
                continue;
            set_progress(w(email) + L" · accesso…");
            LoginError kind = LoginError::None;
            std::wstring error;
            std::string password = account->app_password;
            auto session = open_session(email, password, &cancel_, kind, error);
            wipe(password);
            uint32_t uidvalidity = 0;
            if (session && session->imap->open(a->second->folder, false, uidvalidity, &error) && uidvalidity != a->second->uidvalidity)
                error = L"la casella è cambiata dopo l'analisi: analizzala di nuovo";
            if (!session || !error.empty()) {
                if (kind == LoginError::Rejected || kind == LoginError::NeedAppPassword)
                    mark_reconnect(email);
                lines.push_back({ false, w(email) + L": " + error });
                log::warning(L"Posta: cestino su " + w(email) + L" non riuscito: " + error);
                continue;
            }
            for (const SenderKey& key : senders) {
                if (key.account != email || cancel_)
                    continue;
                const auto it = std::find_if(a->second->senders.begin(), a->second->senders.end(),
                                             [&](const SenderSummary& x) { return x.from.email == key.email; });
                if (it == a->second->senders.end())
                    continue;
                size_t moved = 0;
                const bool ok = session->imap->move(
                    uids_of(it->ids), session->folders.trash, moved,
                    [&](size_t d, size_t t) { set_progress(std::format(L"Nel cestino · {} · {} di {}", w(key.email), fmt::number(d), fmt::number(t))); },
                    &error);
                total += moved;
                log::info(std::format(L"Posta: {} mail di {} ({}) spostate nel cestino{}", moved, w(key.email), w(email),
                                      ok ? L"" : L"; errore: " + error));
                lines.push_back({ ok, std::format(L"{}: {} mail nel cestino{}", sender_label(*it), fmt::number(moved), ok ? L"" : L" · " + error) });
                if (moved)
                    update([&](MailState& st) { st.done[key].trashed = moved; });
            }
            session->imap->logout();
        }
        if (cancel_)
            lines.push_back({ false, L"Interrotto." });
        const std::wstring summary = std::format(L"{} mail nel Cestino di Gmail (recuperabili per 30 giorni)", fmt::number(total));
        write_history(history_file, L"Posta: nel cestino", summary, lines);
        set_result(summary, std::move(lines));
        finish();
    });
    return true;
}

bool MailRunner::disconnect(const std::string& account, const std::filesystem::path& history_file)
{
    if (busy())
        return false;
    std::wstring error;
    const bool removed = store_.remove_account(account, &error);
    log::info(L"Posta: casella " + w(account) + (removed ? L" scollegata" : L" non scollegata: " + error));
    std::vector<MailResultLine> lines;
    lines.push_back({ removed, removed ? L"La password per le app è stata cancellata dal PC." : L"Non riesco a cancellarla: " + error });
    lines.push_back({ true, L"Revocala anche su myaccount.google.com/apppasswords, così non vale più da nessuna parte." });
    write_history(history_file, L"Posta: casella scollegata", w(account), lines);
    update([&](MailState& st) {
        st.analyses.erase(account);
        for (auto it = st.done.begin(); it != st.done.end();)
            it = it->first.account == account ? st.done.erase(it) : std::next(it);
    });
    reload();
    set_result(L"Casella scollegata: " + w(account), std::move(lines));
    return removed;
}

void MailRunner::write_history(const std::filesystem::path& file, const std::wstring& title, const std::wstring& summary,
                               const std::vector<MailResultLine>& lines)
{
    if (file.empty())
        return;
    HistoryEntry e;
    e.time = fmt::now_utc_ticks();
    e.section = L"posta";
    e.title = title;
    e.summary = summary;
    for (const auto& l : lines)
        e.items.push_back({ l.text, {}, 0, l.ok });
    std::wstring error, note;
    if (!append_history(file, e, &error, &note))
        log::error(L"Non riesco a scrivere la cronologia: " + error);
    if (!note.empty())
        log::warning(L"Cronologia: " + note);
    ++history_changes_;
}

} // namespace md::ui
