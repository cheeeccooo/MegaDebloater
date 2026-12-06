#include "platform/fileops.h"

#include "platform/strings.h"

#include <windows.h>
#include <shlobj.h>

#include <wil/resource.h>

#include <algorithm>
#include <cwctype>
#include <format>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

namespace md {
namespace {

constexpr int kMaxDepth = 256;
constexpr uint64_t kProgressEvery = 256;

// Absolute path without the \\?\ prefix and without trailing separators; "C:" for a drive root.
std::wstring normalize(const std::filesystem::path& p)
{
    std::wstring s = p.wstring();
    if (s.starts_with(L"\\\\?\\UNC\\"))
        s = L"\\\\" + s.substr(8);
    else if (s.starts_with(L"\\\\?\\"))
        s = s.substr(4);
    std::replace(s.begin(), s.end(), L'/', L'\\');
    if (s.empty())
        return {};
    if (s.size() == 2 && s[1] == L':')
        return s;
    const DWORD needed = GetFullPathNameW(s.c_str(), 0, nullptr, nullptr);
    if (needed == 0)
        return {};
    std::wstring full(needed, L'\0');
    const DWORD n = GetFullPathNameW(s.c_str(), needed, full.data(), nullptr);
    if (n == 0 || n >= needed)
        return {};
    full.resize(n);
    while (full.size() > 2 && full.back() == L'\\')
        full.pop_back();
    return full;
}

// Both already normalized.
bool within(std::wstring_view path, std::wstring_view folder)
{
    if (folder.empty() || path.size() < folder.size())
        return false;
    if (CompareStringOrdinal(path.data(), static_cast<int>(folder.size()), folder.data(), static_cast<int>(folder.size()), TRUE) !=
        CSTR_EQUAL)
        return false;
    return path.size() == folder.size() || path[folder.size()] == L'\\';
}

bool same(std::wstring_view a, std::wstring_view b)
{
    return a.size() == b.size() && within(a, b);
}

std::wstring long_path(const std::wstring& normalized)
{
    if (normalized.starts_with(L"\\\\"))
        return L"\\\\?\\UNC\\" + normalized.substr(2);
    if (normalized.size() == 2 && normalized[1] == L':')
        return L"\\\\?\\" + normalized + L"\\";
    return L"\\\\?\\" + normalized;
}

std::wstring known_folder(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw)) && raw)
        out = normalize(raw);
    CoTaskMemFree(raw);
    return out;
}

struct ProtectedFolders {
    std::vector<std::wstring> inside;  // nothing inside these is ever touched
    std::vector<std::wstring> program_files;  // the part of `inside` a leftover may be in
    std::vector<std::wstring> exact;   // these folders themselves are never deleted nor emptied
    std::wstring users;                // C:\Users: its direct children are profiles
};

const ProtectedFolders& protected_folders()
{
    static const ProtectedFolders folders = [] {
        ProtectedFolders f;
        const std::wstring windows = known_folder(FOLDERID_Windows);
        for (const auto& s : { known_folder(FOLDERID_System), known_folder(FOLDERID_SystemX86),
                               windows.empty() ? std::wstring() : windows + L"\\WinSxS", known_folder(FOLDERID_ProgramFiles),
                               known_folder(FOLDERID_ProgramFilesX86) })
            if (!s.empty())
                f.inside.push_back(s);
        for (const KNOWNFOLDERID* id :
             { &FOLDERID_Windows, &FOLDERID_ProgramData, &FOLDERID_UserProfiles, &FOLDERID_Profile, &FOLDERID_RoamingAppData,
               &FOLDERID_LocalAppData, &FOLDERID_LocalAppDataLow, &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads,
               &FOLDERID_Pictures, &FOLDERID_Music, &FOLDERID_Videos, &FOLDERID_Public, &FOLDERID_PublicDesktop,
               &FOLDERID_ProgramFilesCommon, &FOLDERID_ProgramFilesCommonX86 }) {
            const std::wstring s = known_folder(*id);
            if (!s.empty())
                f.exact.push_back(s);
        }
        f.exact.insert(f.exact.end(), f.inside.begin(), f.inside.end());
        for (const auto& s : { known_folder(FOLDERID_ProgramFiles), known_folder(FOLDERID_ProgramFilesX86) })
            if (!s.empty())
                f.program_files.push_back(s);
        f.users = known_folder(FOLDERID_UserProfiles);
        return f;
    }();
    return folders;
}

std::wstring parent_of(const std::wstring& normalized)
{
    const size_t slash = normalized.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring() : normalized.substr(0, slash);
}

// Leftovers of an uninstalled program may sit inside Program Files (never Program Files itself).
bool inside_protected(const ProtectedFolders& f, const std::wstring& normalized, bool program_files_allowed)
{
    for (const auto& p : f.inside) {
        if (!within(normalized, p))
            continue;
        if (program_files_allowed && !same(normalized, p) &&
            std::any_of(f.program_files.begin(), f.program_files.end(), [&](const std::wstring& pf) { return same(pf, p); }))
            continue;
        return true;
    }
    return false;
}

bool is_protected_folder(const std::wstring& normalized, bool program_files_allowed = false)
{
    const ProtectedFolders& f = protected_folders();
    if (inside_protected(f, normalized, program_files_allowed))
        return true;
    for (const auto& p : f.exact)
        if (same(normalized, p))
            return true;
    return !f.users.empty() && same(parent_of(normalized), f.users);
}

int64_t now_filetime()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

int64_t to_int64(const FILETIME& ft)
{
    return (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

struct Entry {
    std::wstring name;
    DWORD attributes = 0;
    uint64_t size = 0;
    int64_t created = 0, written = 0;
};

// Lists an open folder through its handle (not by path, so the folder cannot be swapped meanwhile).
bool list_folder(HANDLE dir, std::vector<Entry>& out, DWORD& error)
{
    std::vector<uint64_t> buffer(64 * 1024 / sizeof(uint64_t)); // 8-byte aligned
    FILE_INFO_BY_HANDLE_CLASS cls = FileFullDirectoryRestartInfo;
    for (;;) {
        if (!GetFileInformationByHandleEx(dir, cls, buffer.data(), static_cast<DWORD>(buffer.size() * sizeof(uint64_t)))) {
            const DWORD e = GetLastError();
            if (e == ERROR_NO_MORE_FILES)
                return true;
            error = e;
            return false;
        }
        cls = FileFullDirectoryInfo;
        auto* p = reinterpret_cast<const unsigned char*>(buffer.data());
        for (;;) {
            const auto* info = reinterpret_cast<const FILE_FULL_DIR_INFO*>(p);
            std::wstring name(info->FileName, info->FileNameLength / sizeof(wchar_t));
            if (name != L"." && name != L"..") {
                Entry e;
                e.name = std::move(name);
                e.attributes = info->FileAttributes;
                e.size = static_cast<uint64_t>(info->EndOfFile.QuadPart);
                e.created = info->CreationTime.QuadPart;
                e.written = info->LastWriteTime.QuadPart;
                out.push_back(std::move(e));
            }
            if (info->NextEntryOffset == 0)
                break;
            p += info->NextEntryOffset;
        }
    }
}

// Opens a folder for listing without following reparse points. While the handle is open nobody can
// rename or delete the folder (no FILE_SHARE_DELETE). `link` is set when the entry is a reparse point.
wil::unique_hfile open_folder(const std::wstring& normalized, DWORD& error, bool& link, int64_t* created = nullptr)
{
    link = false;
    wil::unique_hfile h(CreateFileW(long_path(normalized).c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!h) {
        error = GetLastError();
        return h;
    }
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandleEx(h.get(), FileBasicInfo, &basic, sizeof(basic))) {
        error = GetLastError();
        return {};
    }
    if (basic.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        link = true;
        return {};
    }
    if (!(basic.FileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        error = ERROR_DIRECTORY;
        return {};
    }
    if (created)
        *created = basic.CreationTime.QuadPart;
    return h;
}

enum class Outcome { Deleted, Gone, InUse, Denied, NotEmpty, Failed };

// Deletes one entry (file, empty folder or link entry) only if nobody else has it open.
Outcome delete_entry(const std::wstring& normalized, bool directory, bool backup, DWORD& error)
{
    DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT;
    if (directory || backup)
        flags |= FILE_FLAG_BACKUP_SEMANTICS;
    wil::unique_hfile h(CreateFileW(long_path(normalized).c_str(), DELETE, 0, nullptr, OPEN_EXISTING, flags, nullptr));
    if (!h) {
        error = GetLastError();
        switch (error) {
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            return Outcome::InUse;
        case ERROR_ACCESS_DENIED:
            return Outcome::Denied;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return Outcome::Gone;
        default:
            return Outcome::Failed;
        }
    }
    FILE_DISPOSITION_INFO_EX info{ FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                                   FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE };
    if (SetFileInformationByHandle(h.get(), FileDispositionInfoEx, &info, sizeof(info)))
        return Outcome::Deleted;
    error = GetLastError();
    if (error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION) {
        // File systems without the extended call (FAT, exFAT).
        FILE_DISPOSITION_INFO classic{ TRUE };
        if (SetFileInformationByHandle(h.get(), FileDispositionInfo, &classic, sizeof(classic)))
            return Outcome::Deleted;
        error = GetLastError();
    }
    if (error == ERROR_DIR_NOT_EMPTY)
        return Outcome::NotEmpty;
    if (error == ERROR_ACCESS_DENIED)
        return Outcome::InUse; // e.g. the program file of a running process
    return Outcome::Failed;
}

class Walker {
public:
    Walker(const DeleteContext& ctx, int64_t min_age_seconds, bool really) : ctx_(ctx), really_(really)
    {
        if (min_age_seconds > 0)
            cutoff_ = now_filetime() - min_age_seconds * 10'000'000LL;
        for (const auto& e : ctx.excluded) {
            std::wstring n = normalize(e);
            if (!n.empty())
                excluded_.push_back(std::move(n));
        }
    }

    DeleteStats stats;

    bool is_excluded(const std::wstring& normalized) const
    {
        return std::any_of(excluded_.begin(), excluded_.end(), [&](const std::wstring& e) { return within(normalized, e); });
    }

    bool cancelled()
    {
        if (ctx_.cancel && ctx_.cancel->load())
            stats.cancelled = true;
        return stats.cancelled;
    }

    bool too_recent(int64_t created, int64_t written) const { return cutoff_ != 0 && std::max(created, written) > cutoff_; }

    void error(const std::wstring& path, DWORD code)
    {
        ++stats.errors;
        if (stats.error_samples.size() < DeleteStats::kMaxErrorSamples)
            stats.error_samples.push_back(path + L": " + win32_error_text(code));
    }

    // A folder or file that could not be opened.
    void open_failed(const std::wstring& path, DWORD code, uint64_t bytes)
    {
        switch (code) {
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            ++stats.in_use;
            stats.in_use_bytes += bytes;
            break;
        case ERROR_ACCESS_DENIED:
            ++stats.denied;
            stats.denied_bytes += bytes;
            break;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            break;
        default:
            error(path, code);
        }
    }

    void progress()
    {
        if (ctx_.on_progress && stats.files % kProgressEvery == 0)
            ctx_.on_progress(stats.files, stats.bytes);
    }

    // Returns true when the file is gone (or would be).
    bool file(const std::wstring& path, const Entry& e)
    {
        if (too_recent(e.created, e.written)) {
            ++stats.recent;
            stats.recent_bytes += e.size;
            return false;
        }
        if (!really_) {
            ++stats.files;
            stats.bytes += e.size;
            progress();
            return true;
        }
        DWORD code = 0;
        switch (delete_entry(path, false, ctx_.backup_semantics, code)) {
        case Outcome::Deleted:
            ++stats.files;
            stats.bytes += e.size;
            progress();
            return true;
        case Outcome::Gone:
            return true;
        case Outcome::InUse:
            ++stats.in_use;
            stats.in_use_bytes += e.size;
            return false;
        case Outcome::Denied:
            ++stats.denied;
            stats.denied_bytes += e.size;
            return false;
        default:
            error(path, code);
            return false;
        }
    }

    // An empty folder (its content is already gone). Returns true when it is gone (or would be).
    bool empty_folder(const std::wstring& path, int64_t created)
    {
        if (too_recent(created, 0))
            return false;
        if (!really_) {
            ++stats.folders;
            return true;
        }
        DWORD code = 0;
        switch (delete_entry(path, true, ctx_.backup_semantics, code)) {
        case Outcome::Deleted:
            ++stats.folders;
            return true;
        case Outcome::Gone:
            return true;
        case Outcome::NotEmpty: // something appeared meanwhile: leave it
        case Outcome::InUse:
            return false;
        case Outcome::Denied:
            ++stats.denied;
            return false;
        default:
            error(path, code);
            return false;
        }
    }

    // The junction or link entry itself (Windows.old only); never what it points to.
    bool link_entry(const std::wstring& path, bool directory)
    {
        ++stats.links;
        if (!ctx_.remove_link_entries)
            return false;
        if (!really_)
            return true;
        DWORD code = 0;
        const Outcome o = delete_entry(path, directory, ctx_.backup_semantics, code);
        if (o == Outcome::Deleted || o == Outcome::Gone)
            return true;
        if (o == Outcome::Failed)
            error(path, code);
        return false;
    }

    // Processes the content of an open, verified folder. Returns true if it is now empty (or would be).
    bool walk(const std::wstring& path, HANDLE dir, int depth, const std::wstring* pattern)
    {
        std::vector<Entry> entries;
        DWORD code = 0;
        if (!list_folder(dir, entries, code)) {
            open_failed(path, code, 0);
            return false;
        }
        bool empty = true;
        for (const Entry& e : entries) {
            if (cancelled())
                return false;
            const std::wstring full = path + L"\\" + e.name;
            const bool directory = (e.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (pattern && (directory || !wildcard_match(*pattern, e.name))) {
                empty = false;
                continue;
            }
            if (is_excluded(full)) {
                ++stats.excluded;
                empty = false;
                continue;
            }
            if (e.attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                if (!link_entry(full, directory))
                    empty = false;
                continue;
            }
            if (!directory) {
                if (!file(full, e))
                    empty = false;
                continue;
            }
            if (depth >= kMaxDepth || is_protected_folder(full, ctx_.allow_inside_program_files)) {
                error(full, ERROR_CANT_ACCESS_FILE);
                empty = false;
                continue;
            }
            bool link = false;
            wil::unique_hfile child = open_folder(full, code, link);
            if (link) {
                // Became a link after the listing: never followed.
                if (!link_entry(full, true))
                    empty = false;
                continue;
            }
            if (!child) {
                open_failed(full, code, 0);
                empty = false;
                continue;
            }
            const bool child_empty = walk(full, child.get(), depth + 1, nullptr);
            child.reset();
            if (!child_empty || stats.cancelled || !empty_folder(full, e.created))
                empty = false;
        }
        return empty;
    }

private:
    const DeleteContext& ctx_;
    bool really_;
    int64_t cutoff_ = 0;
    std::vector<std::wstring> excluded_;
};

DeleteStats run(const DeleteTarget& t, const DeleteContext& ctx, bool really)
{
    Walker w(ctx, t.min_age_seconds, really);
    const std::wstring reason = protected_reason(t.path, t.kind, ctx.allow_inside_program_files);
    if (!reason.empty()) {
        w.stats.refused = reason;
        return w.stats;
    }
    const std::wstring root = normalize(t.path);
    if (w.is_excluded(root)) {
        ++w.stats.excluded;
        return w.stats;
    }

    if (t.kind == TargetKind::File) {
        WIN32_FIND_DATAW fd{};
        wil::unique_hfind h(FindFirstFileExW(long_path(root).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0));
        if (!h) {
            w.open_failed(root, GetLastError(), 0);
            return w.stats;
        }
        const bool directory = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            w.link_entry(root, directory);
            return w.stats;
        }
        if (directory) {
            w.error(root, ERROR_DIRECTORY);
            return w.stats;
        }
        Entry e;
        e.name = fd.cFileName;
        e.attributes = fd.dwFileAttributes;
        e.size = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        e.created = to_int64(fd.ftCreationTime);
        e.written = to_int64(fd.ftLastWriteTime);
        w.file(root, e);
        return w.stats;
    }

    DWORD code = 0;
    bool link = false;
    int64_t created = 0;
    wil::unique_hfile h = open_folder(root, code, link, &created);
    if (link) {
        if (t.kind == TargetKind::Folder)
            w.link_entry(root, true);
        else
            ++w.stats.links;
        return w.stats;
    }
    if (!h) {
        w.open_failed(root, code, 0);
        return w.stats;
    }
    const bool empty = w.walk(root, h.get(), 0, t.kind == TargetKind::Matching ? &t.pattern : nullptr);
    h.reset();
    if (t.kind == TargetKind::Folder && empty && !w.stats.cancelled)
        w.empty_folder(root, created);
    return w.stats;
}

} // namespace

void DeleteStats::add(const DeleteStats& o)
{
    bytes += o.bytes;
    files += o.files;
    folders += o.folders;
    in_use += o.in_use;
    in_use_bytes += o.in_use_bytes;
    denied += o.denied;
    denied_bytes += o.denied_bytes;
    recent += o.recent;
    recent_bytes += o.recent_bytes;
    links += o.links;
    excluded += o.excluded;
    errors += o.errors;
    for (const auto& s : o.error_samples)
        if (error_samples.size() < kMaxErrorSamples)
            error_samples.push_back(s);
    cancelled = cancelled || o.cancelled;
    if (refused.empty())
        refused = o.refused;
}

DeleteStats measure_target(const DeleteTarget& target, const DeleteContext& context)
{
    return run(target, context, false);
}

DeleteStats delete_target(const DeleteTarget& target, const DeleteContext& context)
{
    return run(target, context, true);
}

std::wstring protected_reason(const std::filesystem::path& path, TargetKind kind)
{
    return protected_reason(path, kind, false);
}

std::wstring protected_reason(const std::filesystem::path& path, TargetKind kind, bool inside_program_files_allowed)
{
    if (!path.is_absolute())
        return L"il percorso non è completo";
    const std::wstring n = normalize(path);
    if (n.empty())
        return L"il percorso non è valido";
    if ((n.size() == 2 && n[1] == L':') || (n.starts_with(L"\\\\") && std::count(n.begin(), n.end(), L'\\') <= 3))
        return L"è la radice di un disco";
    const ProtectedFolders& f = protected_folders();
    for (const auto& p : f.inside)
        if (within(n, p) && inside_protected(f, n, inside_program_files_allowed))
            return L"è una cartella di sistema protetta (" + p + L")";
    for (const auto& p : f.exact)
        if (same(n, p))
            return L"è una cartella protetta";
    if (!f.users.empty() && same(parent_of(n), f.users))
        return L"è la cartella di un utente";
    if (kind == TargetKind::Folder || kind == TargetKind::Contents)
        for (const auto& p : f.exact)
            if (within(p, n))
                return L"contiene la cartella protetta " + p;
    return {};
}

bool path_within(const std::filesystem::path& path, const std::filesystem::path& folder)
{
    return within(normalize(path), normalize(folder));
}

bool wildcard_match(std::wstring_view pattern, std::wstring_view name)
{
    size_t p = 0, n = 0, star = std::wstring_view::npos, mark = 0;
    auto eq = [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); };
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == L'?' || (pattern[p] != L'*' && eq(pattern[p], name[n])))) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == L'*') {
            star = p++;
            mark = n;
        } else if (star != std::wstring_view::npos) {
            p = star + 1;
            n = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == L'*')
        ++p;
    return p == pattern.size();
}

uint64_t volume_free_bytes(const std::filesystem::path& path)
{
    wchar_t root[MAX_PATH] = {};
    if (!GetVolumePathNameW(path.c_str(), root, MAX_PATH))
        return 0;
    ULARGE_INTEGER free_total{};
    if (!GetDiskFreeSpaceExW(root, nullptr, nullptr, &free_total))
        return 0;
    return free_total.QuadPart;
}

std::wstring drive_of(const std::filesystem::path& path)
{
    const std::wstring s = normalize(path);
    if (s.size() >= 2 && s[1] == L':' && std::iswalpha(s[0]))
        return std::wstring(1, static_cast<wchar_t>(std::towupper(s[0]))) + L":";
    return {};
}

BackupPrivileges::BackupPrivileges()
{
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &raw))
        return;
    wil::unique_handle token(raw);
    std::vector<unsigned char> wanted(sizeof(TOKEN_PRIVILEGES) + sizeof(LUID_AND_ATTRIBUTES));
    auto* tp = reinterpret_cast<TOKEN_PRIVILEGES*>(wanted.data());
    tp->PrivilegeCount = 2;
    if (!LookupPrivilegeValueW(nullptr, SE_BACKUP_NAME, &tp->Privileges[0].Luid) ||
        !LookupPrivilegeValueW(nullptr, SE_RESTORE_NAME, &tp->Privileges[1].Luid))
        return;
    tp->Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    tp->Privileges[1].Attributes = SE_PRIVILEGE_ENABLED;
    previous_.resize(wanted.size());
    DWORD length = static_cast<DWORD>(previous_.size());
    if (!AdjustTokenPrivileges(token.get(), FALSE, tp, length, reinterpret_cast<TOKEN_PRIVILEGES*>(previous_.data()), &length)) {
        previous_.clear();
        return;
    }
    ok_ = GetLastError() == ERROR_SUCCESS; // ERROR_NOT_ALL_ASSIGNED without administrator rights
}

BackupPrivileges::~BackupPrivileges()
{
    if (previous_.empty())
        return;
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &raw))
        return;
    wil::unique_handle token(raw);
    AdjustTokenPrivileges(token.get(), FALSE, reinterpret_cast<TOKEN_PRIVILEGES*>(previous_.data()), 0, nullptr, nullptr);
}

bool write_file_atomically(const std::filesystem::path& file, const std::string& bytes, std::wstring* error)
{
    const std::filesystem::path tmp = file.wstring() + L".tmp";
    {
        wil::unique_hfile h(CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h) {
            if (error)
                *error = win32_error_text(GetLastError());
            return false;
        }
        DWORD written = 0;
        if (!WriteFile(h.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || written != bytes.size() ||
            !FlushFileBuffers(h.get())) {
            if (error)
                *error = win32_error_text(GetLastError());
            return false;
        }
    }
    if (!MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        if (error)
            *error = win32_error_text(GetLastError());
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool read_file_bytes(const std::filesystem::path& file, std::string& bytes, std::wstring* error)
{
    wil::unique_hfile h(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h) {
        if (error)
            *error = win32_error_text(GetLastError());
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h.get(), &size) || size.QuadPart > 256LL * 1024 * 1024) {
        if (error)
            *error = L"file troppo grande o illeggibile";
        return false;
    }
    bytes.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!bytes.empty() && (!ReadFile(h.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size())) {
        if (error)
            *error = win32_error_text(GetLastError());
        return false;
    }
    return true;
}

} // namespace md
