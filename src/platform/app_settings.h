#pragma once

// Settings of a Store app kept in its settings.dat (an application registry hive, opened with
// RegLoadAppKey): for the switches Windows does not expose anywhere else, such as the Snipping
// Tool's automatic saving. Only boolean values. Writing needs the app closed: while it runs, the
// file is locked.

#include <optional>
#include <string>

namespace md {

struct AppBool {
    bool present = false;
    bool value = false;
};

// `family` "Microsoft.ScreenSketch_8wekyb3d8bbwe", `name` "LocalState\AutoSaveCaptures".
std::optional<AppBool> read_app_bool(const std::wstring& family, const std::wstring& name, std::wstring* error);
// present=false deletes the value (the app's own default).
bool write_app_bool(const std::wstring& family, const std::wstring& name, const AppBool& v, std::wstring* error);

} // namespace md
