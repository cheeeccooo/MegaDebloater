#include "platform/fileops.h"
#include "platform/process.h"

#include <doctest/doctest.h>

#include <windows.h>
#include <shlobj.h>

#include <wil/resource.h>

#include <fstream>

using namespace md;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    fs::path path;
    TempFolder()
    {
        static int counter = 0;
        path = fs::temp_directory_path() / (L"md_fileops_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                                            std::to_wstring(GetTickCount64()) + L"_" + std::to_wstring(++counter));
        fs::create_directories(path);
    }
    ~TempFolder()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write(const fs::path& p, size_t size)
{
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << std::string(size, 'x');
}

// Sets creation and last write time `days` in the past.
void age(const fs::path& p, int days)
{
    wil::unique_hfile h(CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    REQUIRE(h);
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER t{ { now.dwLowDateTime, now.dwHighDateTime } };
    t.QuadPart -= static_cast<ULONGLONG>(days) * 24 * 3600 * 10'000'000ULL;
    const FILETIME old{ t.LowPart, t.HighPart };
    REQUIRE(SetFileTime(h.get(), &old, nullptr, &old));
}

// A real junction, made the way users make them.
bool make_junction(const fs::path& link, const fs::path& target)
{
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    const ProcessResult r = run_hidden(fs::path(sys) / L"cmd.exe",
                                       L"/d /c mklink /J \"" + link.wstring() + L"\" \"" + target.wstring() + L"\"");
    return r.started && r.exit_code == 0;
}

bool present(const fs::path& p)
{
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring known(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)))
        s = raw;
    CoTaskMemFree(raw);
    return s;
}

} // namespace

TEST_CASE("emptying a folder removes files and subfolders, keeps the folder, and matches the measure")
{
    TempFolder tmp;
    const fs::path root = tmp.path / L"cache";
    write(root / L"a.bin", 1000);
    write(root / L"sub" / L"b.bin", 2000);
    write(root / L"sub" / L"deeper" / L"c.bin", 3000);

    const DeleteTarget t{ root, TargetKind::Contents };
    const DeleteStats m = measure_target(t, {});
    CHECK(m.bytes == 6000);
    CHECK(m.files == 3);
    CHECK(m.folders == 2);
    CHECK(present(root / L"a.bin")); // measuring changes nothing

    const DeleteStats d = delete_target(t, {});
    CHECK(d.bytes == m.bytes);
    CHECK(d.files == m.files);
    CHECK(d.folders == m.folders);
    CHECK(d.errors == 0);
    CHECK(present(root));
    CHECK(fs::is_empty(root));
}

TEST_CASE("junctions are never followed")
{
    TempFolder tmp;
    const fs::path root = tmp.path / L"cache";
    const fs::path outside = tmp.path / L"outside";
    write(root / L"a.bin", 10);
    write(outside / L"keep.txt", 20);
    REQUIRE(make_junction(root / L"link", outside));

    const DeleteStats m = measure_target({ root, TargetKind::Contents }, {});
    CHECK(m.bytes == 10);
    CHECK(m.links == 1);

    const DeleteStats d = delete_target({ root, TargetKind::Contents }, {});
    CHECK(d.files == 1);
    CHECK(d.links == 1);
    CHECK(present(outside / L"keep.txt"));  // the target is untouched
    CHECK(present(root / L"link"));         // and the link itself stays too
    CHECK_FALSE(present(root / L"a.bin"));

    // A target that is itself a junction is not followed either.
    const DeleteStats via = delete_target({ root / L"link", TargetKind::Contents }, {});
    CHECK(via.links == 1);
    CHECK(via.files == 0);
    CHECK(present(outside / L"keep.txt"));
}

TEST_CASE("Windows.old mode removes the link entries but not what they point to")
{
    TempFolder tmp;
    const fs::path root = tmp.path / L"old";
    const fs::path outside = tmp.path / L"outside";
    write(root / L"x" / L"a.bin", 10);
    write(outside / L"keep.txt", 20);
    REQUIRE(make_junction(root / L"x" / L"link", outside));

    DeleteContext ctx;
    ctx.remove_link_entries = true;
    const DeleteStats d = delete_target({ root, TargetKind::Folder }, ctx);
    CHECK(d.links == 1);
    CHECK(d.errors == 0);
    CHECK_FALSE(present(root));
    CHECK(present(outside / L"keep.txt"));
}

TEST_CASE("files in use are skipped and counted, the rest goes")
{
    TempFolder tmp;
    const fs::path root = tmp.path / L"temp";
    write(root / L"busy.log", 500);
    write(root / L"free.log", 700);
    // Another program holding the file open (without allowing deletion).
    wil::unique_hfile busy(CreateFileW((root / L"busy.log").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    REQUIRE(busy);

    const DeleteStats d = delete_target({ root, TargetKind::Contents }, {});
    CHECK(d.files == 1);
    CHECK(d.bytes == 700);
    CHECK(d.in_use == 1);
    CHECK(d.in_use_bytes == 500);
    CHECK(d.errors == 0);
    CHECK(present(root / L"busy.log"));
    CHECK_FALSE(present(root / L"free.log"));

    // Even a program that allows deletion keeps its file: "in use" means any open handle.
    busy.reset();
    wil::unique_hfile shared(CreateFileW((root / L"busy.log").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                         OPEN_EXISTING, 0, nullptr));
    REQUIRE(shared);
    const DeleteStats again = delete_target({ root, TargetKind::Contents }, {});
    CHECK(again.in_use == 1);
    CHECK(present(root / L"busy.log"));
}

TEST_CASE("recent files are kept when a minimum age is set")
{
    TempFolder tmp;
    const fs::path root = tmp.path / L"temp";
    write(root / L"new.tmp", 100);
    write(root / L"old.tmp", 200);
    write(root / L"olddir" / L"old2.tmp", 300);
    age(root / L"old.tmp", 3);
    age(root / L"olddir" / L"old2.tmp", 3);
    age(root / L"olddir", 3);

    const DeleteTarget t{ root, TargetKind::Contents, {}, 24 * 3600 };
    const DeleteStats m = measure_target(t, {});
    CHECK(m.bytes == 500);
    CHECK(m.recent == 1);
    CHECK(m.recent_bytes == 100);

    const DeleteStats d = delete_target(t, {});
    CHECK(d.bytes == 500);
    CHECK(present(root / L"new.tmp"));
    CHECK_FALSE(present(root / L"old.tmp"));
    CHECK_FALSE(present(root / L"olddir"));
}

TEST_CASE("excluded paths are not touched, nor anything inside them")
{
    TempFolder tmp;
    const fs::path root = tmp.path / L"cache";
    write(root / L"a.bin", 10);
    write(root / L"Progetto" / L"src" / L"main.cpp", 20);
    write(root / L"keep.me", 30);

    DeleteContext ctx;
    ctx.excluded = { root / L"PROGETTO", root / L"keep.me" }; // case does not matter
    const DeleteStats d = delete_target({ root, TargetKind::Contents }, ctx);
    CHECK(d.files == 1);
    CHECK(d.excluded == 2);
    CHECK(present(root / L"Progetto" / L"src" / L"main.cpp"));
    CHECK(present(root / L"keep.me"));

    // An excluded target is skipped as a whole.
    ctx.excluded = { tmp.path };
    const DeleteStats whole = delete_target({ root, TargetKind::Folder }, ctx);
    CHECK(whole.excluded == 1);
    CHECK(present(root));
}

TEST_CASE("whole folder, matching files and single file targets")
{
    TempFolder tmp;
    write(tmp.path / L"AMD" / L"setup" / L"driver.exe", 100);
    const DeleteStats folder = delete_target({ tmp.path / L"AMD", TargetKind::Folder }, {});
    CHECK(folder.files == 1);
    CHECK(folder.folders == 2);
    CHECK_FALSE(present(tmp.path / L"AMD"));

    const fs::path explorer = tmp.path / L"Explorer";
    write(explorer / L"thumbcache_256.db", 10);
    write(explorer / L"thumbcache_idx.db", 20);
    write(explorer / L"iconcache_16.db", 40);
    write(explorer / L"sub" / L"thumbcache_9.db", 80);
    const DeleteStats match = delete_target({ explorer, TargetKind::Matching, L"thumbcache_*.db" }, {});
    CHECK(match.bytes == 30);
    CHECK(present(explorer / L"iconcache_16.db"));
    CHECK(present(explorer / L"sub" / L"thumbcache_9.db")); // only the top level

    write(tmp.path / L"MEMORY.DMP", 50);
    const DeleteStats file = delete_target({ tmp.path / L"MEMORY.DMP", TargetKind::File }, {});
    CHECK(file.bytes == 50);
    CHECK_FALSE(present(tmp.path / L"MEMORY.DMP"));

    // Missing targets are simply empty.
    const DeleteStats none = delete_target({ tmp.path / L"missing", TargetKind::Contents }, {});
    CHECK(none.files == 0);
    CHECK(none.errors == 0);
}

TEST_CASE("read-only files are deleted too")
{
    TempFolder tmp;
    write(tmp.path / L"c" / L"ro.bin", 10);
    SetFileAttributesW((tmp.path / L"c" / L"ro.bin").c_str(), FILE_ATTRIBUTE_READONLY);
    const DeleteStats d = delete_target({ tmp.path / L"c", TargetKind::Contents }, {});
    CHECK(d.files == 1);
    CHECK_FALSE(present(tmp.path / L"c" / L"ro.bin"));
}

TEST_CASE("protected folders are refused")
{
    const std::wstring windows = known(FOLDERID_Windows);
    const std::wstring system = known(FOLDERID_System);
    const std::wstring local = known(FOLDERID_LocalAppData);
    const std::wstring profile = known(FOLDERID_Profile);
    const std::wstring program_files = known(FOLDERID_ProgramFiles);
    const std::wstring users = known(FOLDERID_UserProfiles);
    const std::wstring drive = windows.substr(0, 3);

    CHECK_FALSE(protected_reason(drive, TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(windows, TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(windows + L"\\", TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(system, TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(system + L"\\drivers\\etc", TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(system + L"\\..\\System32\\config", TargetKind::Folder).empty());
    CHECK_FALSE(protected_reason(windows + L"\\WinSxS\\Temp", TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(program_files + L"\\Something", TargetKind::Folder).empty());
    CHECK_FALSE(protected_reason(profile, TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(users + L"\\SomeoneElse", TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(local, TargetKind::Contents).empty());
    CHECK_FALSE(protected_reason(fs::path(profile).parent_path(), TargetKind::Folder).empty());
    CHECK_FALSE(protected_reason(L"relative\\path", TargetKind::Contents).empty());
    // A whole folder that contains a protected one.
    CHECK_FALSE(protected_reason(fs::path(local).parent_path(), TargetKind::Folder).empty());

    CHECK(protected_reason(windows + L"\\Temp", TargetKind::Contents).empty());
    CHECK(protected_reason(windows + L"\\SoftwareDistribution\\Download", TargetKind::Contents).empty());
    CHECK(protected_reason(local + L"\\Temp", TargetKind::Contents).empty());
    CHECK(protected_reason(drive + L"Windows.old", TargetKind::Folder).empty());
    CHECK(protected_reason(drive + L"AMD", TargetKind::Folder).empty());

    // Nothing happens to a refused target.
    const DeleteStats d = delete_target({ system, TargetKind::Contents }, {});
    CHECK_FALSE(d.refused.empty());
    CHECK(d.files == 0);
}

TEST_CASE("path and name matching")
{
    CHECK(path_within(L"C:\\Users\\X\\Progetto\\src", L"c:\\users\\x\\progetto"));
    CHECK(path_within(L"C:\\Users\\X\\Progetto", L"C:\\Users\\X\\Progetto\\"));
    CHECK_FALSE(path_within(L"C:\\Users\\X\\Progetto2", L"C:\\Users\\X\\Progetto"));
    CHECK_FALSE(path_within(L"C:\\Users", L"C:\\Users\\X"));
    CHECK(path_within(L"D:\\data", L"D:\\"));

    CHECK(wildcard_match(L"thumbcache_*.db", L"thumbcache_256.db"));
    CHECK(wildcard_match(L"thumbcache_*.db", L"THUMBCACHE_IDX.DB"));
    CHECK_FALSE(wildcard_match(L"thumbcache_*.db", L"iconcache_16.db"));
    CHECK_FALSE(wildcard_match(L"thumbcache_*.db", L"thumbcache_256.db.bak"));
    CHECK(wildcard_match(L"a?c", L"abc"));
    CHECK(wildcard_match(L"*", L"anything"));

    CHECK(drive_of(L"c:\\Windows\\Temp") == L"C:");
    CHECK(drive_of(L"\\\\server\\share\\x").empty());
}

TEST_CASE("atomic write and read back")
{
    TempFolder tmp;
    const fs::path f = tmp.path / L"settings.json";
    REQUIRE(write_file_atomically(f, "{\"a\":1}"));
    REQUIRE(write_file_atomically(f, "{\"a\":2}"));
    std::string bytes;
    REQUIRE(read_file_bytes(f, bytes));
    CHECK(bytes == "{\"a\":2}");
    CHECK_FALSE(present(tmp.path / L"settings.json.tmp"));
}

TEST_CASE("fileops: leftovers inside Program Files, never Program Files itself")
{
    const wchar_t* pf = _wgetenv(L"ProgramFiles");
    REQUIRE(pf != nullptr);
    const std::filesystem::path root(pf);
    CHECK_FALSE(protected_reason(root / L"Programma", TargetKind::Folder).empty());
    CHECK(protected_reason(root / L"Programma", TargetKind::Folder, true).empty());
    CHECK(protected_reason(root / L"Editore" / L"Programma", TargetKind::Folder, true).empty());
    CHECK_FALSE(protected_reason(root, TargetKind::Folder, true).empty());
    CHECK_FALSE(protected_reason(root / L"Common Files", TargetKind::Folder, true).empty());
    const wchar_t* windir = _wgetenv(L"windir");
    REQUIRE(windir != nullptr);
    CHECK_FALSE(protected_reason(std::filesystem::path(windir) / L"System32" / L"x", TargetKind::Folder, true).empty());
}
