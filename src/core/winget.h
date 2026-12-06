#pragma once

// winget (plan, 5.4): the table of `winget upgrade` and the command lines the app runs. Pure, for
// tests; running winget is in platform/winget.h.

#include <string>
#include <vector>

namespace md {

struct WingetUpgrade {
    std::wstring name, id, version, available, source;
    bool id_truncated = false;  // winget cut it ("…"): it cannot be targeted alone
};

// Rows of the first table of `winget upgrade`. The headers are in the language of Windows, so the
// columns are found from their positions above the line of dashes: Name, Id, Version, Available
// and, when there is more than one source, Source. Spinner and progress text (rewritten with
// '\r') are ignored. The table ends at the first empty line or at the summary.
std::vector<WingetUpgrade> parse_winget_upgrade(const std::wstring& output);

// Arguments for the list and for one update: no prompts, the agreements accepted (the user
// confirmed in the app), the exact id.
std::wstring winget_list_arguments();
std::wstring winget_upgrade_arguments(const std::wstring& id);

// Names of the sources in `winget source list` (first column under the dashes).
std::vector<std::wstring> parse_winget_sources(const std::wstring& output);

// The Microsoft Store source as winget sets it up by default.
inline constexpr wchar_t kMsstoreUrl[] = L"https://storeedgefd.dsx.mp.microsoft.com/v9.0";
std::wstring winget_source_add_arguments(const std::wstring& name);     // only "msstore"
std::wstring winget_source_remove_arguments(const std::wstring& name);

// winget's own explanation of a failure: the last meaningful line of its output.
std::wstring winget_message(const std::wstring& output);

} // namespace md
