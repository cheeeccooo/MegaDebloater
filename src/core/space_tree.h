#pragma once

// Spazio (plan, 5.3): the folders of a drive as a tree, largest first. Read-only: nothing is
// deleted from this page. Pure helpers here; the scan is in platform/space_scan.h.

#include <cstdint>
#include <string>
#include <vector>

namespace md {

struct SpaceNode {
    enum class Kind { Folder, Files, Others };
    Kind kind = Kind::Folder;  // Files: the files directly in the parent; Others: small entries merged
    std::wstring name;
    std::wstring path;  // folders only
    uint64_t bytes = 0;
    uint64_t files = 0;    // all the files below
    uint64_t skipped = 0;  // folders that could not be read
    uint64_t merged = 0;   // Others: how many entries
    std::vector<SpaceNode> children;  // largest first
};

// Sorts the children by size and keeps the largest `keep` of them and those above `min_fraction`
// of the node; the rest becomes one «altri N elementi» entry. Only this level.
void prune_children(SpaceNode& node, size_t keep, double min_fraction);

// The folder that best answers «where is the space?»: from the root, the largest child folder as
// long as it holds most of its parent (at least 60%); the last one reached. The root itself when
// no child is large enough.
const SpaceNode* largest_folder(const SpaceNode& root);

} // namespace md
