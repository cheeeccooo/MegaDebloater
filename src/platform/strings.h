#pragma once

#include <string>
#include <string_view>

namespace md {

// UTF-16 <-> UTF-8. The app uses std::wstring and the W APIs everywhere and converts
// to UTF-8 only at the boundaries (ImGui, JSON, log files). Invalid input yields U+FFFD.
std::string to_utf8(std::wstring_view text);
std::wstring to_wide(std::string_view text);

// Human readable text for a Win32 error code, in the language of Windows.
std::wstring win32_error_text(unsigned long error);

} // namespace md
