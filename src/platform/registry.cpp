#include "platform/registry.h"

#include <wil/resource.h>

namespace md::reg {
namespace {

constexpr REGSAM kRead = KEY_READ | KEY_WOW64_64KEY;

bool get_raw(HKEY root, const std::wstring& key, const std::wstring& value, DWORD flags, std::vector<BYTE>& data,
             long* error = nullptr)
{
    DWORD size = 0;
    LSTATUS st = RegGetValueW(root, key.c_str(), value.c_str(), flags | RRF_SUBKEY_WOW6464KEY, nullptr, nullptr, &size);
    if (st == ERROR_SUCCESS) {
        data.resize(size);
        st = RegGetValueW(root, key.c_str(), value.c_str(), flags | RRF_SUBKEY_WOW6464KEY, nullptr, data.data(), &size);
    }
    if (error)
        *error = st;
    if (st != ERROR_SUCCESS)
        return false;
    data.resize(size);
    return true;
}

} // namespace

std::optional<std::wstring> get_string(HKEY root, const std::wstring& key, const std::wstring& value)
{
    std::vector<BYTE> data;
    if (!get_raw(root, key, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, data))
        return std::nullopt;
    std::wstring s(reinterpret_cast<const wchar_t*>(data.data()), data.size() / sizeof(wchar_t));
    while (!s.empty() && s.back() == L'\0')
        s.pop_back();
    return s;
}

std::optional<uint32_t> get_dword(HKEY root, const std::wstring& key, const std::wstring& value)
{
    DWORD v = 0;
    DWORD size = sizeof(v);
    if (RegGetValueW(root, key.c_str(), value.c_str(), RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &v, &size) != ERROR_SUCCESS)
        return std::nullopt;
    return v;
}

std::optional<uint64_t> get_qword(HKEY root, const std::wstring& key, const std::wstring& value)
{
    ULONGLONG v = 0;
    DWORD size = sizeof(v);
    if (RegGetValueW(root, key.c_str(), value.c_str(), RRF_RT_REG_QWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &v, &size) != ERROR_SUCCESS)
        return std::nullopt;
    return v;
}

std::optional<std::vector<uint8_t>> get_binary(HKEY root, const std::wstring& key, const std::wstring& value)
{
    std::vector<BYTE> data;
    if (!get_raw(root, key, value, RRF_RT_REG_BINARY, data))
        return std::nullopt;
    return std::vector<uint8_t>(data.begin(), data.end());
}

std::optional<std::vector<std::wstring>> get_multi_string(HKEY root, const std::wstring& key, const std::wstring& value, long* error)
{
    std::vector<BYTE> data;
    if (!get_raw(root, key, value, RRF_RT_REG_MULTI_SZ, data, error))
        return std::nullopt;
    std::vector<std::wstring> out;
    const auto* p = reinterpret_cast<const wchar_t*>(data.data());
    const size_t n = data.size() / sizeof(wchar_t);
    size_t start = 0;
    for (size_t i = 0; i < n; ++i) {
        if (p[i] == L'\0') {
            if (i > start)
                out.emplace_back(p + start, i - start);
            start = i + 1;
        }
    }
    if (start < n)
        out.emplace_back(p + start, n - start);
    return out;
}

std::vector<std::wstring> subkeys(HKEY root, const std::wstring& key)
{
    std::vector<std::wstring> out;
    wil::unique_hkey hk;
    if (RegOpenKeyExW(root, key.c_str(), 0, kRead, &hk) != ERROR_SUCCESS)
        return out;
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD len = ARRAYSIZE(name);
        const LSTATUS st = RegEnumKeyExW(hk.get(), i, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st == ERROR_SUCCESS)
            out.emplace_back(name, len);
    }
    return out;
}

bool key_exists(HKEY root, const std::wstring& key)
{
    wil::unique_hkey hk;
    return RegOpenKeyExW(root, key.c_str(), 0, kRead, &hk) == ERROR_SUCCESS;
}

} // namespace md::reg
