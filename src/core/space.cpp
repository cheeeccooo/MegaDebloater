#include "core/space.h"

#include <windows.h>

#include <wil/resource.h>

#include <cwctype>
#include <vector>

namespace md {
namespace {

constexpr DWORD kCloudOnly = FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE;

// IO_REPARSE_TAG_CLOUD and its variants IO_REPARSE_TAG_CLOUD_1..F (0x9000x01A).
bool is_cloud_tag(DWORD tag)
{
    return (tag & 0xFFFF0FFFu) == IO_REPARSE_TAG_CLOUD;
}

bool is_dot(const wchar_t* name)
{
    return name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'));
}

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

uint64_t file_size(const WIN32_FIND_DATAW& fd)
{
    return (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
}

// Size of a single file in the root (pagefile.sys and friends are locked but listable).
uint64_t root_file_size(const std::filesystem::path& root, const wchar_t* name)
{
    WIN32_FIND_DATAW fd{};
    wil::unique_hfind h(FindFirstFileExW((root / name).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0));
    return h ? file_size(fd) : 0;
}

} // namespace

FolderSize folder_size(const std::filesystem::path& folder, const std::atomic<bool>* cancel)
{
    FolderSize total;
    std::vector<std::wstring> stack{ folder.wstring() };
    while (!stack.empty()) {
        if (cancel && cancel->load())
            break;
        const std::wstring dir = std::move(stack.back());
        stack.pop_back();
        WIN32_FIND_DATAW fd{};
        wil::unique_hfind h(FindFirstFileExW((L"\\\\?\\" + dir + L"\\*").c_str(), FindExInfoBasic, &fd,
                                             FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH));
        if (!h) {
            ++total.skipped;
            continue;
        }
        do {
            if (is_dot(fd.cFileName))
                continue;
            const bool reparse = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                // Junctions and symbolic links are never followed; OneDrive folders (cloud reparse
                // tag) are ordinary folders with files on this disk, so they are.
                if (!reparse || is_cloud_tag(fd.dwReserved0))
                    stack.push_back(dir + L"\\" + fd.cFileName);
            } else if (!(fd.dwFileAttributes & kCloudOnly)) {
                // Cloud-only files report their full size but take no space here.
                total.bytes += file_size(fd);
                ++total.files;
            }
        } while (FindNextFileW(h.get(), &fd));
    }
    return total;
}

SpaceBreakdown measure_volume(const VolumeInfo& v, const std::atomic<bool>* cancel)
{
    SpaceBreakdown b;
    const std::filesystem::path root = v.letter + L"\\";
    const uint64_t used = v.size > v.free ? v.size - v.free : 0;

    if (!v.system) {
        // Whole volume = personal files, except the system folders every NTFS volume has.
        WIN32_FIND_DATAW fd{};
        wil::unique_hfind h(FindFirstFileExW((root.wstring() + L"*").c_str(), FindExInfoBasic, &fd,
                                             FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH));
        if (h) {
            do {
                if (is_dot(fd.cFileName) || ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !is_cloud_tag(fd.dwReserved0)))
                    continue;
                const std::wstring name = lower(fd.cFileName);
                if (name == L"system volume information" || name == L"$recycle.bin")
                    continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    const FolderSize s = folder_size(root / fd.cFileName, cancel);
                    b.personal += s.bytes;
                    b.skipped_files += s.skipped;
                } else {
                    b.personal += file_size(fd);
                }
            } while (FindNextFileW(h.get(), &fd));
        }
        b.personal = std::min(b.personal, used);
        b.other = used - b.personal; // file system metadata, recycle bin, shadow copies
        b.scanned = !(cancel && cancel->load());
        return b;
    }

    // Reserved by Windows: paging, hibernation, swap file.
    for (const wchar_t* f : { L"pagefile.sys", L"hiberfil.sys", L"swapfile.sys" })
        b.reserved += root_file_size(root, f);

    // Profiles: personal files, with AppData counted as program data.
    const std::filesystem::path users = root / L"Users";
    WIN32_FIND_DATAW fd{};
    wil::unique_hfind hu(FindFirstFileExW((users.wstring() + L"\\*").c_str(), FindExInfoBasic, &fd,
                                          FindExSearchNameMatch, nullptr, 0));
    if (hu) {
        do {
            if (is_dot(fd.cFileName) || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                continue;
            const std::filesystem::path profile = users / fd.cFileName;
            WIN32_FIND_DATAW pd{};
            wil::unique_hfind hp(FindFirstFileExW((profile.wstring() + L"\\*").c_str(), FindExInfoBasic, &pd,
                                                  FindExSearchNameMatch, nullptr, 0));
            if (!hp) {
                ++b.skipped_files;
                continue;
            }
            do {
                if (is_dot(pd.cFileName) || ((pd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !is_cloud_tag(pd.dwReserved0)))
                    continue;
                if (pd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    const FolderSize s = folder_size(profile / pd.cFileName, cancel);
                    b.skipped_files += s.skipped;
                    if (lower(pd.cFileName) == L"appdata")
                        b.program_data += s.bytes;
                    else
                        b.personal += s.bytes;
                } else {
                    b.personal += file_size(pd); // NTUSER.DAT and friends are small
                }
            } while (FindNextFileW(hp.get(), &pd));
        } while (FindNextFileW(hu.get(), &fd));
    }

    // ProgramData and the other root folders.
    WIN32_FIND_DATAW rd{};
    wil::unique_hfind hr(FindFirstFileExW((root.wstring() + L"*").c_str(), FindExInfoBasic, &rd,
                                          FindExSearchNameMatch, nullptr, 0));
    if (hr) {
        do {
            if (is_dot(rd.cFileName) || !(rd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                (rd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                continue;
            const std::wstring name = lower(rd.cFileName);
            if (name == L"windows" || name == L"program files" || name == L"program files (x86)" || name == L"users" ||
                name == L"system volume information" || name == L"$recycle.bin" || name == L"recovery" ||
                name == L"$winreagent" || name == L"$windows.~bt" || name == L"$windows.~ws")
                continue;
            const FolderSize s = folder_size(root / rd.cFileName, cancel);
            b.skipped_files += s.skipped;
            if (name == L"programdata")
                b.program_data += s.bytes;
            else
                b.other += s.bytes;
        } while (FindNextFileW(hr.get(), &rd));
    }

    // Everything else in use is Windows and programs (Windows, Program Files, restore points, metadata).
    const uint64_t measured = b.personal + b.program_data + b.other + b.reserved;
    if (measured > used) {
        // Should not happen; keep the bar consistent anyway.
        const double k = static_cast<double>(used) / static_cast<double>(measured);
        b.personal = static_cast<uint64_t>(b.personal * k);
        b.program_data = static_cast<uint64_t>(b.program_data * k);
        b.other = static_cast<uint64_t>(b.other * k);
        b.reserved = static_cast<uint64_t>(b.reserved * k);
    }
    b.windows_programs = used - (b.personal + b.program_data + b.other + b.reserved);
    b.scanned = !(cancel && cancel->load());
    return b;
}

} // namespace md
