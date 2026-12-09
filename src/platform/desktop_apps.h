#pragma once

// Microsoft Edge and OneDrive (plan, 5.7, Advanced level): installed or not, and their complete
// removal with the checks of the plan. Putting them back is not automatic (no downloads): the
// official page opens and the user installs from there.

#include <optional>
#include <string>

namespace md {

// "edge" or "onedrive": true when installed (for this user or for the PC).
std::optional<bool> desktop_app_present(const std::wstring& name, std::wstring* error);

// Removes it. Edge: only in the European Economic Area and with another default browser; its
// uninstaller with --force-uninstall, made to run as Win11Debloat does (desktop_apps.cpp); recent
// Edge versions refuse it (532), and then Settings › Installed apps opens and the item fails with
// what to do (applied again once Edge is gone, it goes on). Then the shortcuts, the automatic start values and its Store stub. WebView2 and Edge Update stay (other
// apps need them). OneDrive: refused while Desktop, Documents or Pictures are inside the OneDrive
// folder; OneDriveSetup /uninstall for the user and the PC.
bool remove_desktop_app(const std::wstring& name, std::wstring* error);

// Opens the official download page (no download by the app) and says so in `error` (false).
bool reinstall_desktop_app(const std::wstring& name, std::wstring* error);

// Pure helpers, for tests.
bool region_in_eea(unsigned long geo_id);       // Windows GeoID (DeviceRegion)
bool edge_is_default_browser(const std::wstring& prog_id);
// The personal folders (User Shell Folders values, expanded) that sit inside OneDrive.
bool path_inside_onedrive(const std::wstring& path);

} // namespace md
