#pragma once

#include "core/snapshot.h"

#include <atomic>
#include <filesystem>
#include <functional>

namespace md {

struct FolderSize {
    uint64_t bytes = 0;
    uint64_t files = 0;
    uint64_t skipped = 0;  // entries that could not be read (access denied, in use)
};

// Recursive size of a folder with FindFirstFileExW + FIND_FIRST_EX_LARGE_FETCH.
// Never follows junctions or symbolic links (plan, 4 and 7.5). Stops early if `cancel` becomes true.
FolderSize folder_size(const std::filesystem::path& folder, const std::atomic<bool>* cancel = nullptr);

// Splits the used space of a volume into the categories of SpaceBreakdown.
// System volume: profiles (AppData apart), ProgramData, other root folders and reserved files are measured;
// "Windows e programmi" is what remains, so hard links in WinSxS are not counted twice.
// Other volumes: everything readable counts as personal files.
SpaceBreakdown measure_volume(const VolumeInfo& volume, const std::atomic<bool>* cancel = nullptr);

} // namespace md
