#pragma once

#include "platform/programs.h"
#include "platform/winget.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace md::ui {

struct ProgramsState {
    std::vector<Program> programs;
    std::wstring error;
    int64_t read_at = 0;
    bool sizes_done = false;  // the install folders without EstimatedSize have been measured
};

// Result of the last uninstall.
struct UninstallRun {
    std::wstring name;
    bool ok = false;
    bool still_installed = false;
    std::wstring error;
    bool restore_requested = false, restore_verified = false;
    bool stopped_for_restore = false;  // the point failed: nothing was run, the user decides
    std::wstring restore_error;
    std::filesystem::path restore_file;
    std::vector<Leftover> leftovers;  // found after a desktop program was removed
};

// Result of the leftovers the user chose to remove.
struct LeftoverRun {
    std::wstring name;
    LeftoverOutcome outcome;
};

// winget's list of updates, read on the user's click.
struct UpdatesState {
    std::vector<WingetUpgrade> upgrades;
    std::wstring error;
    int64_t checked_at = 0;
};

// Result of the last updates the user confirmed.
struct UpgradeRun {
    struct Item {
        std::wstring name, id;
        bool ok = false;
        std::wstring error;
    };
    std::vector<Item> items;
};

// Reads the installed programs (read-only) and uninstalls the one the user confirmed, on a worker thread.
class ProgramsRunner {
public:
    explicit ProgramsRunner(std::filesystem::path restore_dir);
    ~ProgramsRunner();
    ProgramsRunner(const ProgramsRunner&) = delete;
    ProgramsRunner& operator=(const ProgramsRunner&) = delete;

    // The list first, then the sizes of the folders. Returns false if something is running.
    bool start_read();
    // With `restore_point`, a verified restore point first (plan, 5.9); if it fails nothing runs.
    bool start_uninstall(Program program, bool restore_point);
    // winget: the list of updates (network, on the user's click only) and the confirmed updates,
    // one at a time; afterwards the programs and the updates are read again.
    bool start_check_updates();
    bool start_upgrade(std::vector<WingetUpgrade> upgrades);
    // The leftovers the user confirmed: registry keys into a restore file first.
    bool start_remove_leftovers(std::wstring program_name, std::vector<Leftover> leftovers);

    bool busy() const { return busy_.load(); }
    bool uninstalling() const { return uninstalling_.load(); }
    bool upgrading() const { return upgrading_.load(); }
    bool checking_updates() const { return checking_.load(); }
    std::shared_ptr<const UpdatesState> updates() const;
    std::shared_ptr<const UpgradeRun> last_upgrade() const;
    unsigned upgrades_finished() const { return upgrades_finished_.load(); }
    std::shared_ptr<const LeftoverRun> last_leftovers() const;
    unsigned leftovers_finished() const { return leftovers_finished_.load(); }
    std::wstring progress() const;
    std::shared_ptr<const ProgramsState> state() const;
    std::shared_ptr<const UninstallRun> last_uninstall() const;
    unsigned generation() const { return generation_.load(); }
    unsigned uninstalls_finished() const { return uninstalls_finished_.load(); }

    // For --screenshot: a list read elsewhere.
    void set_state(std::shared_ptr<const ProgramsState> state);

private:
    bool begin(bool uninstalling);
    void read_now();  // on the worker thread
    void publish(ProgramsState s);
    void set_progress(const std::wstring& text);
    void check_updates_now();  // on the worker thread

    std::filesystem::path restore_dir_;
    mutable std::mutex mutex_;
    std::shared_ptr<const ProgramsState> state_;
    std::shared_ptr<const UninstallRun> last_uninstall_;
    std::shared_ptr<const UpdatesState> updates_;
    std::shared_ptr<const UpgradeRun> last_upgrade_;
    std::atomic<bool> upgrading_{ false };
    std::atomic<bool> checking_{ false };
    std::atomic<unsigned> upgrades_finished_{ 0 };
    std::shared_ptr<const LeftoverRun> last_leftovers_;
    std::atomic<unsigned> leftovers_finished_{ 0 };
    std::wstring progress_;
    std::atomic<bool> busy_{ false };
    std::atomic<bool> uninstalling_{ false };
    std::atomic<bool> stop_{ false };
    std::atomic<unsigned> generation_{ 0 };
    std::atomic<unsigned> uninstalls_finished_{ 0 };
    std::jthread worker_;
};

} // namespace md::ui
