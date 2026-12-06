#include "core/programs.h"
#include "platform/strings.h"

#include <doctest/doctest.h>

using namespace md;

namespace {

UninstallEntry entry(const std::wstring& key, const std::wstring& name)
{
    UninstallEntry e;
    e.key_name = key;
    e.display_name = name;
    e.uninstall_string = L"\"C:\\Program Files\\App\\uninstall.exe\"";
    return e;
}

PackageEntry package(const std::wstring& family, const std::wstring& name)
{
    PackageEntry p;
    p.family_name = family;
    p.full_name = family + L"_1.0.0.0_x64";
    p.display_name = name;
    p.store_signed = true;
    return p;
}

} // namespace

TEST_CASE("programs: which Uninstall keys are shown")
{
    auto e = entry(L"App", L"La mia app ");
    e.publisher = L"Editore";
    e.display_version = L"1.2";
    e.install_date = L"20261206";
    e.estimated_size_kb = 2048;
    e.install_location = L"\"C:\\Program Files\\App\\\"";
    const auto p = program_from_uninstall(e);
    REQUIRE(p);
    CHECK(p->name == L"La mia app");
    CHECK(p->id == L"HKLM64\\App");
    CHECK(p->install_date == L"2026-12-06");
    CHECK(p->size == 2048u * 1024u);
    CHECK(p->size_known);
    CHECK(p->location == L"C:\\Program Files\\App");
    CHECK(p->can_uninstall);
    CHECK(p->warning.empty());

    // Hidden: no name, Windows components, updates, nothing to run.
    CHECK_FALSE(program_from_uninstall(entry(L"A", L"")));
    auto sys = entry(L"A", L"Componente");
    sys.system_component = 1;
    CHECK_FALSE(program_from_uninstall(sys));
    auto upd = entry(L"KB1", L"Aggiornamento");
    upd.parent_key_name = L"Office";
    CHECK_FALSE(program_from_uninstall(upd));
    auto hotfix = entry(L"KB2", L"Hotfix");
    hotfix.release_type = L"Security Update";
    CHECK_FALSE(program_from_uninstall(hotfix));
    auto none = entry(L"A", L"Senza comando");
    none.uninstall_string.clear();
    CHECK_FALSE(program_from_uninstall(none));

    // NoRemove and WebView2: listed, not removable.
    auto noremove = entry(L"A", L"Fisso");
    noremove.no_remove = 1;
    CHECK_FALSE(program_from_uninstall(noremove)->can_uninstall);
    CHECK_FALSE(program_from_uninstall(entry(L"W", L"Microsoft Edge WebView2 Runtime"))->can_uninstall);
    // Edge and OneDrive: only from the Advanced level of Debloat.
    CHECK_FALSE(program_from_uninstall(entry(L"E", L"Microsoft Edge"))->can_uninstall);
    CHECK_FALSE(program_from_uninstall(entry(L"O", L"Microsoft OneDrive"))->can_uninstall);
    // Runtimes and drivers: removable, with a warning.
    CHECK_FALSE(program_from_uninstall(entry(L"V", L"Microsoft Visual C++ 2015-2022 Redistributable (x64)"))->warning.empty());
    CHECK_FALSE(program_from_uninstall(entry(L"N", L"NVIDIA Graphics Driver 621.47"))->warning.empty());
    CHECK(program_from_uninstall(entry(L"V", L"Microsoft Visual C++ 2015-2022 Redistributable (x64)"))->can_uninstall);
}

TEST_CASE("programs: Windows Installer is removed with /X, not repaired with /I")
{
    auto e = entry(L"{12345678-ABCD-1234-ABCD-1234567890AB}", L"Prodotto MSI");
    e.windows_installer = 1;
    e.uninstall_string = L"MsiExec.exe /I{12345678-ABCD-1234-ABCD-1234567890AB}";
    CHECK(desktop_uninstall_command(e) == L"MsiExec.exe /X{12345678-ABCD-1234-ABCD-1234567890AB}");
    // Even with no uninstall string the product code is enough.
    e.uninstall_string.clear();
    REQUIRE(program_from_uninstall(e));
    // A key that is not a product code keeps its own command.
    auto other = entry(L"Prodotto", L"Prodotto");
    other.windows_installer = 1;
    CHECK(desktop_uninstall_command(other) == other.uninstall_string);
}

TEST_CASE("programs: install dates from the registry")
{
    CHECK(install_date_from_registry(L"20261206") == L"2026-12-06");
    CHECK(install_date_from_registry(L"2026126").empty());
    CHECK(install_date_from_registry(L"20261306").empty());
    CHECK(install_date_from_registry(L"06/12/2026").empty());
    CHECK(install_date_from_registry(L"").empty());
}

TEST_CASE("programs: Store packages")
{
    const auto weather = program_from_package(package(L"Microsoft.BingWeather_8wekyb3d8bbwe", L"MSN Weather"));
    REQUIRE(weather);
    CHECK(weather->kind == ProgramKind::Store);
    CHECK(weather->store_app);
    CHECK(weather->can_uninstall);
    CHECK(weather->id == L"appx\\Microsoft.BingWeather_8wekyb3d8bbwe");
    // Photos stays removable (plan, 5.7: «App Microsoft utili»).
    CHECK(program_from_package(package(L"Microsoft.Windows.Photos_8wekyb3d8bbwe", L"Foto"))->can_uninstall);

    // Frameworks, resources, Windows' own parts and unresolved names: not shown.
    auto fw = package(L"Microsoft.VCLibs.140.00_8wekyb3d8bbwe", L"VCLibs");
    fw.framework = true;
    CHECK_FALSE(program_from_package(fw));
    auto sys = package(L"Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy", L"Start");
    sys.system = true;
    CHECK_FALSE(program_from_package(sys));
    CHECK_FALSE(program_from_package(package(L"Some.App_x", L"ms-resource:AppName")));

    // Never removable (plan, 5.7): App Installer, winget's source, Security, codecs, the Store.
    for (const wchar_t* family : { L"Microsoft.DesktopAppInstaller_8wekyb3d8bbwe", L"Microsoft.Winget.Source_8wekyb3d8bbwe",
                                   L"Microsoft.SecHealthUI_8wekyb3d8bbwe", L"Microsoft.HEVCVideoExtension_8wekyb3d8bbwe",
                                   L"microsoft.webpimageextension_8wekyb3d8bbwe", L"Microsoft.WindowsStore_8wekyb3d8bbwe",
                                   L"MicrosoftWindows.Client.WebExperience_cw5n1h2txyewy" }) {
        const std::string family_name = to_utf8(family);
        CAPTURE(family_name);
        const auto p = program_from_package(package(family, L"X"));
        REQUIRE(p);
        CHECK_FALSE(p->can_uninstall);
        CHECK_FALSE(p->cannot_reason.empty());
    }
    // Edge's package: only from the Advanced level.
    CHECK_FALSE(program_from_package(package(L"Microsoft.MicrosoftEdge.Stable_8wekyb3d8bbwe", L"Microsoft Edge"))->can_uninstall);
}

TEST_CASE("programs: duplicates are merged and the list is sorted by name")
{
    Program a64;
    a64.id = L"HKLM64\\A";
    a64.name = L"beta";
    a64.version = L"1";
    Program a32 = a64;
    a32.id = L"HKLM32\\A";
    a32.size = 10;
    a32.size_known = true;  // more facts: kept
    Program other;
    other.id = L"HKCU\\B";
    other.name = L"Alfa";
    Program store;
    store.id = L"appx\\beta";
    store.name = L"beta";
    store.version = L"1";
    store.kind = ProgramKind::Store;  // a Store app with the same name is another program
    const auto out = merge_programs({ a64, a32, other, store });
    REQUIRE(out.size() == 3);
    CHECK(out[0].name == L"Alfa");
    CHECK(out[1].id == L"HKLM32\\A");
    CHECK(out[2].id == L"appx\\beta");
}

TEST_CASE("programs: leftover names are the program's own, never generic")
{
    Program p;
    p.name = L"Miniforge3 26.9.4-2 (Python 3.14.10 64-bit)";
    p.location = L"C:\\Users\\x\\miniforge3";
    auto n = leftover_names(p);
    REQUIRE(n.size() == 1);  // the folder and the name are the same, case-insensitive
    CHECK(n[0] == L"miniforge3");

    p.name = L"VSCodium (User)";
    p.location = L"C:\\Users\\x\\AppData\\Local\\Programs\\VSCodium";
    n = leftover_names(p);
    REQUIRE(n.size() == 1);
    CHECK(n[0] == L"VSCodium");

    p.name = L"NVIDIA Graphics Driver 621.47";
    p.location.clear();
    n = leftover_names(p);
    REQUIRE(n.size() == 1);
    CHECK(n[0] == L"NVIDIA Graphics Driver");

    // Shared or generic folders are never a leftover name.
    p.name = L"Python 3.12.1 (64-bit)";
    p.location = L"C:\\Users\\x\\AppData\\Local\\Programs\\Python";
    CHECK(leftover_names(p).empty());
    p.name = L"Strumenti";
    p.location = L"C:\\Program Files\\Common Files";
    n = leftover_names(p);
    REQUIRE(n.size() == 1);
    CHECK(n[0] == L"Strumenti");
    p.name = L"Ab";  // too short
    p.location.clear();
    CHECK(leftover_names(p).empty());
}

TEST_CASE("programs: publisher folder names")
{
    auto n = publisher_folder_names(L"Valve Corporation");
    REQUIRE(n.size() == 2);
    CHECK(n[0] == L"Valve Corporation");
    CHECK(n[1] == L"Valve");
    n = publisher_folder_names(L"Brave Software Inc");
    REQUIRE(n.size() == 2);
    CHECK(n[1] == L"Brave");
    CHECK(publisher_folder_names(L"Microsoft Corporation") == std::vector<std::wstring>{ L"Microsoft Corporation" });
    CHECK(publisher_folder_names(L"").empty());
}

#include "platform/programs.h"

// Read-only on this PC: for every installed desktop program, what would be proposed as leftovers
// if it were uninstalled now and its uninstaller removed nothing. Nothing is deleted.
// Run with -tc="system programs*" --no-skip.
TEST_CASE("system programs: leftovers that would be proposed" * doctest::skip())
{
    const ProgramList list = read_installed_programs(false);
    for (const auto& p : list.programs) {
        if (p.kind != ProgramKind::Desktop)
            continue;
        for (const auto& l : find_leftovers(p, list.programs)) {
            const std::string row = to_utf8(p.name + L"  =>  " + l.label);
            MESSAGE(row);
        }
    }
}
