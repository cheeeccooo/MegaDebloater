#pragma once

#include "core/report.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace md::ui {

// Runs the read-only analysis on a worker thread (plan, 4 "Lavoro in background").
// Results are published twice: first everything but the disk space, then with the space
// measured. Every change asks the window for a redraw.
class AnalysisRunner {
public:
    AnalysisRunner() = default;
    ~AnalysisRunner();
    AnalysisRunner(const AnalysisRunner&) = delete;
    AnalysisRunner& operator=(const AnalysisRunner&) = delete;

    // Starts a new analysis unless one is running. Returns false if one is already running.
    bool start();
    bool running() const { return running_.load(); }
    bool measuring_space() const { return measuring_space_.load(); }

    std::wstring progress() const;
    std::shared_ptr<const Analysis> result() const;
    // Incremented at every publication: the pages compare it to refresh what they derive.
    unsigned generation() const { return generation_.load(); }

    // Health groups the user marked as fixed: used by the next analysis.
    void set_health_marks(std::map<std::wstring, int64_t> marks);
    // The current result classified again with new marks (fast: nothing is read again).
    void reclassify(std::map<std::wstring, int64_t> marks);

    // For --screenshot: a result computed elsewhere, synchronously.
    void set_result(std::shared_ptr<const Analysis> analysis);

private:
    void work(std::stop_token stop);
    void publish(std::shared_ptr<const Analysis> analysis);
    void set_progress(const std::wstring& text);

    mutable std::mutex mutex_;
    std::shared_ptr<const Analysis> result_;
    std::map<std::wstring, int64_t> marks_;
    std::wstring progress_;
    std::atomic<bool> running_{ false };
    std::atomic<bool> measuring_space_{ false };
    std::atomic<bool> cancel_{ false };
    std::atomic<unsigned> generation_{ 0 };
    std::jthread worker_;
};

// Runs the whole analysis on the calling thread (COM already initialized). For --screenshot.
std::shared_ptr<const Analysis> run_analysis_now();

} // namespace md::ui
