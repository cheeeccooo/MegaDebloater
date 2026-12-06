#pragma once

#include "platform/space_scan.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace md::ui {

struct SpaceResult {
    std::wstring drive;  // "C:"
    SpaceScan scan;
    int64_t scanned_at = 0;
};

// Reads the folder tree of one drive at a time on a worker thread (read-only).
class SpaceRunner {
public:
    SpaceRunner() = default;
    ~SpaceRunner();
    SpaceRunner(const SpaceRunner&) = delete;
    SpaceRunner& operator=(const SpaceRunner&) = delete;

    // "C:". Returns false if a scan is running.
    bool start_scan(const std::wstring& drive);
    void cancel() { cancel_ = true; }
    bool busy() const { return busy_.load(); }
    std::wstring scanning() const;  // drive being read
    std::wstring progress() const;
    std::shared_ptr<const SpaceResult> result(const std::wstring& drive) const;

    // For --screenshot.
    void set_result(std::shared_ptr<const SpaceResult> r);

private:
    mutable std::mutex mutex_;
    std::map<std::wstring, std::shared_ptr<const SpaceResult>> results_;
    std::wstring scanning_, progress_;
    std::atomic<bool> busy_{ false }, cancel_{ false };
    std::jthread worker_;
};

} // namespace md::ui
