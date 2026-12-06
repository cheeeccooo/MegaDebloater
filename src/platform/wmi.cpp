#include "platform/wmi.h"

#include <windows.h>
#include <oleauto.h>
#include <wbemidl.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <cwctype>
#include <format>

#pragma comment(lib, "wbemuuid")
#pragma comment(lib, "oleaut32")

namespace md {
namespace {

std::optional<int64_t> parse_i64(const std::wstring& s)
{
    if (s.empty())
        return std::nullopt;
    wchar_t* end = nullptr;
    const long long v = std::wcstoll(s.c_str(), &end, 10);
    if (!end || *end != L'\0')
        return std::nullopt;
    return v;
}

std::optional<uint64_t> parse_u64(const std::wstring& s)
{
    if (s.empty() || s[0] == L'-')
        return std::nullopt;
    wchar_t* end = nullptr;
    const unsigned long long v = std::wcstoull(s.c_str(), &end, 10);
    if (!end || *end != L'\0')
        return std::nullopt;
    return v;
}

template <typename T>
std::vector<T> safearray_values(SAFEARRAY* sa)
{
    std::vector<T> out;
    if (!sa || SafeArrayGetDim(sa) != 1)
        return out;
    LONG lo = 0, hi = -1;
    SafeArrayGetLBound(sa, 1, &lo);
    SafeArrayGetUBound(sa, 1, &hi);
    for (LONG i = lo; i <= hi; ++i) {
        T value{};
        if (SUCCEEDED(SafeArrayGetElement(sa, &i, &value)))
            out.push_back(value);
    }
    return out;
}

WmiValue convert(const VARIANT& v, CIMTYPE type)
{
    const bool is_array = (v.vt & VT_ARRAY) != 0;
    if (is_array) {
        switch (v.vt & ~VT_ARRAY) {
        case VT_BSTR: {
            std::vector<std::wstring> out;
            for (BSTR b : safearray_values<BSTR>(v.parray)) {
                out.emplace_back(b ? b : L"");
                SysFreeString(b);
            }
            return out;
        }
        case VT_I1: case VT_UI1: {
            std::vector<int64_t> out;
            for (unsigned char c : safearray_values<unsigned char>(v.parray))
                out.push_back(c);
            return out;
        }
        case VT_I2: { std::vector<int64_t> o; for (short x : safearray_values<short>(v.parray)) o.push_back(x); return o; }
        case VT_UI2: { std::vector<int64_t> o; for (unsigned short x : safearray_values<unsigned short>(v.parray)) o.push_back(x); return o; }
        case VT_I4: { std::vector<int64_t> o; for (long x : safearray_values<long>(v.parray)) o.push_back(x); return o; }
        case VT_UI4: { std::vector<int64_t> o; for (unsigned long x : safearray_values<unsigned long>(v.parray)) o.push_back(x); return o; }
        default: return std::monostate{};
        }
    }
    switch (v.vt) {
    case VT_NULL: case VT_EMPTY: return std::monostate{};
    case VT_BOOL: return v.boolVal != VARIANT_FALSE;
    case VT_I1: return static_cast<int64_t>(v.cVal);
    case VT_UI1: return static_cast<int64_t>(v.bVal);
    case VT_I2: return static_cast<int64_t>(v.iVal);
    case VT_UI2: return static_cast<int64_t>(v.uiVal);
    case VT_I4: return static_cast<int64_t>(v.lVal);
    case VT_UI4: return static_cast<int64_t>(v.ulVal);
    case VT_I8: return static_cast<int64_t>(v.llVal);
    case VT_UI8: return static_cast<uint64_t>(v.ullVal);
    case VT_R4: return static_cast<double>(v.fltVal);
    case VT_R8: return v.dblVal;
    case VT_BSTR: {
        std::wstring s = v.bstrVal ? v.bstrVal : L"";
        if (type == CIM_UINT64)
            if (auto n = parse_u64(s))
                return *n;
        if (type == CIM_SINT64)
            if (auto n = parse_i64(s))
                return *n;
        return s;
    }
    default: return std::monostate{};
    }
}

// Per-thread cache: IWbemServices proxies cannot cross apartments.
struct ThreadCache {
    wil::com_ptr<IWbemLocator> locator;
    std::map<std::wstring, wil::com_ptr<IWbemServices>, CaseInsensitiveLess> services;
};
thread_local ThreadCache t_cache;

HRESULT connect(const std::wstring& ns, IWbemServices** out)
{
    auto it = t_cache.services.find(ns);
    if (it != t_cache.services.end()) {
        *out = it->second.get();
        (*out)->AddRef();
        return S_OK;
    }
    HRESULT hr = S_OK;
    if (!t_cache.locator) {
        hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(t_cache.locator.put()));
        if (FAILED(hr))
            return hr;
    }
    wil::com_ptr<IWbemServices> svc;
    wil::unique_bstr bns(SysAllocString(ns.c_str()));
    hr = t_cache.locator->ConnectServer(bns.get(), nullptr, nullptr, nullptr, 0, nullptr, nullptr, svc.put());
    if (FAILED(hr))
        return hr;
    hr = CoSetProxyBlanket(svc.get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                           RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    if (FAILED(hr))
        return hr;
    t_cache.services[ns] = svc;
    *out = svc.detach();
    return S_OK;
}

} // namespace

bool CaseInsensitiveLess::operator()(const std::wstring& a, const std::wstring& b) const
{
    return _wcsicmp(a.c_str(), b.c_str()) < 0;
}

bool WmiObject::has(const std::wstring& name) const
{
    auto it = props.find(name);
    return it != props.end() && !std::holds_alternative<std::monostate>(it->second);
}

std::wstring WmiObject::str(const std::wstring& name) const
{
    auto it = props.find(name);
    if (it == props.end())
        return {};
    const WmiValue& v = it->second;
    if (auto s = std::get_if<std::wstring>(&v))
        return *s;
    if (auto n = std::get_if<int64_t>(&v))
        return std::to_wstring(*n);
    if (auto n = std::get_if<uint64_t>(&v))
        return std::to_wstring(*n);
    if (auto b = std::get_if<bool>(&v))
        return *b ? L"true" : L"false";
    if (auto d = std::get_if<double>(&v))
        return std::format(L"{}", *d);
    return {};
}

std::optional<int64_t> WmiObject::i64(const std::wstring& name) const
{
    auto it = props.find(name);
    if (it == props.end())
        return std::nullopt;
    const WmiValue& v = it->second;
    if (auto n = std::get_if<int64_t>(&v))
        return *n;
    if (auto n = std::get_if<uint64_t>(&v))
        return static_cast<int64_t>(*n);
    if (auto b = std::get_if<bool>(&v))
        return *b ? 1 : 0;
    if (auto d = std::get_if<double>(&v))
        return static_cast<int64_t>(*d);
    if (auto s = std::get_if<std::wstring>(&v))
        return parse_i64(*s);
    return std::nullopt;
}

std::optional<uint64_t> WmiObject::u64(const std::wstring& name) const
{
    auto it = props.find(name);
    if (it == props.end())
        return std::nullopt;
    if (auto n = std::get_if<uint64_t>(&it->second))
        return *n;
    if (auto s = std::get_if<std::wstring>(&it->second))
        return parse_u64(*s);
    auto n = i64(name);
    if (n && *n >= 0)
        return static_cast<uint64_t>(*n);
    return std::nullopt;
}

std::optional<bool> WmiObject::boolean(const std::wstring& name) const
{
    auto it = props.find(name);
    if (it == props.end())
        return std::nullopt;
    if (auto b = std::get_if<bool>(&it->second))
        return *b;
    if (auto n = i64(name))
        return *n != 0;
    return std::nullopt;
}

std::vector<std::wstring> WmiObject::strings(const std::wstring& name) const
{
    auto it = props.find(name);
    if (it == props.end())
        return {};
    if (auto v = std::get_if<std::vector<std::wstring>>(&it->second))
        return *v;
    if (auto s = std::get_if<std::wstring>(&it->second))
        return { *s };
    return {};
}

std::vector<int64_t> WmiObject::ints(const std::wstring& name) const
{
    auto it = props.find(name);
    if (it == props.end())
        return {};
    if (auto v = std::get_if<std::vector<int64_t>>(&it->second))
        return *v;
    if (auto n = i64(name))
        return { *n };
    return {};
}

bool WmiResult::access_denied() const
{
    return hr == static_cast<long>(WBEM_E_ACCESS_DENIED) || hr == static_cast<long>(E_ACCESSDENIED);
}

WmiResult wmi_query(const std::wstring& name_space, const std::wstring& wql)
{
    WmiResult result;
    wil::com_ptr<IWbemServices> svc;
    result.hr = connect(name_space, svc.put());
    if (FAILED(result.hr))
        return result;

    wil::com_ptr<IEnumWbemClassObject> en;
    wil::unique_bstr lang(SysAllocString(L"WQL"));
    wil::unique_bstr query(SysAllocString(wql.c_str()));
    result.hr = svc->ExecQuery(lang.get(), query.get(), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                               nullptr, en.put());
    if (FAILED(result.hr))
        return result;
    CoSetProxyBlanket(en.get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);

    for (;;) {
        wil::com_ptr<IWbemClassObject> obj;
        ULONG returned = 0;
        const HRESULT hr = en->Next(30000, 1, obj.put(), &returned);
        if (FAILED(hr)) {
            result.hr = hr;
            break;
        }
        if (returned == 0)
            break;
        WmiObject row;
        obj->BeginEnumeration(WBEM_FLAG_NONSYSTEM_ONLY);
        for (;;) {
            BSTR name = nullptr;
            VARIANT value;
            VariantInit(&value);
            CIMTYPE type = 0;
            if (obj->Next(0, &name, &value, &type, nullptr) != WBEM_S_NO_ERROR)
                break;
            row.props[name] = convert(value, type);
            SysFreeString(name);
            VariantClear(&value);
        }
        obj->EndEnumeration();
        result.rows.push_back(std::move(row));
    }
    return result;
}

long wmi_call_static(const std::wstring& name_space, const std::wstring& class_name, const std::wstring& method,
                     const std::vector<std::pair<std::wstring, std::wstring>>& string_args, long* return_value)
{
    if (return_value)
        *return_value = -1;
    wil::com_ptr<IWbemServices> svc;
    HRESULT hr = connect(name_space, svc.put());
    if (FAILED(hr))
        return hr;
    wil::unique_bstr cls(SysAllocString(class_name.c_str()));
    wil::unique_bstr meth(SysAllocString(method.c_str()));
    wil::com_ptr<IWbemClassObject> class_obj;
    hr = svc->GetObject(cls.get(), 0, nullptr, class_obj.put(), nullptr);
    if (FAILED(hr))
        return hr;
    wil::com_ptr<IWbemClassObject> in_def;
    hr = class_obj->GetMethod(method.c_str(), 0, in_def.put(), nullptr);
    if (FAILED(hr))
        return hr;
    wil::com_ptr<IWbemClassObject> in;
    if (in_def) {
        hr = in_def->SpawnInstance(0, in.put());
        if (FAILED(hr))
            return hr;
        for (const auto& [name, value] : string_args) {
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_BSTR;
            v.bstrVal = SysAllocString(value.c_str());
            hr = in->Put(name.c_str(), 0, &v, 0);
            VariantClear(&v);
            if (FAILED(hr))
                return hr;
        }
    }
    wil::com_ptr<IWbemClassObject> out;
    hr = svc->ExecMethod(cls.get(), meth.get(), 0, nullptr, in.get(), out.put(), nullptr);
    if (FAILED(hr))
        return hr;
    if (out && return_value) {
        VARIANT v;
        VariantInit(&v);
        if (SUCCEEDED(out->Get(L"ReturnValue", 0, &v, nullptr, nullptr))) {
            if (v.vt == VT_I4)
                *return_value = v.lVal;
            else if (v.vt == VT_UI4)
                *return_value = static_cast<long>(v.ulVal);
        }
        VariantClear(&v);
    }
    return hr;
}

void wmi_release_thread_cache()
{
    t_cache.services.clear();
    t_cache.locator.reset();
}

void init_com_security()
{
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                         EOAC_NONE, nullptr);
}

std::wstring cim_date(const std::wstring& d)
{
    if (d.size() < 8)
        return {};
    for (int i = 0; i < 8; ++i)
        if (!std::iswdigit(d[i]))
            return {};
    return d.substr(0, 4) + L"-" + d.substr(4, 2) + L"-" + d.substr(6, 2);
}

} // namespace md
