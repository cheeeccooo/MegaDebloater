#include "platform/app_settings.h"

#include "platform/strings.h"

#include <windows.h>

#include <wil/resource.h>

#include <algorithm>
#include <vector>

namespace md {
namespace {

// Windows.Storage.ApplicationData values: registry type 0x5F5E100 + PropertyType; the data is the
// value followed by the FILETIME of the change.
constexpr DWORD kAppDataBoolean = 0x5F5E100 + 11;

std::wstring hive_path(const std::wstring& family)
{
    wchar_t local[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH))
        return {};
    return std::wstring(local) + L"\\Packages\\" + family + L"\\Settings\\settings.dat";
}

bool valid_family(const std::wstring& f)
{
    return f.find(L'_') != std::wstring::npos &&
           std::all_of(f.begin(), f.end(), [](wchar_t c) { return iswalnum(c) || c == L'.' || c == L'_' || c == L'-'; });
}

// The hive; `error` explains a locked file (the app is open).
wil::unique_hkey open_hive(const std::wstring& family, REGSAM access, std::wstring* error)
{
    wil::unique_hkey key;
    if (!valid_family(family)) {
        if (error)
            *error = L"nome di pacchetto non valido";
        return key;
    }
    const std::wstring path = hive_path(family);
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (error)
            *error = L"l'app non è installata per questo utente";
        return key;
    }
    const LSTATUS st = RegLoadAppKeyW(path.c_str(), key.put(), access, 0, 0);
    if (st != ERROR_SUCCESS && error)
        *error = st == ERROR_SHARING_VIOLATION ? L"l'app è aperta: chiudila e riprova" : win32_error_text(st);
    return key;
}

void split(const std::wstring& name, std::wstring& sub, std::wstring& value)
{
    const size_t slash = name.find_last_of(L'\\');
    sub = slash == std::wstring::npos ? std::wstring() : name.substr(0, slash);
    value = slash == std::wstring::npos ? name : name.substr(slash + 1);
}

} // namespace

std::optional<AppBool> read_app_bool(const std::wstring& family, const std::wstring& name, std::wstring* error)
{
    auto hive = open_hive(family, KEY_READ, error);
    if (!hive)
        return std::nullopt;
    std::wstring sub, value;
    split(name, sub, value);
    wil::unique_hkey key;
    if (RegOpenKeyExW(hive.get(), sub.c_str(), 0, KEY_READ, key.put()) != ERROR_SUCCESS)
        return AppBool{};  // no section yet: the app's defaults
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(key.get(), value.c_str(), nullptr, &type, nullptr, &size) != ERROR_SUCCESS)
        return AppBool{};
    std::vector<BYTE> data(size);
    if (RegQueryValueExW(key.get(), value.c_str(), nullptr, &type, data.data(), &size) != ERROR_SUCCESS || type != kAppDataBoolean ||
        data.empty()) {
        if (error)
            *error = L"valore dell'app in un formato sconosciuto";
        return std::nullopt;
    }
    return AppBool{ true, data[0] != 0 };
}

bool write_app_bool(const std::wstring& family, const std::wstring& name, const AppBool& v, std::wstring* error)
{
    auto hive = open_hive(family, KEY_READ | KEY_WRITE, error);
    if (!hive)
        return false;
    std::wstring sub, value;
    split(name, sub, value);
    wil::unique_hkey key;
    LSTATUS st = RegCreateKeyExW(hive.get(), sub.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, key.put(), nullptr);
    if (st == ERROR_SUCCESS) {
        if (!v.present) {
            st = RegDeleteValueW(key.get(), value.c_str());
            if (st == ERROR_FILE_NOT_FOUND)
                st = ERROR_SUCCESS;
        } else {
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            BYTE data[9] = { static_cast<BYTE>(v.value ? 1 : 0) };
            memcpy(data + 1, &now, sizeof(now));
            st = RegSetValueExW(key.get(), value.c_str(), 0, kAppDataBoolean, data, sizeof(data));
        }
    }
    if (st != ERROR_SUCCESS && error)
        *error = win32_error_text(st);
    return st == ERROR_SUCCESS;
}

} // namespace md
