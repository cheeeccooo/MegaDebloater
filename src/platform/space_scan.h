#pragma once

// Reads the folder tree of a drive for the Spazio page. Read-only; junctions and symbolic links
// are never followed (plan, 7.5); folders that cannot be read are counted, not opened.

#include "core/space_tree.h"

#include <atomic>
#include <functional>
#include <string>

namespace md {

struct SpaceScan {
    SpaceNode root;
    uint64_t folders = 0;
    bool cancelled = false;
};

// `progress` is called every few thousand files with the files and bytes counted so far.
SpaceScan scan_space(const std::wstring& root_path, const std::atomic<bool>* cancel,
                     const std::function<void(uint64_t files, uint64_t bytes)>& progress);

} // namespace md
