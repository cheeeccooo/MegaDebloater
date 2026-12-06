#include "core/space_tree.h"

#include <doctest/doctest.h>

#include <algorithm>

using namespace md;

namespace {

SpaceNode folder(const std::wstring& name, uint64_t bytes)
{
    SpaceNode n;
    n.name = name;
    n.path = L"C:\\" + name;
    n.bytes = bytes;
    n.files = 1;
    return n;
}

} // namespace

TEST_CASE("space tree: small entries are merged, the loose files stay")
{
    SpaceNode root = folder(L"root", 0);
    for (int i = 0; i < 50; ++i)
        root.children.push_back(folder(L"f" + std::to_wstring(i), 1000 - i));
    SpaceNode loose;
    loose.kind = SpaceNode::Kind::Files;
    loose.name = L"file";
    loose.bytes = 1;
    root.children.push_back(loose);
    for (const auto& c : root.children)
        root.bytes += c.bytes;
    prune_children(root, 10, 0.0);
    // 10 folders, the loose files, one «altri 40 elementi».
    REQUIRE(root.children.size() == 12);
    // Sorted by size: the merged entry (40 folders) comes first, then the largest folder.
    const auto first_folder = std::find_if(root.children.begin(), root.children.end(), [](const SpaceNode& n) { return n.kind == SpaceNode::Kind::Folder; });
    REQUIRE(first_folder != root.children.end());
    CHECK(first_folder->name == L"f0");
    CHECK(root.children[0].kind == SpaceNode::Kind::Others);
    const auto others = std::find_if(root.children.begin(), root.children.end(), [](const SpaceNode& n) { return n.kind == SpaceNode::Kind::Others; });
    REQUIRE(others != root.children.end());
    CHECK(others->merged == 40);
    CHECK(others->name == L"altri 40 elementi");
    CHECK(std::any_of(root.children.begin(), root.children.end(), [](const SpaceNode& n) { return n.kind == SpaceNode::Kind::Files; }));
    uint64_t sum = 0;
    for (const auto& c : root.children)
        sum += c.bytes;
    CHECK(sum == root.bytes);  // nothing lost
}

TEST_CASE("space tree: the largest folder follows the big ones down")
{
    SpaceNode root = folder(L"C:", 100);
    SpaceNode users = folder(L"Users", 80);
    SpaceNode me = folder(L"FC", 70);
    me.children.push_back(folder(L"Desktop", 30));
    me.children.push_back(folder(L"Videos", 25));
    users.children.push_back(me);
    root.children.push_back(users);
    root.children.push_back(folder(L"Windows", 20));
    // Users (80%) -> FC (87%) -> no child above 60%: FC.
    CHECK(largest_folder(root)->name == L"FC");
    SpaceNode flat = folder(L"D:", 100);
    flat.children.push_back(folder(L"A", 50));
    flat.children.push_back(folder(L"B", 50));
    CHECK(largest_folder(flat) == &flat);
}
