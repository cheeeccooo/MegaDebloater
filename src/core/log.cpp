#include "core/log.h"

#include "platform/strings.h"

#include <windows.h>

#include <wil/resource.h>

#include <format>
#include <mutex>

namespace md::log {
namespace {

std::mutex g_mutex;
wil::unique_hfile g_file;
std::filesystem::path g_path;

const char* level_tag(Level level)
{
    switch (level) {
    case Level::Info: return "INFO  ";
    case Level::Warning: return "AVVISO";
    case Level::Error: return "ERRORE";
    }
    return "?";
}

} // namespace

std::wstring file_name_for(const SYSTEMTIME& t)
{
    return std::format(L"MegaDebloater_{:04}-{:02}-{:02}.log", t.wYear, t.wMonth, t.wDay);
}

std::string format_line(const SYSTEMTIME& t, unsigned long pid, Level level, std::wstring_view message)
{
    // Keep one event per line: line breaks inside the message become " | ".
    std::wstring flat;
    flat.reserve(message.size());
    for (size_t i = 0; i < message.size(); ++i) {
        const wchar_t c = message[i];
        if (c == L'\r' || c == L'\n') {
            if (c == L'\r' && i + 1 < message.size() && message[i + 1] == L'\n')
                ++i;
            flat += L" | ";
        } else {
            flat += c;
        }
    }
    return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} [{}] [pid {}] {}\r\n",
                       t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                       level_tag(level), pid, to_utf8(flat));
}

bool open(const std::filesystem::path& logs_dir)
{
    std::scoped_lock lock(g_mutex);
    SYSTEMTIME now{};
    GetLocalTime(&now);
    const std::filesystem::path path = logs_dir / file_name_for(now);
    // FILE_APPEND_DATA only: every WriteFile goes atomically to the end of the file,
    // so concurrent instances never overwrite each other's lines.
    wil::unique_hfile file(CreateFileW(path.c_str(), FILE_APPEND_DATA | SYNCHRONIZE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file)
        return false;
    g_file = std::move(file);
    g_path = path;
    return true;
}

void close()
{
    std::scoped_lock lock(g_mutex);
    g_file.reset();
}

bool is_open()
{
    std::scoped_lock lock(g_mutex);
    return static_cast<bool>(g_file);
}

std::filesystem::path current_file()
{
    std::scoped_lock lock(g_mutex);
    return g_path;
}

void write(Level level, std::wstring_view message)
{
    SYSTEMTIME now{};
    GetLocalTime(&now);
    const std::string line = format_line(now, GetCurrentProcessId(), level, message);
    std::scoped_lock lock(g_mutex);
    if (!g_file)
        return;
    DWORD written = 0;
    WriteFile(g_file.get(), line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
}

} // namespace md::log
