#pragma once

// Posta (plan, 5.8): everything that talks to Gmail runs here, on a worker thread, and only after a
// click of the user. One operation at a time.

#include "core/mail/analysis.h"
#include "core/mail/store.h"

#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace md::ui {

struct SenderKey {
    std::string account, email;
    auto operator<=>(const SenderKey&) const = default;
};

struct SenderStatus {
    bool unsubscribed = false;
    size_t trashed = 0;
};

struct MailResultLine {
    bool ok = true;
    std::wstring text;
};

struct MailState {
    std::vector<mail::Account> accounts;  // passwords included: never shown
    std::vector<std::wstring> account_errors;
    std::map<std::string, std::shared_ptr<const mail::AccountAnalysis>> analyses;  // by account
    std::map<SenderKey, SenderStatus> done;

    // Result of the last operation.
    std::wstring result_title;
    std::vector<MailResultLine> result_lines;
    bool result_ok = true;

    const mail::Account* account(const std::string& email) const;
};

class MailRunner {
public:
    explicit MailRunner(std::filesystem::path data_root);
    ~MailRunner();
    MailRunner(const MailRunner&) = delete;
    MailRunner& operator=(const MailRunner&) = delete;

    // Reads the boxes from disk (no network).
    void reload();

    // Tries the login and, if it works, saves the box (also replaces the password of a known box).
    bool start_connect(std::string email, std::string app_password);
    bool start_analyze(std::vector<std::string> accounts, int months);
    // RFC 8058 one-click for the senders that offer it.
    bool start_unsubscribe(std::vector<SenderKey> senders, std::filesystem::path history_file);
    // Moves to the Gmail trash the mails of these senders found by the last analysis.
    bool start_trash(std::vector<SenderKey> senders, std::filesystem::path history_file);
    // Deletes the saved password (no network). False if something is running.
    bool disconnect(const std::string& account, const std::filesystem::path& history_file);

    void cancel() { cancel_ = true; }
    bool cancel_requested() const { return cancel_.load(); }
    bool busy() const { return busy_.load(); }
    bool connecting() const { return connecting_.load(); }
    std::wstring progress() const;
    std::shared_ptr<const MailState> state() const;
    unsigned generation() const { return generation_.load(); }
    // Incremented when an operation that writes history.json ends.
    unsigned history_changes() const { return history_changes_.load(); }
    // Incremented when a connection succeeds (the page closes the form).
    unsigned connections() const { return connections_.load(); }

    void clear_result();
    // For --screenshot: a state built elsewhere.
    void set_state(MailState s);

private:
    bool begin(bool connecting);
    void finish();
    void set_progress(const std::wstring& text);
    void set_result(std::wstring title, std::vector<MailResultLine> lines);
    template <class F> void update(F&& change);
    void write_history(const std::filesystem::path& file, const std::wstring& title, const std::wstring& summary,
                       const std::vector<MailResultLine>& lines);
    void mark_reconnect(const std::string& email);

    std::filesystem::path data_root_;
    mail::Store store_;
    mutable std::mutex mutex_;
    std::shared_ptr<const MailState> state_;
    std::wstring progress_;
    std::atomic<bool> busy_{ false };
    std::atomic<bool> connecting_{ false };
    std::atomic<bool> cancel_{ false };
    std::atomic<unsigned> generation_{ 0 };
    std::atomic<unsigned> history_changes_{ 0 };
    std::atomic<unsigned> connections_{ 0 };
    std::jthread worker_;
};

} // namespace md::ui
