#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace md {

// True if the process token is elevated (full administrator rights).
bool is_process_elevated();

enum class RelaunchResult {
    Started,   // the elevated instance is running: this one should exit
    Cancelled, // the user answered "No" to the UAC prompt
    Failed,    // other error, see win32_error
};

struct RelaunchOutcome {
    RelaunchResult result = RelaunchResult::Failed;
    unsigned long win32_error = 0;
};

// Starts `exe` again with the "runas" verb (one UAC prompt) and the given parameters.
RelaunchOutcome relaunch_elevated(const std::filesystem::path& exe, std::wstring_view parameters);

// Compares the account the process runs as with the account signed in to the desktop session.
// They differ when a standard user typed an administrator's credentials in the UAC prompt:
// then HKCU, %LOCALAPPDATA%, the Store apps and the startup entries are the administrator's.
// Users are compared by SID, never by name (plan, 2.2).
struct AccountInfo {
    bool known = false;          // false if the session user could not be determined
    bool same_user = true;
    std::wstring process_user;   // DOMAIN\name of this process
    std::wstring session_user;   // DOMAIN\name signed in to the session
};
AccountInfo compare_with_session_user();

} // namespace md
