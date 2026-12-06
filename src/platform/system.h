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

} // namespace md
