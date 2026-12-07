#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace md::reg {

// Read-only helpers on the 64-bit view of the registry.
std::optional<std::wstring> get_string(HKEY root, const std::wstring& key, const std::wstring& value);
std::optional<uint32_t> get_dword(HKEY root, const std::wstring& key, const std::wstring& value);
std::optional<uint64_t> get_qword(HKEY root, const std::wstring& key, const std::wstring& value);
std::optional<std::vector<uint8_t>> get_binary(HKEY root, const std::wstring& key, const std::wstring& value);
// `error` receives the Win32 error when the value cannot be read (ERROR_FILE_NOT_FOUND, ERROR_ACCESS_DENIED...).
std::optional<std::vector<std::wstring>> get_multi_string(HKEY root, const std::wstring& key, const std::wstring& value,
                                                          long* error = nullptr);
std::vector<std::wstring> subkeys(HKEY root, const std::wstring& key);
bool key_exists(HKEY root, const std::wstring& key);

} // namespace md::reg
