#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace md {

struct ProcessResult {
    bool started = false;
    bool timed_out = false;
    unsigned long exit_code = 0;
    std::string output;   // stdout + stderr, raw bytes
};

// Runs a program with no window and captures its output. The command line is passed as is.
ProcessResult run_hidden(const std::filesystem::path& exe, const std::wstring& arguments, unsigned long timeout_ms = 15000);

// Full path of a program found in System32 or on the PATH; empty if absent.
std::filesystem::path find_program(const std::wstring& name);

} // namespace md
