#include "core/cleanup.h"
#include "core/history.h"
#include "core/settings.h"

#include <doctest/doctest.h>

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <fstream>

using namespace md;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    fs::path path;
    TempFolder()
    {
        static int counter = 0;
        path = fs::temp_directory_path() / (L"md_cleanup_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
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

void write_text(const fs::path& p, const std::string& text)
{
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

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

// A fake PC: every base folder of CleanupPaths lives under one temporary folder.
struct FakePc {
    TempFolder tmp;
    CleanupPaths paths;
    FakePc()
    {
        const fs::path r = tmp.path;
        paths.user_temp = r / L"Users\\me\\AppData\\Local\\Temp";
        paths.windows = r / L"Windows";
        paths.system_drive = r / L"drive";
        paths.local_appdata = r / L"Users\\me\\AppData\\Local";
        paths.roaming_appdata = r / L"Users\\me\\AppData\\Roaming";
        paths.local_low = r / L"Users\\me\\AppData\\LocalLow";
        paths.user_profile = r / L"Users\\me";
        paths.program_data = r / L"ProgramData";
        for (const auto& p : { paths.user_temp, paths.windows, paths.system_drive, paths.local_appdata, paths.roaming_appdata })
            fs::create_directories(p);
    }
};

const CleanupCategory* find(const std::vector<CleanupCategory>& list, const std::wstring& id)
{
    for (const auto& c : list)
        if (c.id == id)
            return &c;
    return nullptr;
}

bool has_target(const CleanupCategory& c, const fs::path& p)
{
    return std::any_of(c.targets.begin(), c.targets.end(), [&](const DeleteTarget& t) { return t.path == p; });
}

} // namespace

TEST_CASE("discovery finds only what exists, with the defaults of the plan")
{
    FakePc pc;
    const CleanupPaths& p = pc.paths;
    write(p.windows / L"Temp\\x.tmp", 10);
    write(p.windows / L"SoftwareDistribution\\Download\\kb.cab", 10);
    write(p.windows / L"MEMORY.DMP", 10);
    write(p.windows / L"Minidump\\120626-1.dmp", 10);
    write(p.local_appdata / L"Microsoft\\Windows\\Explorer\\thumbcache_256.db", 10);
    write(p.system_drive / L"AMD\\Chipset\\setup.exe", 10);
    write(p.system_drive / L"Windows.old\\Windows\\a.dll", 10);
    write(p.local_appdata / L"D3DSCache\\a\\b.bin", 10);
    write(p.local_low / L"NVIDIA\\PerDriverVersion\\DXCache\\c.bin", 10);

    // Edge with two profiles; cookies and history must never be targets.
    const fs::path edge = p.local_appdata / L"Microsoft\\Edge\\User Data";
    write(edge / L"Default\\Cache\\Cache_Data\\f_000001", 10);
    write(edge / L"Default\\Code Cache\\js\\index", 10);
    write(edge / L"Default\\Network\\Cookies", 10);
    write(edge / L"Default\\History", 10);
    write(edge / L"Profile 1\\GPUCache\\data_0", 10);
    // Firefox: one relative and one absolute profile.
    const fs::path ff_abs = pc.tmp.path / L"elsewhere\\ff";
    write_text(p.roaming_appdata / L"Mozilla\\Firefox\\profiles.ini",
               "[General]\nStartWithLastProfile=1\n\n[Profile0]\nName=default\nIsRelative=1\nPath=Profiles/abc.default-release\n\n"
               "[Profile1]\nName=other\nIsRelative=0\nPath=" +
                   ff_abs.string() + "\n");
    write(p.local_appdata / L"Mozilla\\Firefox\\Profiles\\abc.default-release\\cache2\\entries\\A1", 10);
    write(ff_abs / L"cache2\\entries\\B2", 10);

    const auto list = discover_categories(p, false);

    const CleanupCategory* temp = find(list, L"temp");
    REQUIRE(temp);
    CHECK(temp->selected_by_default());
    CHECK(temp->targets.size() == 2);
    CHECK(temp->targets[0].min_age_seconds == 24 * 3600);

    const CleanupCategory* wu = find(list, L"wu-cache");
    REQUIRE(wu);
    CHECK(wu->kind == CleanupKind::WindowsUpdate);
    CHECK(wu->selected_by_default());

    const CleanupCategory* thumbs = find(list, L"thumbnails");
    REQUIRE(thumbs);
    CHECK(thumbs->targets.front().kind == TargetKind::Matching);
    CHECK(thumbs->targets.front().pattern == L"thumbcache_*.db");

    const CleanupCategory* dumps = find(list, L"crash-dumps");
    REQUIRE(dumps);
    CHECK(dumps->review);
    CHECK(has_target(*dumps, p.windows / L"MEMORY.DMP"));
    CHECK(has_target(*dumps, p.windows / L"Minidump"));

    const CleanupCategory* drivers = find(list, L"driver-leftovers");
    REQUIRE(drivers);
    CHECK(drivers->targets.size() == 1); // only AMD exists
    CHECK(drivers->targets.front().kind == TargetKind::Folder);

    const CleanupCategory* shaders = find(list, L"shader-cache");
    REQUIRE(shaders);
    CHECK(shaders->review);
    CHECK(shaders->targets.size() == 2);

    const CleanupCategory* e = find(list, L"browser:edge");
    REQUIRE(e);
    CHECK(e->review);
    CHECK(e->processes == std::vector<std::wstring>{ L"msedge.exe" });
    CHECK(e->targets.size() == 3);
    CHECK(has_target(*e, edge / L"Default\\Cache"));
    CHECK(has_target(*e, edge / L"Default\\Code Cache"));
    CHECK(has_target(*e, edge / L"Profile 1\\GPUCache"));
    for (const auto& t : e->targets) {
        CHECK(t.path.wstring().find(L"Cookies") == std::wstring::npos);
        CHECK(t.path.wstring().find(L"History") == std::wstring::npos);
    }
    CHECK_FALSE(find(list, L"browser:chrome")); // not installed: not shown

    const CleanupCategory* ff = find(list, L"browser:firefox");
    REQUIRE(ff);
    CHECK(ff->targets.size() == 2);
    CHECK(has_target(*ff, p.local_appdata / L"Mozilla\\Firefox\\Profiles\\abc.default-release\\cache2"));
    CHECK(has_target(*ff, ff_abs / L"cache2"));

    const CleanupCategory* old = find(list, L"windows-old");
    REQUIRE(old);
    CHECK(old->review);
    CHECK(old->backup);

    // Tools are looked for only on request.
    CHECK_FALSE(find(list, L"conda"));
    CHECK_FALSE(find(list, L"component-store"));
}

TEST_CASE("measuring a category applies age and exclusions, and cleaning matches it")
{
    FakePc pc;
    const CleanupPaths& p = pc.paths;
    write(p.user_temp / L"old.tmp", 1000);
    write(p.user_temp / L"new.tmp", 50);
    write(p.user_temp / L"Progetto\\file.txt", 70);
    age(p.user_temp / L"old.tmp", 5);
    age(p.user_temp / L"Progetto\\file.txt", 5);
    age(p.user_temp / L"Progetto", 5);

    auto list = discover_categories(p, false);
    auto it = std::find_if(list.begin(), list.end(), [](const CleanupCategory& c) { return c.id == L"temp"; });
    REQUIRE(it != list.end());
    const std::vector<fs::path> excluded{ p.user_temp / L"Progetto" };
    measure_category(*it, excluded);
    CHECK(it->measured);
    CHECK(it->bytes == 1000);
    CHECK(it->files == 1);
    CHECK(it->selectable());
    CHECK(it->volume == drive_of(p.user_temp));
    CHECK(it->note.find(L"escluso") != std::wstring::npos);

    const CategoryResult r = run_category(*it, excluded, nullptr, {});
    CHECK(r.ran);
    CHECK(r.ok);
    CHECK(r.freed == it->bytes);
    CHECK(fs::exists(p.user_temp / L"new.tmp"));
    CHECK(fs::exists(p.user_temp / L"Progetto\\file.txt"));
    CHECK_FALSE(fs::exists(p.user_temp / L"old.tmp"));
}

TEST_CASE("profiles.ini parsing keeps only safe profile paths")
{
    const auto profiles = parse_profiles_ini("\xEF\xBB\xBF[Install4F96D1932A9F858E]\r\nDefault=Profiles/x.default\r\n\r\n"
                                             "[Profile0]\r\nName=a\r\nIsRelative=1\r\nPath=Profiles/x.default\r\n"
                                             "[Profile1]\r\nIsRelative=1\r\nPath=../../evil\r\n"
                                             "[Profile2]\r\nIsRelative=0\r\nPath=D:\\FF\\p\r\n"
                                             "[General]\r\nPath=ignored\r\n");
    REQUIRE(profiles.size() == 2);
    CHECK(profiles[0].path == L"Profiles\\x.default");
    CHECK(profiles[0].relative);
    CHECK(profiles[1].path == L"D:\\FF\\p");
    CHECK_FALSE(profiles[1].relative);
}

TEST_CASE("conda dry run sizes")
{
    CHECK(parse_conda_dry_run(R"({"success": true, "tarballs": {"total_size": 92603413}, "packages": {"total_size": 902621}})") ==
          92603413ULL + 902621ULL);
    CHECK(parse_conda_dry_run("WARNING: something\n{\"tarballs\": {\"total_size\": 5}}") == 5ULL);
    CHECK_FALSE(parse_conda_dry_run("not json").has_value());
    CHECK_FALSE(parse_conda_dry_run("{\"success\": true}").has_value());
}

TEST_CASE("chromium caches are found in the root and in each profile only")
{
    TempFolder tmp;
    const fs::path opera = tmp.path / L"Opera Stable";
    write(opera / L"Cache\\Cache_Data\\x", 1);
    write(opera / L"GPUCache\\y", 1);
    write(opera / L"Default\\Code Cache\\z", 1);
    write(opera / L"Default\\Sub\\Cache\\deep", 1); // two levels down: not a profile
    const auto folders = chromium_cache_folders(opera);
    CHECK(folders.size() == 3);
    CHECK(chromium_cache_folders(tmp.path / L"missing").empty());
}

TEST_CASE("settings round trip and validation")
{
    Settings s;
    CHECK(add_excluded_path(s, L"C:\\Users\\me\\Progetto"));
    CHECK_FALSE(add_excluded_path(s, L"C:\\Users\\me\\Progetto\\src")); // already covered
    CHECK(add_excluded_path(s, L"D:\\Dati"));
    const auto back = settings_from_json(settings_to_json(s));
    REQUIRE(back);
    CHECK(back->excluded_paths == s.excluded_paths);

    CHECK_FALSE(settings_from_json("{}").has_value());
    CHECK_FALSE(settings_from_json(R"({"format":"MegaDebloater settings","cleanup":{"excluded_paths":[1]}})").has_value());
    CHECK_FALSE(settings_from_json(R"({"format":"MegaDebloater settings","cleanup":{"excluded_paths":["relativo"]}})").has_value());
    CHECK(settings_from_json(R"({"format":"MegaDebloater settings"})").has_value());

    TempFolder tmp;
    Settings loaded;
    CHECK(load_settings(tmp.path / L"settings.json", loaded) == SettingsLoad::Missing);
    REQUIRE(save_settings(tmp.path / L"settings.json", s));
    CHECK(load_settings(tmp.path / L"settings.json", loaded) == SettingsLoad::Ok);
    CHECK(loaded.excluded_paths == s.excluded_paths);
    write_text(tmp.path / L"settings.json", "{broken");
    std::wstring error;
    CHECK(load_settings(tmp.path / L"settings.json", loaded, &error) == SettingsLoad::Invalid);
    CHECK_FALSE(error.empty());
}

TEST_CASE("history: append, read back, and an unreadable file is set aside")
{
    TempFolder tmp;
    const fs::path file = tmp.path / L"history.json";
    std::vector<HistoryEntry> entries;
    CHECK(load_history(file, entries));
    CHECK(entries.empty());

    CleanupRun run;
    run.started = 100;
    run.finished = 200;
    run.free_before = 1000;
    run.free_after = 3048;
    CategoryResult temp{ L"temp", L"File temporanei", true, true, 2048 };
    temp.stats.files = 3;
    temp.stats.bytes = 2048;
    temp.stats.in_use = 1;
    temp.stats.in_use_bytes = 10;
    run.results.push_back(temp);
    CategoryResult edge{ L"browser:edge", L"Cache di Edge" };
    edge.message = L"Edge è aperto";
    run.results.push_back(edge);

    const HistoryEntry e = history_entry_for(run);
    CHECK(e.summary == L"Liberati 2 KB · 1 file saltato perché in uso o protetto");
    CHECK(e.freed_bytes == 2048);
    REQUIRE(e.items.size() == 2);
    CHECK(e.items[0].ok);
    CHECK(e.items[0].detail.find(L"3 file tolti") != std::wstring::npos);
    CHECK_FALSE(e.items[1].ok);
    CHECK(e.items[1].detail == L"Edge è aperto");

    REQUIRE(append_history(file, e));
    REQUIRE(append_history(file, e));
    REQUIRE(load_history(file, entries));
    CHECK(entries.size() == 2);
    CHECK(entries[1].free_after == 3048);
    CHECK(entries[1].items[0].title == L"File temporanei");
    CHECK(last_entry(entries, { L"pulizia" }) == &entries[1]);
    CHECK(last_entry(entries, { L"cestino" }) == nullptr);

    write_text(file, "{rotto");
    std::wstring note;
    REQUIRE(append_history(file, e, nullptr, &note));
    CHECK_FALSE(note.empty());
    REQUIRE(load_history(file, entries));
    CHECK(entries.size() == 1);
    int aside = 0;
    for (const auto& f : fs::directory_iterator(tmp.path))
        if (f.path().filename().wstring().starts_with(L"history.illeggibile-"))
            ++aside;
    CHECK(aside == 1);
}

TEST_CASE("summary texts")
{
    CHECK(cleanup_summary(0, 0) == L"Liberati 0 byte");
    CHECK(cleanup_summary(6'580'000'000ULL, 23) == L"Liberati 6,13 GB · 23 file saltati perché in uso o protetti");
}
