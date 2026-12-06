#pragma once

// System Restore (plan, 5.9): state of the protection, creation of a restore point and the check
// that it really exists.

#include <cstdint>
#include <optional>
#include <string>

namespace md {

// "C:": the drive of the Windows folder.
std::wstring windows_drive();

// Protection on for this drive ("C:"). nullopt when it cannot be read (`access_denied` tells why).
std::optional<bool> system_protection_on(const std::wstring& drive, bool* access_denied = nullptr);

// Turns the protection on or off (WMI SystemRestore.Enable/Disable). Turning it off deletes the
// restore points of that drive. The thread must have initialized COM.
bool set_system_protection(const std::wstring& drive, bool on, std::wstring* error);

struct RestorePointResult {
    bool created = false;   // SRSetRestorePoint accepted it
    bool verified = false;  // and it is listed by WMI with its sequence number
    int64_t sequence = 0;
    std::wstring error;     // Italian, when !verified
    std::wstring details;   // what the check found, for the log
};

// Creates a restore point ("MegaDebloater: <description>") and checks that Windows lists it.
// Slow (often 10-60 seconds). The caller sets SystemRestorePointCreationFrequency to 0 first,
// otherwise Windows skips the point if another one is less than 24 hours old.
RestorePointResult create_restore_point(const std::wstring& description);

} // namespace md
