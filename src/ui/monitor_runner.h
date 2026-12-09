#pragma once

// Monitor (plan, 5.11): reads the processes on a worker thread (read-only). Every 2 seconds while
// the page is on screen, every 10 seconds otherwise, so the history of «Cosa mi sta bloatando»
// grows while the app is open. The history is saved in MegaDebloater_data\monitor\storico.json.
// It also waits for the answer of Claude Code started by the page (files in data\claude\monitor).

#include "core/monitor.h"
#include "core/monitor_history.h"
#include "platform/proc_list.h"

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace md::ui {

struct MonitorState {
    monitor::Sample sample;
    std::vector<monitor::Group> groups;
    // «Cosa mi sta bloatando».
    std::vector<monitor::Contributor> since_start, day, week;
    double day_hours = 0, week_hours = 0;  // time observed by the app
    int64_t history_since = 0;             // Unix seconds of the oldest hour kept (0: none)
};

struct ClaudeJob {
    enum class Status { None, Running, Done, Failed };
    Status status = Status::None;
    int64_t started_at = 0, finished_at = 0;  // Unix seconds
    std::wstring error;
    std::optional<monitor::ClaudeAnswer> answer;
};

class MonitorRunner {
public:
    // `data_root`: MegaDebloater_data. `persist`: false for --screenshot (nothing is written).
    MonitorRunner(std::filesystem::path data_root, bool persist);
    ~MonitorRunner();
    MonitorRunner(const MonitorRunner&) = delete;
    MonitorRunner& operator=(const MonitorRunner&) = delete;

    void start();             // the worker thread
    void sample_now();        // two readings one second apart, on this thread (for --screenshot)
    void set_visible();       // called by the page every frame it is drawn
    void refresh_context();   // read again startup entries, tasks and background permissions

    std::shared_ptr<const MonitorState> state() const;
    const monitor::Knowledge* knowledge() const { return kb_ ? &*kb_ : nullptr; }
    const std::wstring& knowledge_error() const { return kb_error_; }

    // Claude: the folder and its files are written by the page; the runner waits for fine.txt.
    std::filesystem::path claude_dir() const { return data_root_ / L"claude" / L"monitor"; }
    void claude_started();
    ClaudeJob claude_job() const;
    void forget_claude_answer();

    // processi.md and storico.md for Claude, from the last reading.
    std::string processes_markdown() const;
    std::string history_markdown() const;

private:
    void loop(std::stop_token st);
    void read_once(bool keep_history);
    void update_context(bool force);
    void check_claude();
    void load_history();
    void save_history();
    void load_claude_answer();

    std::filesystem::path data_root_;
    bool persist_ = true;
    std::optional<monitor::Knowledge> kb_;
    std::wstring kb_error_;

    // Worker only.
    ProcessReader reader_;
    monitor::Context ctx_;
    std::optional<monitor::Sample> previous_;
    monitor::History history_;
    unsigned long long context_at_ = 0, tasks_at_ = 0, saved_at_ = 0, ranked_at_ = 0;

    mutable std::mutex mutex_;
    std::shared_ptr<const MonitorState> state_;
    ClaudeJob claude_;
    std::atomic<unsigned long long> visible_at_{ 0 };
    std::atomic<bool> context_requested_{ false };
    std::condition_variable_any wake_;
    std::mutex wake_mutex_;
    std::jthread worker_;
};

} // namespace md::ui
