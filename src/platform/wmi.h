#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace md {

// One WMI property value, converted from VARIANT. CIM uint64/sint64 (sent by WMI as strings)
// become numbers; CIM datetimes stay strings (see parse_cim_datetime).
using WmiValue = std::variant<std::monostate, bool, int64_t, uint64_t, double, std::wstring,
                              std::vector<std::wstring>, std::vector<int64_t>>;

struct CaseInsensitiveLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const;
};

struct WmiObject {
    std::map<std::wstring, WmiValue, CaseInsensitiveLess> props;

    bool has(const std::wstring& name) const;
    std::wstring str(const std::wstring& name) const;                 // "" if missing; numbers formatted
    std::optional<int64_t> i64(const std::wstring& name) const;       // numbers, bools and numeric strings
    std::optional<uint64_t> u64(const std::wstring& name) const;
    std::optional<bool> boolean(const std::wstring& name) const;
    std::vector<std::wstring> strings(const std::wstring& name) const;
    std::vector<int64_t> ints(const std::wstring& name) const;
};

struct WmiResult {
    long hr = 0;                 // HRESULT of the connection or the query
    std::vector<WmiObject> rows;
    bool ok() const { return hr >= 0; }
    bool access_denied() const;  // WBEM_E_ACCESS_DENIED or E_ACCESSDENIED: needs administrator rights
};

// Runs a WQL query in the given namespace, e.g. query(L"root\\cimv2", L"SELECT * FROM Win32_BIOS").
// The calling thread must have initialized COM; CoInitializeSecurity must have run in the process.
// Connections are cached per thread and namespace.
WmiResult wmi_query(const std::wstring& name_space, const std::wstring& wql);

// Calls a static method with string arguments, e.g. SystemRestore.Enable(Drive = "C:\\") in root\default.
// `return_value` receives the method's ReturnValue (0 = success for most classes).
long wmi_call_static(const std::wstring& name_space, const std::wstring& class_name, const std::wstring& method,
                     const std::vector<std::pair<std::wstring, std::wstring>>& string_args, long* return_value);

// Releases this thread's cached WMI connections. Call before CoUninitialize on the same thread.
void wmi_release_thread_cache();

// Calls once per process, right after CoInitializeEx on the main thread.
void init_com_security();

// "20261019020000.000000+060" -> "2026-10-19". Empty if malformed.
std::wstring cim_date(const std::wstring& cim_datetime);

} // namespace md
