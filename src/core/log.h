#pragma once

#include <filesystem>
#include <string>
#include <string_view>

struct _SYSTEMTIME;

namespace md::log {

enum class Level { Info, Warning, Error };

// Opens (append) <logs_dir>\MegaDebloater_YYYY-MM-DD.log, one file per day, UTF-8.
// Several instances may write to the same file at the same time (shared append).
// Returns false if the file cannot be opened: logging then silently does nothing.
bool open(const std::filesystem::path& logs_dir);
void close();
bool is_open();
std::filesystem::path current_file();

// Thread-safe. Each call writes one complete line.
void write(Level level, std::wstring_view message);
inline void info(std::wstring_view message) { write(Level::Info, message); }
inline void warning(std::wstring_view message) { write(Level::Warning, message); }
inline void error(std::wstring_view message) { write(Level::Error, message); }

// "2026-12-06 13:05:01.123 [INFO  ] [pid 1234] message\r\n" (UTF-8). Exposed for tests.
std::string format_line(const _SYSTEMTIME& time, unsigned long pid, Level level, std::wstring_view message);
std::wstring file_name_for(const _SYSTEMTIME& time);

} // namespace md::log
