#pragma once

// «Chiedi a Claude» (plan, 6.2): the folder MegaDebloater_data\claude with the report and a
// CLAUDE.md, and the question Claude Code starts with. Pure, for tests; finding and starting
// Claude Code is in platform/claude.h.

#include <string>

namespace md {

// CLAUDE.md next to report.md: what the report is, how to make it again, and the rule that
// nothing is changed on the system without asking.
std::string claude_md_for_report(const std::wstring& exe_path);

// The NVIDIA App flow (plan, 6.3): Claude Code connected to the NVIDIA App's local MCP server.
inline constexpr unsigned short kNvidiaMcpPort = 13508;
std::string nvidia_mcp_json();  // .mcp.json for Claude Code
std::string claude_md_for_nvidia(const std::wstring& exe_path);
std::wstring prompt_nvidia();

// The question, safe on a command line: no quotes, no characters that Windows Terminal or cmd
// would read as their own (; & | < > ^ %), no line breaks, at most 400 characters.
std::wstring safe_prompt(const std::wstring& prompt);

// Windows Terminal: "-d "<dir>" "<claude>" "<prompt>"" (a new window in that folder).
std::wstring terminal_arguments(const std::wstring& dir, const std::wstring& claude, const std::wstring& prompt);
// Without Windows Terminal: cmd /k ""<claude>" "<prompt>"", started in the folder.
std::wstring cmd_arguments(const std::wstring& claude, const std::wstring& prompt);

// Claude Code without a window, for an answer the app reads (Monitor): cmd.exe arguments that run
// «claude -p» with read-only tools (Read, Glob, Grep, WebSearch, WebFetch), write the answer in
// risposta.json (through risposta.tmp, so a half-written file is never read) and the errors in
// errori.txt, then create fine.txt. Relative names: cmd starts in the folder.
std::wstring headless_cmd_arguments(const std::wstring& claude, const std::wstring& prompt);

// The questions of the pages.
std::wstring prompt_overview();
std::wstring prompt_health();
std::wstring prompt_health_group(const std::wstring& group_title);
std::wstring prompt_system();

// Official page to install Claude Code, opened when it is not found.
inline constexpr wchar_t kClaudeInstallUrl[] = L"https://docs.anthropic.com/en/docs/claude-code/setup";

} // namespace md
