#pragma once

// Runs winget (plan, 5.4), only on the user's click: the list of updates (reads the catalog over
// the network, changes nothing) and the update of one package.

#include "core/winget.h"

#include <optional>
#include <string>
#include <vector>

namespace md {

struct WingetList {
    bool ok = false;
    std::vector<WingetUpgrade> upgrades;
    std::wstring error;  // Italian
};

WingetList winget_list_upgrades();

struct WingetResult {
    bool ok = false;
    std::wstring error;  // Italian, with winget's own message
};

WingetResult winget_upgrade(const std::wstring& id);

// Whether winget has this source ("msstore"); nullopt with the reason when winget cannot be asked.
std::optional<bool> winget_source_present(const std::wstring& name, std::wstring* error);
// Adds (with its default address) or removes the source.
bool winget_source_set(const std::wstring& name, bool present, std::wstring* error);

} // namespace md
