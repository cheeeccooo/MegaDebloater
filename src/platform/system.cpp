#include "platform/system.h"

#include "core/settings_link.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <exdisp.h>
#include <shldisp.h>
#include <shlguid.h>

#include <wil/com.h>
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

namespace {

// Raymond Chen's method: ask the desktop's Explorer (which runs unelevated) to do the ShellExecute.
bool shell_execute_unelevated(const std::wstring& url, const std::wstring& args = {}, const std::wstring& dir = {}, int show = SW_SHOWNORMAL)
{
    wil::com_ptr_nothrow<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows))))
        return false;
    VARIANT empty{};
    long hwnd = 0;
    wil::com_ptr_nothrow<IDispatch> desktop;
    if (windows->FindWindowSW(&empty, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desktop) != S_OK || !desktop)
        return false;
    wil::com_ptr_nothrow<IServiceProvider> provider;
    wil::com_ptr_nothrow<IShellBrowser> browser;
    wil::com_ptr_nothrow<IShellView> view;
    wil::com_ptr_nothrow<IDispatch> background;
    wil::com_ptr_nothrow<IShellFolderViewDual> folder_view;
    wil::com_ptr_nothrow<IDispatch> application;
    wil::com_ptr_nothrow<IShellDispatch2> shell;
    if (FAILED(desktop->QueryInterface(IID_PPV_ARGS(&provider))) ||
        FAILED(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) || FAILED(browser->QueryActiveShellView(&view)) ||
        FAILED(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&background))) ||
        FAILED(background->QueryInterface(IID_PPV_ARGS(&folder_view))) || FAILED(folder_view->get_Application(&application)) ||
        FAILED(application->QueryInterface(IID_PPV_ARGS(&shell))))
        return false;
    wil::unique_bstr file(SysAllocString(url.c_str()));
    wil::unique_bstr verb(SysAllocString(L"open"));
    wil::unique_bstr args_b(SysAllocString(args.c_str()));
    wil::unique_bstr dir_b(SysAllocString(dir.c_str()));
    VARIANT vargs{};
    if (!args.empty()) {
        vargs.vt = VT_BSTR;
        vargs.bstrVal = args_b.get();
    }
    VARIANT vdir{};
    if (!dir.empty()) {
        vdir.vt = VT_BSTR;
        vdir.bstrVal = dir_b.get();
    }
    VARIANT vfile{};
    vfile.vt = VT_BSTR;
    vfile.bstrVal = file.get();
    VARIANT vverb{};
    vverb.vt = VT_BSTR;
    vverb.bstrVal = verb.get();
    VARIANT vshow{};
    vshow.vt = VT_I4;
    vshow.lVal = show;
    return SUCCEEDED(shell->ShellExecute(file.get(), vargs, vdir, vverb, vshow));
}

bool process_elevated()
{
    wil::unique_handle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION e{};
    DWORD size = 0;
    return GetTokenInformation(token.get(), TokenElevation, &e, sizeof(e), &size) && e.TokenIsElevated;
}

} // namespace

bool open_windows_setting(const std::wstring& link)
{
    if (!valid_settings_link(link))
        return false;
    if (const SettingsCommand* cmd = settings_command(link)) {
        const auto result = reinterpret_cast<INT_PTR>(
            ShellExecuteW(nullptr, L"open", cmd->exe, cmd->args[0] ? cmd->args : nullptr, nullptr, SW_SHOWNORMAL));
        return result > 32;
    }
    if (process_elevated() && shell_execute_unelevated(link))
        return true;
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", link.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
}

bool launch_unelevated(const std::wstring& file, const std::wstring& args, const std::wstring& dir, bool hidden)
{
    // Elevated: only through the desktop shell. If that fails, nothing is started: falling back to
    // ShellExecute would give the program administrator rights.
    if (process_elevated())
        return shell_execute_unelevated(file, args, dir, hidden ? SW_HIDE : SW_SHOWNORMAL);
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", file.c_str(), args.empty() ? nullptr : args.c_str(), dir.empty() ? nullptr : dir.c_str(), hidden ? SW_HIDE : SW_SHOWNORMAL));
    return result > 32;
}

bool open_store_package_page(const std::wstring& family)
{
    if (family.find(L'_') == std::wstring::npos ||
        !std::all_of(family.begin(), family.end(), [](wchar_t c) { return iswalnum(c) || c == L'.' || c == L'_' || c == L'-'; }))
        return false;
    const std::wstring url = L"ms-windows-store://pdp/?PFN=" + family;
    if (process_elevated() && shell_execute_unelevated(url))
        return true;
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
}

bool open_https_url(const std::wstring& url)
{
    if (url.size() < 9 || _wcsnicmp(url.c_str(), L"https://", 8) != 0)
        return false;
    if (process_elevated() && shell_execute_unelevated(url))
        return true;
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
}

} // namespace md
