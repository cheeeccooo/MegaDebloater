#include "core/winget.h"

#include <doctest/doctest.h>

using namespace md;

TEST_CASE("winget upgrade: the table as winget prints it")
{
    // As on the development PC (English Windows, one source).
    const std::wstring out = L"Name          Id                     Version    Available\r\n"
                             L"---------------------------------------------------------\r\n"
                             L"App Installer Microsoft.AppInstaller 1.29.379.0 1.29.380\r\n"
                             L"Git           Git.Git                2.56.1     2.56.1.2\r\n"
                             L"2 upgrades available.\r\n";
    const auto u = parse_winget_upgrade(out);
    REQUIRE(u.size() == 2);
    CHECK(u[0].name == L"App Installer");
    CHECK(u[0].id == L"Microsoft.AppInstaller");
    CHECK(u[0].version == L"1.29.379.0");
    CHECK(u[0].available == L"1.29.380");
    CHECK(u[0].source.empty());
    CHECK(u[1].id == L"Git.Git");
    CHECK(u[1].available == L"2.56.1.2");
    CHECK_FALSE(u[1].id_truncated);
}

TEST_CASE("winget upgrade: Italian headers, the source column, spinner and the second table")
{
    const std::wstring out = L"   - \r   \\ \r   | \rNome                 ID                 Versione Disponibile Origine\n"
                             L"--------------------------------------------------------------------\n"
                             L"Mozilla Firefox (it) Mozilla.Firefox.it 120.0    121.0       winget\n"
                             L"Un programma con u…  Editore.Programma… 1.0      2.0         winget\n"
                             L"2 aggiornamenti disponibili.\n"
                             L"\n"
                             L"I seguenti pacchetti hanno un aggiornamento disponibile, ma richiedono una destinazione esplicita:\n"
                             L"Nome   ID       Versione Disponibile Origine\n"
                             L"--------------------------------------------\n"
                             L"Altro  Altro.X  1.0      2.0         winget\n";
    const auto u = parse_winget_upgrade(out);
    REQUIRE(u.size() == 2);
    CHECK(u[0].name == L"Mozilla Firefox (it)");
    CHECK(u[0].id == L"Mozilla.Firefox.it");
    CHECK(u[0].source == L"winget");
    CHECK(u[1].id_truncated);
}

TEST_CASE("winget upgrade: nothing to update, or no table")
{
    CHECK(parse_winget_upgrade(L"No installed package found matching input criteria.\r\n").empty());
    CHECK(parse_winget_upgrade(L"").empty());
    CHECK(parse_winget_upgrade(L"Name Id Version Available\r\n----------------------------\r\n0 upgrades available.\r\n").empty());
}

TEST_CASE("winget: command lines and messages")
{
    CHECK(winget_upgrade_arguments(L"Git.Git") ==
          L"upgrade --id \"Git.Git\" --exact --silent --accept-package-agreements --accept-source-agreements --disable-interactivity");
    CHECK(winget_list_arguments().find(L"--disable-interactivity") != std::wstring::npos);
    CHECK(winget_message(L"Found Git [Git.Git] Version 2.56.1.2\r\n  ██████████▒▒▒▒  40%\r\nInstaller failed with exit code: 1602\r\n") ==
          L"Installer failed with exit code: 1602");
    CHECK(winget_message(L"   - \r   \\ \r").empty());
}

#include "platform/strings.h"
#include "platform/winget.h"

// Real winget on this PC: reads the list of updates (network), installs nothing. Run with
// -tc="system winget*" --no-skip.
TEST_CASE("system winget: the list of updates" * doctest::skip())
{
    const WingetList list = winget_list_upgrades();
    const std::string error = to_utf8(list.error);
    INFO(error);
    CHECK(list.ok);
    for (const auto& u : list.upgrades) {
        CHECK_FALSE(u.id.empty());
        CHECK_FALSE(u.available.empty());
        const std::string row = to_utf8(u.id + L" " + u.version + L" -> " + u.available);
        MESSAGE(row);
    }
}
