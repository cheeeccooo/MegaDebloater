#pragma once

// Reads the installed programs and removes one (plan, 5.4). Reading is read-only; removal only
// after the user's confirmation, through the program's own uninstaller or the package manager.

#include "core/programs.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace md {

struct ProgramList {
    std::vector<Program> programs;
    std::wstring error;  // a source that could not be read (the others are still listed)
};

// Uninstall keys (HKLM 64 and 32 bit, HKCU) and the user's Store packages. Sizes: EstimatedSize, or
// the install folder measured when it is missing (`measure`: slow, for the worker thread).
// Must run on a thread where COM can be initialised as multi-threaded.
ProgramList read_installed_programs(bool measure, const std::atomic<bool>* cancel = nullptr);

// Whether the program is still there (its Uninstall key, or its package for the user).
bool program_still_installed(const Program& p);

struct UninstallOutcome {
    bool ok = false;               // gone
    bool still_installed = false;  // the uninstaller ended but the program is still there
    std::wstring error;
};

// Desktop: runs the program's own uninstaller, visible, and waits until it and the processes it
// starts have ended. Store: removes the package for every user of the PC and deprovisions it, so
// it is not installed again for new accounts. Then checks that it is gone.
UninstallOutcome uninstall_program(const Program& p, const std::function<void(const std::wstring&)>& progress);

// Read-only, after a desktop program was uninstalled: what it left behind, for every user of the
// PC. Its install folder; folders with its exact name (also under its publisher's folder) in
// Program Files, ProgramData and the AppData of every profile; registry keys with its exact name
// under SOFTWARE of the machine and of the loaded user hives. Nothing that holds another installed
// program, nothing protected. Folder sizes are measured.
std::vector<Leftover> find_leftovers(const Program& removed, const std::vector<Program>& installed);

struct LeftoverOutcome {
    int folders = 0, keys = 0;  // removed
    uint64_t bytes = 0;
    uint64_t skipped_files = 0;          // in use or protected: left
    std::vector<std::wstring> problems;  // Italian, one per leftover not (fully) removed
    std::filesystem::path restore_file;  // the registry keys as they were, for regedit
    std::wstring file_error;             // keys are not deleted without it
};

// Deletes the folders (files in use are skipped, links are not followed) and the registry keys,
// which are first exported to a restore file in `restore_dir`.
LeftoverOutcome remove_leftovers(const std::vector<Leftover>& leftovers, const std::filesystem::path& restore_dir, const std::wstring& title);

} // namespace md
