#pragma once

// Reads the programs that start with Windows (read-only): Run keys of the user and of the machine
// (64 and 32 bit), the two Startup folders and the startup tasks of Store apps, each with its
// on/off state from the same switch Task Manager uses.

#include "core/tweaks/startup.h"

#include <vector>

namespace md {

// Sorted by name. Initializes COM on the calling thread when needed (to resolve the links).
std::vector<tweaks::StartupEntry> read_startup_entries();

} // namespace md
