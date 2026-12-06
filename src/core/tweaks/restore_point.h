#pragma once

// A verified restore point before a change to the system (plan, 5.9), for the parts of the app
// that are not catalog items (uninstalling a program). The Debloat page does the same inside its
// own run, together with the items' restore file.

#include "core/tweaks/engine.h"

#include <filesystem>
#include <functional>
#include <string>

namespace md::tweaks {

struct RestorePointStep {
    bool verified = false;
    std::wstring error;                   // Italian, when !verified
    std::filesystem::path restore_file;   // the previous creation frequency, when it changed
};

// Windows makes at most one point every 24 hours unless SystemRestorePointCreationFrequency is 0:
// the value of now goes to a restore file in `restore_dir` first, then it is set to 0, then the
// point is created and checked. Nothing else is changed. The thread must have initialised COM.
RestorePointStep make_verified_restore_point(Backend& backend, const std::wstring& title, const std::filesystem::path& restore_dir,
                                             const std::function<void(const std::wstring&)>& progress);

} // namespace md::tweaks
