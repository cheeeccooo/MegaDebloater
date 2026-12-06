#include "platform/console.h"

#include "platform/strings.h"

#include <windows.h>

namespace md::console {
namespace {

HANDLE g_out = nullptr;
HANDLE g_err = nullptr;

bool usable(HANDLE h)
{
    return h && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN;
}

bool is_console(HANDLE h)
{
    DWORD mode = 0;
    return GetConsoleMode(h, &mode) != 0;
}

bool write_to(HANDLE h, std::wstring_view text)
{
    if (!usable(h) || text.empty())
        return false;
    if (is_console(h)) {
        DWORD written = 0;
        return WriteConsoleW(h, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) != 0;
    }
    // Pipes and files get UTF-8 with \n line endings, like any command-line tool.
    const std::string bytes = to_utf8(text);
    DWORD written = 0;
    return WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) != 0;
}

} // namespace

bool init()
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    g_err = GetStdHandle(STD_ERROR_HANDLE);
    if (usable(g_out) && usable(g_err))
        return true;

    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        const HANDLE con = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       nullptr, OPEN_EXISTING, 0, nullptr);
        if (con != INVALID_HANDLE_VALUE) {
            const bool redirected = usable(g_out);
            if (!usable(g_out))
                g_out = con;
            if (!usable(g_err))
                g_err = con;
            // cmd has already printed its prompt: start on a new line.
            if (!redirected)
                write_to(g_out, L"\n");
        }
    }
    return usable(g_out);
}

bool out(std::wstring_view text) { return write_to(g_out, text); }
bool err(std::wstring_view text) { return write_to(usable(g_err) ? g_err : g_out, text); }

} // namespace md::console
