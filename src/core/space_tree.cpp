#include "core/space_tree.h"

#include <algorithm>

namespace md {

void prune_children(SpaceNode& node, size_t keep, double min_fraction)
{
    auto& c = node.children;
    std::stable_sort(c.begin(), c.end(), [](const SpaceNode& a, const SpaceNode& b) { return a.bytes > b.bytes; });
    const uint64_t threshold = static_cast<uint64_t>(static_cast<double>(node.bytes) * min_fraction);
    size_t cut = c.size();
    for (size_t i = 0; i < c.size(); ++i) {
        // An existing «Others» entry and the loose files always stay.
        if (c[i].kind != SpaceNode::Kind::Folder)
            continue;
        if (i >= keep || c[i].bytes < threshold) {
            cut = i;
            break;
        }
    }
    if (cut >= c.size())
        return;
    SpaceNode others;
    others.kind = SpaceNode::Kind::Others;
    std::vector<SpaceNode> kept;
    for (size_t i = 0; i < c.size(); ++i) {
        if (i < cut || c[i].kind == SpaceNode::Kind::Files) {
            kept.push_back(std::move(c[i]));
            continue;
        }
        others.bytes += c[i].bytes;
        others.files += c[i].files;
        others.skipped += c[i].skipped;
        others.merged += c[i].kind == SpaceNode::Kind::Others ? c[i].merged : 1;
    }
    others.name = L"altri " + std::to_wstring(others.merged) + (others.merged == 1 ? L" elemento" : L" elementi");
    kept.push_back(std::move(others));
    std::stable_sort(kept.begin(), kept.end(), [](const SpaceNode& a, const SpaceNode& b) { return a.bytes > b.bytes; });
    c = std::move(kept);
}

const SpaceNode* largest_folder(const SpaceNode& root)
{
    const SpaceNode* at = &root;
    for (;;) {
        const SpaceNode* best = nullptr;
        for (const auto& ch : at->children)
            if (ch.kind == SpaceNode::Kind::Folder && (!best || ch.bytes > best->bytes))
                best = &ch;
        if (!best || at->bytes == 0 || static_cast<double>(best->bytes) < 0.6 * static_cast<double>(at->bytes))
            return at;
        at = best;
    }
}

} // namespace md
