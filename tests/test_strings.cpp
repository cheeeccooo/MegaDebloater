#include "platform/strings.h"

#include <doctest/doctest.h>

using namespace md;

TEST_CASE("UTF-8 round trip with Italian text and symbols")
{
    const std::wstring text = L"Perché è già così · 6,13 GB → più … €";
    const std::string utf8 = to_utf8(text);
    CHECK(utf8 == "Perch\xC3\xA9 \xC3\xA8 gi\xC3\xA0 cos\xC3\xAC \xC2\xB7 6,13 GB \xE2\x86\x92 pi\xC3\xB9 \xE2\x80\xA6 \xE2\x82\xAC");
    CHECK(to_wide(utf8) == text);
}

TEST_CASE("empty strings")
{
    CHECK(to_utf8(L"").empty());
    CHECK(to_wide("").empty());
}

TEST_CASE("characters outside the BMP survive")
{
    const std::wstring text = L"\U0001F9F9"; // broom emoji, a surrogate pair in UTF-16
    CHECK(to_utf8(text) == "\xF0\x9F\xA7\xB9");
    CHECK(to_wide(to_utf8(text)) == text);
}

TEST_CASE("Win32 error text includes the code")
{
    const std::wstring text = win32_error_text(5); // ERROR_ACCESS_DENIED
    CHECK(text.find(L"(codice 5)") != std::wstring::npos);
    CHECK(text.size() > 12);
}
