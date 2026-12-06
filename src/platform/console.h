#pragma once

#include <string_view>

namespace md::console {

// The exe uses the Windows subsystem, so it has no console of its own.
// For the command-line modes, output goes to:
//  1. the inherited stdout/stderr handles, when the caller redirected them (pipes, files:
//     this is how Claude Code runs it);
//  2. otherwise the console of the parent process (cmd, PowerShell), via AttachConsole.
// Returns false when there is nowhere to write (e.g. started from Explorer).
bool init();

// UTF-8 to pipes and files, UTF-16 to real consoles. Return false if nothing was written.
bool out(std::wstring_view text);
bool err(std::wstring_view text);

} // namespace md::console
