#pragma once

#include "core/cleanup.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace md::ui {

// Runs the Pulizia on a worker thread: the read-only size calculation, and the cleaning the user
// confirmed. After each cleaning the result goes into history.json and the sizes are calculated again.
class CleanupRunner {
public:
    explicit CleanupRunner(CleanupPaths paths);
    ~CleanupRunner();
    CleanupRunner(const CleanupRunner&) = delete;
    CleanupRunner& operator=(const CleanupRunner&) = delete;

    // Read-only. Returns false if something is already running.
    bool start_scan(std::vector<std::filesystem::path> excluded);
    // Cleans these categories of the current scan. Returns false if something is already running.
    bool start_clean(std::vector<std::wstring> ids, std::vector<std::filesystem::path> excluded, std::filesystem::path history_file);
    bool start_empty_recycle_bin(std::vector<std::filesystem::path> excluded, std::filesystem::path history_file);
    // Stops at the next file (a running command such as DISM is never killed).
    void cancel() { cancel_ = true; }
    bool cancel_requested() const { return cancel_.load(); }

    bool busy() const { return busy_.load(); }
    bool cleaning() const { return cleaning_.load(); }
    std::wstring progress() const;
    std::shared_ptr<const CleanupScan> scan() const;
    std::shared_ptr<const CleanupRun> last_run() const;
    // Incremented at every publication (scan or run).
    unsigned generation() const { return generation_.load(); }
    // Incremented when a cleaning ends: the shell reloads the history and refreshes the analysis.
    unsigned runs_finished() const { return runs_finished_.load(); }

    // For --screenshot: a scan computed elsewhere, synchronously.
    void set_scan(std::shared_ptr<const CleanupScan> scan);

private:
    bool begin(bool cleaning);
    void scan_now(const std::vector<std::filesystem::path>& excluded);
    void finish_run(CleanupRun run, const HistoryEntry& entry, const std::filesystem::path& history_file);
    void set_progress(const std::wstring& text);
    void publish();

    CleanupPaths paths_;
    mutable std::mutex mutex_;
    std::shared_ptr<const CleanupScan> scan_;
    std::shared_ptr<const CleanupRun> last_run_;
    std::wstring progress_;
    std::atomic<bool> busy_{ false };
    std::atomic<bool> cleaning_{ false };
    std::atomic<bool> cancel_{ false };
    std::atomic<unsigned> generation_{ 0 };
    std::atomic<unsigned> runs_finished_{ 0 };
    std::jthread worker_;
};

} // namespace md::ui
