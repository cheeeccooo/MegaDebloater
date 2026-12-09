#pragma once

#include <filesystem>
#include <string>

namespace md {

struct WindowsVersion {
    std::wstring edition;          // EditionID, e.g. "Professional"
    std::wstring display_version;  // DisplayVersion, e.g. "25H2"
    unsigned long build = 0;       // CurrentBuildNumber
    unsigned long revision = 0;    // UBR
    bool is_windows11() const { return build >= 22000; }
    std::wstring to_string() const; // "Windows 11 Professional 25H2 (build 26200.1234)"
};

WindowsVersion read_windows_version();

// %WINDIR%\Fonts (FOLDERID_Fonts).
std::filesystem::path fonts_directory();

// Opens a folder in File Explorer.
bool open_folder(const std::filesystem::path& folder);

// Opens an https page in the default browser. From an elevated process the browser is started
// through the desktop shell, so it runs with the normal rights of the user (no admin browser).
// Any other scheme is refused. Needs COM on the calling thread.
bool open_https_url(const std::wstring& url);

// Opens the place in Windows behind a link of core/settings_link.h: a page of Settings or Windows
// Security (with the user's normal rights, like the browser), or one of the known classic dialogs.
// Anything else is refused. Needs COM on the calling thread.
bool open_windows_setting(const std::wstring& link);

// Starts a program with the user's normal rights: from an elevated process through the desktop
// shell (never elevated, even if that fails). `hidden`: no window (for a background job). Needs COM
// on the calling thread.
bool launch_unelevated(const std::wstring& file, const std::wstring& args, const std::wstring& dir, bool hidden = false);

// Opens the page of a package in the Microsoft Store ("ms-windows-store://pdp/?PFN=<family>"),
// with the user's normal rights. The family name must look like one. Needs COM on the thread.
bool open_store_package_page(const std::wstring& family);

} // namespace md
