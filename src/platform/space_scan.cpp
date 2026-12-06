#include "platform/space_scan.h"

#include <windows.h>

namespace md {
namespace {

constexpr size_t kKeep = 40;            // children kept per folder
constexpr double kMinFraction = 0.002;  // smaller than 0.2% of the folder: merged
constexpr int kMaxDepth = 64;

struct Scanner {
    const std::atomic<bool>* cancel;
    const std::function<void(uint64_t, uint64_t)>& progress;
    uint64_t files = 0, bytes = 0, folders = 0, next_report = 5000;

    // \\?\ for long paths.
    static std::wstring long_path(const std::wstring& p) { return p.rfind(L"\\\\?\\", 0) == 0 ? p : L"\\\\?\\" + p; }

    void scan(SpaceNode& node, int depth)
    {
        ++folders;
        if (depth > kMaxDepth)
            return;
        std::wstring base = node.path;
        if (!base.empty() && base.back() != L'\\')
            base += L'\\';
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW(long_path(base + L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) {
            ++node.skipped;
            return;
        }
        SpaceNode loose;
        loose.kind = SpaceNode::Kind::Files;
        do {
            if (cancel && cancel->load())
                break;
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..")
                continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                continue;  // junctions, symbolic links, cloud placeholders' links: not followed
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                SpaceNode child;
                child.name = name;
                child.path = base + name;
                scan(child, depth + 1);
                node.bytes += child.bytes;
                node.files += child.files;
                node.skipped += child.skipped;
                node.children.push_back(std::move(child));
            } else {
                const uint64_t size = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                loose.bytes += size;
                ++loose.files;
                ++files;
                bytes += size;
                if (files >= next_report) {
                    next_report = files + 5000;
                    progress(files, bytes);
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (loose.files > 0) {
            loose.name = loose.files == 1 ? L"1 file in questa cartella" : std::to_wstring(loose.files) + L" file in questa cartella";
            node.bytes += loose.bytes;
            node.files += loose.files;
            node.children.push_back(std::move(loose));
        }
        prune_children(node, kKeep, kMinFraction);
    }
};

} // namespace

SpaceScan scan_space(const std::wstring& root_path, const std::atomic<bool>* cancel,
                     const std::function<void(uint64_t files, uint64_t bytes)>& progress)
{
    SpaceScan s;
    s.root.name = root_path;
    s.root.path = root_path;
    Scanner sc{ cancel, progress };
    sc.scan(s.root, 0);
    s.folders = sc.folders;
    s.cancelled = cancel && cancel->load();
    return s;
}

} // namespace md
