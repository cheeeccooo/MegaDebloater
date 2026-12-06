#pragma once

#include "core/tweaks/catalog.h"
#include "core/tweaks/engine.h"
#include "core/tweaks/startup.h"

#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <wil/resource.h>

namespace md::ui {

// Current state of every item and the programs at startup, read on the worker thread (DISM is slow).
struct TweakStates {
    std::map<std::wstring, tweaks::ItemState> items;
    std::vector<tweaks::StartupEntry> startup;
    int64_t read_at = 0;
};

struct TweakItemResult {
    std::wstring id, title;
    bool ok = true;
    int changed = 0, already = 0;
    std::wstring error;
};

// Result of the last application.
struct TweakRun {
    std::wstring title;
    // Restore file written before anything changed (empty when nothing had to change).
    std::filesystem::path restore_file;
    std::wstring file_error;           // the file could not be written: nothing applied
    // Restore point.
    bool restore_requested = false;
    bool restore_verified = false;
    std::wstring restore_error;
    bool stopped_for_restore = false;  // nothing applied: the point failed and the UI must decide
    // Nothing applied: these values changed outside the app after the last reading.
    std::vector<std::wstring> changed_outside;
    std::vector<TweakItemResult> items;
    std::wstring restart;              // strongest restart needed: "explorer", "logoff", "reboot"
    bool ok() const;
};

struct TweakRequest {
    std::wstring title;                // "Impostazioni di Windows"
    std::vector<tweaks::Item> items;
    bool restore_point = true;         // create and verify one first
};

// Runs the tweak engine on a worker thread with the real system backend: reading the states and
// applying. Before changing anything it writes the restore file (.reg) with the values of before
// in `restore_dir`, then creates the verified restore point. Every change is logged.
//
// Changes made outside the app (Windows Settings, Task Manager...) are noticed by a watcher thread
// (registry and folder notifications, no polling): the values are read again and compared with the
// last reading. When they differ, changed_outside() stays true until the next reading, and the UI
// blocks every change until the user reloads. start_apply() compares once more before writing.
class TweakRunner {
public:
    explicit TweakRunner(std::filesystem::path restore_dir);
    ~TweakRunner();
    TweakRunner(const TweakRunner&) = delete;
    TweakRunner& operator=(const TweakRunner&) = delete;

    // Read-only. Returns false if something is already running.
    bool start_read(std::vector<tweaks::Item> items);
    bool start_apply(TweakRequest request);
    bool start_restart_explorer();

    // Starts the watcher of changes made outside the app (not in --screenshot).
    void start_watching();
    // Compare now (the window came back to the front, the display changed).
    void request_check();
    bool changed_outside() const { return outside_.load(); }
    // What changed outside, for the UI: item titles and "Avvio: <program>".
    std::vector<std::wstring> outside_changes() const;

    const std::filesystem::path& restore_dir() const { return restore_dir_; }
    bool busy() const { return busy_.load(); }
    bool applying() const { return applying_.load(); }
    std::wstring progress() const;
    std::shared_ptr<const TweakStates> states() const;
    std::shared_ptr<const TweakRun> last_run() const;
    unsigned runs_finished() const { return runs_finished_.load(); }
    unsigned generation() const { return generation_.load(); }

    // For --screenshot.
    void set_states(std::shared_ptr<const TweakStates> s);
    void set_last_run(std::shared_ptr<const TweakRun> r);
    void set_outside_changes(std::vector<std::wstring> names);  // empty: none

private:
    bool begin(bool applying);
    void set_progress(const std::wstring& text);
    void read_now(const std::vector<tweaks::Item>& items);
    void finish(TweakRun run, bool read_again = true);
    // Reads every item and the programs at startup again and returns what differs from the last
    // reading. `slow`: also the items read with DISM.
    std::vector<std::wstring> changes_since_reading(bool slow) const;
    void mark_outside(const std::vector<std::wstring>& names);
    void watch_loop(std::stop_token stop);

    std::filesystem::path restore_dir_;
    std::vector<tweaks::Item> last_items_;  // read again after each job
    mutable std::mutex mutex_;
    std::shared_ptr<const TweakStates> states_;
    std::shared_ptr<const TweakRun> last_run_;
    std::wstring progress_;
    std::atomic<bool> busy_{ false };
    std::atomic<bool> applying_{ false };
    std::atomic<unsigned> runs_finished_{ 0 };
    std::atomic<unsigned> generation_{ 0 };
    std::jthread worker_;

    std::atomic<bool> outside_{ false };
    std::vector<std::wstring> outside_names_;  // under mutex_
    wil::unique_event stop_event_{ wil::EventOptions::ManualReset };
    wil::unique_event check_event_{ wil::EventOptions::None };
    wil::unique_event rearm_event_{ wil::EventOptions::None };
    std::jthread watcher_;  // last: stopped first
};

// "reboot" > "logoff" > "explorer" > "".
std::wstring stronger_restart(const std::wstring& a, const std::wstring& b);

} // namespace md::ui
