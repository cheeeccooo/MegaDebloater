#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace md {

enum class LaunchMode {
    Gui,     // no arguments: the window, relaunched elevated if needed
    Report,  // --report: read-only report, never elevated, no window (content arrives with M1)
    Screenshot, // --screenshot <dir>: images of every page, never elevated, no window (development aid)
    Version, // --version
    Help,    // --help, -h, /?
    Invalid, // unknown or malformed arguments
};

enum class ReportFormat { Markdown, Json };

struct CommandLine {
    LaunchMode mode = LaunchMode::Gui;

    // Internal flag added by the non-elevated instance when it relaunches itself with "runas".
    // It prevents a relaunch loop when elevation is not really obtained.
    bool relaunched_elevated = false;

    // --report options
    std::wstring section;        // --section <name>, empty = whole report
    ReportFormat format = ReportFormat::Markdown;
    std::wstring out_path;       // --out <file>, empty = stdout

    // --screenshot options
    std::wstring screenshot_dir;
    std::vector<int> scales;     // --scale 100,150,200 (percent); default 100, 150, 200
    int width = 1280;            // --size 1280x840: logical window size (96 DPI), as the app opens
    int height = 840;

    std::wstring error;          // set when mode == Invalid, in Italian, ready to show
};

inline constexpr std::wstring_view kElevatedFlag = L"--elevated";

// Parses the arguments that follow the program name.
CommandLine parse_command_line(std::span<const std::wstring> args);

// Usage text shown by --help and after an invalid command line (Italian).
std::wstring usage_text();

} // namespace md
