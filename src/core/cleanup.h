#pragma once

// Pulizia (plan, 5.2): categories, read-only size calculation, execution and summary.
// Discovery takes every base folder from CleanupPaths, so tests can run it on a fake tree.

#include "core/history.h"
#include "platform/fileops.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace md {

enum class CleanupKind {
    Files,                 // targets deleted by the engine (platform/fileops)
    WindowsUpdate,         // targets, with the Windows Update service stopped and restarted
    DeliveryOptimization,  // Delete-DeliveryOptimizationCache
    Conda,                 // conda clean --all
    Pip,                   // pip cache purge
    Npm,                   // npm cache clean --force
    ComponentStore,        // DISM /Online /Cleanup-Image /StartComponentCleanup
};

struct CleanupCategory {
    // What it is.
    std::wstring id;           // "temp", "browser:edge", "conda"
    std::wstring title;        // "File temporanei"
    std::wstring description;  // what it holds and what happens afterwards
    CleanupKind kind = CleanupKind::Files;
    bool review = false;       // "Da rivedere": not selected by default
    std::vector<DeleteTarget> targets;
    std::vector<std::wstring> processes;  // must be closed first ("msedge.exe")
    std::wstring program_name;            // "Edge", for the messages about processes
    std::filesystem::path tool;           // program that does the cleaning
    std::wstring tool_args;               // arguments before the command (e.g. "-I -m pip")
    std::filesystem::path tool_cache;     // folder measured before and after the tool
    bool backup = false;                  // Windows.old: backup privileges, link entries removed

    // Filled by the scan.
    bool measured = false;     // size known
    uint64_t bytes = 0, files = 0;
    std::wstring volume;       // "C:"
    std::wstring blocked;      // not empty: cannot be chosen now, and why (Italian)
    std::wstring note;         // extra information (e.g. files that cannot be read)

    bool selected_by_default() const { return !review; }
    bool selectable() const { return blocked.empty() && (bytes > 0 || kind == CleanupKind::ComponentStore); }
    // Folders and files shown in the details.
    std::vector<std::wstring> locations() const;
};

struct RecycleBinInfo {
    bool known = false;
    uint64_t bytes = 0, items = 0;
    std::vector<std::pair<std::wstring, uint64_t>> per_volume;  // "C:" -> bytes
};

struct CleanupScan {
    int64_t taken_at = 0;  // UTC ticks
    std::vector<CleanupCategory> categories;
    RecycleBinInfo recycle_bin;
    std::wstring settings_error;  // not empty: settings.json is invalid, the cleanup is blocked

    // Categories with a known size (the recycle bin apart).
    uint64_t total_bytes() const;
    // Categories and recycle bin on one volume ("C:").
    uint64_t removable_on(const std::wstring& volume) const;
    // Number of things with something to remove, recycle bin included.
    int removable_count() const;
    const CleanupCategory* find(const std::wstring& id) const;
};

// Where things are. From the system, or a fake tree for tests.
struct CleanupPaths {
    std::filesystem::path user_temp;        // %TEMP%
    std::filesystem::path windows;          // C:\Windows
    std::filesystem::path system_drive;     // C:\ .
    std::filesystem::path local_appdata;    // %LOCALAPPDATA%
    std::filesystem::path roaming_appdata;  // %APPDATA%
    std::filesystem::path local_low;        // %USERPROFILE%\AppData\LocalLow
    std::filesystem::path user_profile;     // %USERPROFILE%
    std::filesystem::path program_data;     // C:\ProgramData

    static CleanupPaths from_system();
};

// Categories that exist on this PC, in the order of the plan. With find_tools, conda, pip and npm
// are looked for and asked where their cache is (local commands, no network).
std::vector<CleanupCategory> discover_categories(const CleanupPaths& paths, bool find_tools = true);

// Read-only size of one category, with the excluded paths applied. Sets measured/bytes/blocked/note.
void measure_category(CleanupCategory& c, const std::vector<std::filesystem::path>& excluded,
                      const std::atomic<bool>* cancel = nullptr);

// Read-only: discovers, measures, and reads the recycle bin. Nothing is changed.
CleanupScan scan_cleanup(const CleanupPaths& paths, const std::vector<std::filesystem::path>& excluded,
                         const std::atomic<bool>* cancel = nullptr,
                         const std::function<void(const std::wstring&)>& on_step = {});

RecycleBinInfo query_recycle_bin();

struct CategoryResult {
    std::wstring id, title;
    bool ran = false;          // false: skipped (message says why)
    bool ok = true;            // false: failed or partly failed
    uint64_t freed = 0;        // bytes
    DeleteStats stats;         // files engine (Files, WindowsUpdate, Windows.old)
    std::wstring message;      // what went wrong, or a note
};

struct CleanupRun {
    int64_t started = 0, finished = 0;  // UTC ticks
    std::vector<CategoryResult> results;
    bool cancelled = false;
    uint64_t free_before = 0, free_after = 0;  // system drive

    uint64_t freed() const;
    uint64_t skipped_files() const;
};

// Cleans one category. `progress` receives short texts ("1.234 file · 56 MB").
CategoryResult run_category(const CleanupCategory& c, const std::vector<std::filesystem::path>& excluded,
                            const std::atomic<bool>* cancel, const std::function<void(const std::wstring&)>& progress);

// Empties the recycle bin of every drive. Returns the bytes freed.
CategoryResult empty_recycle_bin();

// "Liberati 6,13 GB · 23 file saltati perché in uso o protetti".
std::wstring cleanup_summary(uint64_t freed, uint64_t skipped);
// "1.234 file · 12 saltati perché in uso" for one category.
std::wstring result_detail(const CategoryResult& r);
HistoryEntry history_entry_for(const CleanupRun& run);
// "Spazio libero su C: 861 GB prima, 861 GB dopo (+572 MB)." The change is shown because the two
// totals often round to the same number.
std::wstring free_space_change(const std::wstring& drive, uint64_t before, uint64_t after);

// Exposed for tests.
std::vector<std::filesystem::path> chromium_cache_folders(const std::filesystem::path& user_data);
struct FirefoxProfile {
    std::wstring path;     // as written, with '/' turned into '\'
    bool relative = true;
};
std::vector<FirefoxProfile> parse_profiles_ini(const std::string& text);
// tarballs.total_size + packages.total_size of "conda clean --all --dry-run --json".
std::optional<uint64_t> parse_conda_dry_run(const std::string& json_text);

} // namespace md
