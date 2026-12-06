#include "platform/system.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <wil/resource.h>

#include <format>

namespace md {
namespace {

constexpr const wchar_t* kCurrentVersionKey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";

std::wstring reg_string(const wchar_t* name)
{
    wchar_t buffer[256];
    DWORD size = sizeof(buffer);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kCurrentVersionKey, name, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS)
        return {};
    return buffer;
}

unsigned long reg_dword(const wchar_t* name)
{
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kCurrentVersionKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return 0;
    return value;
}

} // namespace

std::wstring WindowsVersion::to_string() const
{
    // ProductName still says "Windows 10" on Windows 11: the major version comes from the build.
    return std::format(L"Windows {} {} {} (build {}.{})", is_windows11() ? 11 : 10, edition, display_version,
                       build, revision);
}

WindowsVersion read_windows_version()
{
    WindowsVersion v;
    v.edition = reg_string(L"EditionID");
    v.display_version = reg_string(L"DisplayVersion");
    v.build = std::wcstoul(reg_string(L"CurrentBuildNumber").c_str(), nullptr, 10);
    v.revision = reg_dword(L"UBR");
    return v;
}

std::filesystem::path fonts_directory()
{
    wil::unique_cotaskmem_string path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Fonts, 0, nullptr, &path)) && path)
        return path.get();
    wchar_t windows[MAX_PATH];
    const UINT len = GetWindowsDirectoryW(windows, MAX_PATH);
    return std::filesystem::path(std::wstring(windows, len)) / L"Fonts";
}

bool open_folder(const std::filesystem::path& folder)
{
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
}

} // namespace md
