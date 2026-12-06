#include "platform/app_settings.h"

#include <doctest/doctest.h>

#include <windows.h>

#include <filesystem>
#include <string>

using namespace md;

// A settings.dat of a fictitious package in a temporary LOCALAPPDATA: the real apps are not touched.
TEST_CASE("app settings: a boolean in an app's settings.dat, written and read back")
{
    wchar_t old_local[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", old_local, MAX_PATH);
    const std::filesystem::path root = std::filesystem::temp_directory_path() / (L"md_app_settings_" + std::to_wstring(GetCurrentProcessId()));
    const std::wstring family = L"Prova.App_abcdefghijklm";
    std::filesystem::create_directories(root / L"Packages" / family / L"Settings");
    SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());

    std::wstring error;
    // No settings.dat yet: the app is "not installed" for this user.
    CHECK_FALSE(read_app_bool(family, L"LocalState\\AutoSaveCaptures", &error).has_value());
    CHECK_FALSE(write_app_bool(family, L"LocalState\\AutoSaveCaptures", AppBool{ true, false }, &error));  // never created by us
    // The app makes its settings.dat when it first runs: here RegLoadAppKey creates an empty one.
    {
        HKEY h = nullptr;
        const std::wstring file = (root / L"Packages" / family / L"Settings" / L"settings.dat").wstring();
        REQUIRE(RegLoadAppKeyW(file.c_str(), &h, KEY_ALL_ACCESS, 0, 0) == ERROR_SUCCESS);
        RegCloseKey(h);
    }
    REQUIRE(write_app_bool(family, L"LocalState\\AutoSaveCaptures", AppBool{ true, false }, &error));
    auto v = read_app_bool(family, L"LocalState\\AutoSaveCaptures", &error);
    REQUIRE(v);
    CHECK(v->present);
    CHECK_FALSE(v->value);
    REQUIRE(write_app_bool(family, L"LocalState\\AutoSaveCaptures", AppBool{ true, true }, &error));
    CHECK(read_app_bool(family, L"LocalState\\AutoSaveCaptures", &error)->value);
    // Deleted: the app's default again; another value is untouched.
    REQUIRE(write_app_bool(family, L"LocalState\\AutoCopyScreenshotToClipboard", AppBool{ true, true }, &error));
    REQUIRE(write_app_bool(family, L"LocalState\\AutoSaveCaptures", AppBool{}, &error));
    CHECK_FALSE(read_app_bool(family, L"LocalState\\AutoSaveCaptures", &error)->present);
    CHECK(read_app_bool(family, L"LocalState\\AutoCopyScreenshotToClipboard", &error)->value);
    // Names that are not package families are refused.
    CHECK_FALSE(read_app_bool(L"..\\..\\Windows", L"LocalState\\X", &error).has_value());

    SetEnvironmentVariableW(L"LOCALAPPDATA", old_local);
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}
