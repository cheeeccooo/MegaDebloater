#pragma once

// Direct links to the place in Windows where a value can be seen and changed by hand: a page of
// Settings (ms-settings:), of Windows Security (windowsdefender://) or a classic dialog. The classic
// dialogs are a closed list of commands written here: the catalog names them by id and can never
// make the app run anything else.

#include <string>

namespace md {

struct SettingsCommand {
    const wchar_t* id;    // "folder-options:view"
    const wchar_t* exe;   // "rundll32.exe"
    const wchar_t* args;  // "shell32.dll,Options_RunDLL 7"
};

// The command behind a classic-dialog id; nullptr for URIs and unknown ids.
const SettingsCommand* settings_command(const std::wstring& link);

// A Settings / Windows Security URI, or a known command id.
bool valid_settings_link(const std::wstring& link);

// Link for a check of Sistema or Salute (by its id); empty when Windows has no page for it.
std::wstring check_settings_link(const std::wstring& check_id);

// Settings → App → Avvio: the same switches as the Avvio tab.
inline constexpr const wchar_t* kStartupAppsLink = L"ms-settings:startupapps";

} // namespace md
