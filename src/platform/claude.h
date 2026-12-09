#pragma once

// Finds Claude Code and opens it in a terminal, with the user's normal rights (never as
// administrator, even though MegaDebloater is elevated).

#include <filesystem>
#include <string>

namespace md {

// claude.exe or claude.cmd on the PATH, or %USERPROFILE%\.local\bin\claude.exe; empty if not found.
std::filesystem::path find_claude();

// A new Windows Terminal window in `dir` running Claude Code with the question; without Windows
// Terminal, a Prompt dei comandi. Started through the desktop shell, so it is not elevated.
// Needs COM on the calling thread. False when nothing could be started.
bool open_claude(const std::filesystem::path& dir, const std::filesystem::path& claude, const std::wstring& prompt);

// Claude Code without a window in `dir` (core/claude.h, headless_cmd_arguments), with the user's
// normal rights. False when nothing could be started. Needs COM on the calling thread.
bool start_claude_background(const std::filesystem::path& dir, const std::filesystem::path& claude, const std::wstring& prompt);

// The NVIDIA App with its MCP bridge (NvAppMcpServer.exe) is installed.
bool nvidia_app_with_mcp_installed();

// Something listens on 127.0.0.1 (or all addresses) at this TCP port. The NVIDIA App's server is
// owned by Windows' HTTP service (PID 4), so the owner is not checked.
bool local_port_listening(unsigned short port);

} // namespace md
