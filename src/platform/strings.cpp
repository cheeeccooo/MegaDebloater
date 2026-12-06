#include "platform/strings.h"

#include <windows.h>

#include <climits>

namespace md {

std::string to_utf8(std::wstring_view text)
{
    if (text.empty() || text.size() > INT_MAX)
        return {};
    const int src_len = static_cast<int>(text.size());
    const int len = WideCharToMultiByte(CP_UTF8, 0, text.data(), src_len, nullptr, 0, nullptr, nullptr);
    if (len <= 0)
        return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), src_len, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring to_wide(std::string_view text)
{
    if (text.empty() || text.size() > INT_MAX)
        return {};
    const int src_len = static_cast<int>(text.size());
    const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), src_len, nullptr, 0);
    if (len <= 0)
        return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), src_len, out.data(), len);
    return out;
}

std::wstring win32_error_text(unsigned long error)
{
    wchar_t* buffer = nullptr;
    const DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring text;
    if (len > 0 && buffer) {
        text.assign(buffer, len);
        LocalFree(buffer);
        while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ' || text.back() == L'.'))
            text.pop_back();
    }
    wchar_t code[32];
    swprintf_s(code, L"codice %lu", error);
    return text.empty() ? std::wstring(code) : text + L" (" + code + L")";
}

} // namespace md
