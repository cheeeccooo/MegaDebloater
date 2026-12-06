#pragma once

// Safe deletion engine for the Pulizia (plan, 5.2 and 7.5).
// - Measuring and deleting walk the tree with the same rules, so the preview and the result agree.
// - Junctions and symbolic links are never followed. Every folder is opened without following
//   reparse points and kept open (no FILE_SHARE_DELETE) while its content is processed, so it
//   cannot be swapped for a link half-way.
// - A file is deleted only if nobody else has it open: files in use are skipped and counted.
// - Protected folders (drive roots, Windows, System32, Program Files, profiles...) are refused.

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace md {

enum class TargetKind {
    Contents,  // everything inside the folder; the folder itself stays
    Folder,    // the folder and everything inside it
    File,      // one file
    Matching,  // files directly inside the folder whose name matches `pattern` ("thumbcache_*.db")
};

struct DeleteTarget {
    std::filesystem::path path;
    TargetKind kind = TargetKind::Contents;
    std::wstring pattern;         // Matching only; * and ?, case-insensitive
    int64_t min_age_seconds = 0;  // files created or written more recently are kept
};

struct DeleteContext {
    std::vector<std::filesystem::path> excluded;  // never touched, nor anything inside them
    const std::atomic<bool>* cancel = nullptr;
    // Windows.old: open everything with backup semantics (the caller enables SeBackup/SeRestore
    // with BackupPrivileges) and delete the junction and link entries themselves, never what they point to.
    bool backup_semantics = false;
    bool remove_link_entries = false;
    // Leftovers of a program just uninstalled (plan, 5.4): folders inside Program Files may be
    // removed; Program Files and Common Files themselves never.
    bool allow_inside_program_files = false;
    // Called every few hundred files with the running totals.
    std::function<void(uint64_t files, uint64_t bytes)> on_progress;
};

struct DeleteStats {
    uint64_t bytes = 0;          // deleted, or (when measuring) that would be deleted
    uint64_t files = 0;
    uint64_t folders = 0;        // folders removed (or that would be removed)
    uint64_t in_use = 0, in_use_bytes = 0;  // open in another program: skipped
    uint64_t denied = 0, denied_bytes = 0;  // protected by Windows permissions: skipped
    uint64_t recent = 0, recent_bytes = 0;  // newer than min_age_seconds: kept
    uint64_t links = 0;          // junctions and symbolic links: not followed
    uint64_t excluded = 0;       // entries inside an excluded path
    uint64_t errors = 0;         // any other failure
    std::vector<std::wstring> error_samples;  // "path: reason", at most kMaxErrorSamples
    bool cancelled = false;
    std::wstring refused;        // not empty: the target is protected and nothing was done

    static constexpr size_t kMaxErrorSamples = 5;
    uint64_t skipped() const { return in_use + denied; }
    uint64_t skipped_bytes() const { return in_use_bytes + denied_bytes; }
    void add(const DeleteStats& other);
};

// Read-only: what delete_target would remove now, with the same rules. Files in use can only be
// found out by trying, so they are counted as deletable here.
DeleteStats measure_target(const DeleteTarget& target, const DeleteContext& context);
DeleteStats delete_target(const DeleteTarget& target, const DeleteContext& context);

// Why a target must never be deleted or emptied (Italian, for the log and the UI), or empty if allowed.
// Refused: drive roots; Windows, System32, SysWOW64, WinSxS, Program Files and anything inside the
// last four; ProgramData, Users, profiles, AppData roots and personal folders; for whole folders,
// also any folder that contains one of these.
std::wstring protected_reason(const std::filesystem::path& path, TargetKind kind);
// Same, with the folders inside Program Files allowed (leftovers of an uninstalled program).
std::wstring protected_reason(const std::filesystem::path& path, TargetKind kind, bool inside_program_files_allowed);

// Case-insensitive: is `path` equal to `folder` or inside it? Both must be absolute.
bool path_within(const std::filesystem::path& path, const std::filesystem::path& folder);

// "thumbcache_*.db" style match, case-insensitive.
bool wildcard_match(std::wstring_view pattern, std::wstring_view name);

// Free bytes on the volume that holds `path`; 0 if unknown.
uint64_t volume_free_bytes(const std::filesystem::path& path);

// "C:" for "C:\Windows\Temp"; empty for other kinds of path.
std::wstring drive_of(const std::filesystem::path& path);

// Enables SeBackupPrivilege and SeRestorePrivilege on the process token for its lifetime and puts
// back the previous state afterwards. Needs administrator rights.
class BackupPrivileges {
public:
    BackupPrivileges();
    ~BackupPrivileges();
    BackupPrivileges(const BackupPrivileges&) = delete;
    BackupPrivileges& operator=(const BackupPrivileges&) = delete;
    bool ok() const { return ok_; }

private:
    bool ok_ = false;
    std::vector<unsigned char> previous_;
};

// Writes a file through a temporary file and a rename, so a crash never leaves it half written.
bool write_file_atomically(const std::filesystem::path& file, const std::string& bytes, std::wstring* error = nullptr);

// Whole file as bytes. Returns false if it cannot be read (the reason in *error).
bool read_file_bytes(const std::filesystem::path& file, std::string& bytes, std::wstring* error = nullptr);

} // namespace md
