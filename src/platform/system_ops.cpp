#include "platform/system_ops.h"

#include "platform/app_settings.h"
#include "platform/desktop_apps.h"
#include "platform/tasks.h"
#include "platform/programs.h"
#include "platform/winget.h"

#include "platform/process.h"
#include "platform/restore.h"
#include "platform/services.h"
#include "platform/strings.h"

#include <windows.h>
#include <objbase.h>
#include <powrprof.h>
#include <tlhelp32.h>

#include <wil/resource.h>

#include <algorithm>
#include <format>
#include <vector>

#pragma comment(lib, "powrprof")

namespace md {
namespace {

using tweaks::Op;
using tweaks::OpType;
using tweaks::Value;
using unique_sc = wil::unique_any<SC_HANDLE, decltype(&CloseServiceHandle), CloseServiceHandle>;

bool fail(std::wstring* error, std::wstring text)
{
    if (error)
        *error = std::move(text);
    return false;
}

HKEY root_of(const std::wstring& hive)
{
    if (hive == L"HKCU")
        return HKEY_CURRENT_USER;
    if (hive == L"HKLM")
        return HKEY_LOCAL_MACHINE;
    if (hive == L"HKU")
        return HKEY_USERS;
    return nullptr;
}

std::wstring reg_error(LSTATUS st)
{
    if (st == ERROR_ACCESS_DENIED)
        return L"accesso negato";
    return win32_error_text(static_cast<unsigned long>(st));
}

// ---------------------------------------------------------------- registry
std::optional<Value> read_registry_value(const Op& op, std::wstring* error)
{
    HKEY root = root_of(op.hive);
    if (!root) {
        fail(error, L"hive sconosciuto");
        return std::nullopt;
    }
    wil::unique_hkey key;
    LSTATUS st = RegOpenKeyExW(root, op.key.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key);
    if (st == ERROR_FILE_NOT_FOUND)
        return Value::absent();
    if (st != ERROR_SUCCESS) {
        fail(error, reg_error(st));
        return std::nullopt;
    }
    DWORD type = 0, size = 0;
    st = RegQueryValueExW(key.get(), op.name.c_str(), nullptr, &type, nullptr, &size);
    if (st == ERROR_FILE_NOT_FOUND)
        return Value::absent();
    Value v;
    v.present = true;
    v.reg_type = type;
    v.data.resize(size);
    if (st == ERROR_SUCCESS && size)
        st = RegQueryValueExW(key.get(), op.name.c_str(), nullptr, &type, v.data.data(), &size);
    if (st != ERROR_SUCCESS) {
        fail(error, reg_error(st));
        return std::nullopt;
    }
    v.data.resize(size);
    if (type == REG_SZ || type == REG_EXPAND_SZ)
        while (v.data.size() >= 2 && v.data[v.data.size() - 1] == 0 && v.data[v.data.size() - 2] == 0)
            v.data.resize(v.data.size() - 2);
    return v;
}

bool write_registry_value(const Op& op, const Value& v, std::wstring* error)
{
    HKEY root = root_of(op.hive);
    if (!root)
        return fail(error, L"hive sconosciuto");
    if (!v.present) {
        wil::unique_hkey key;
        LSTATUS st = RegOpenKeyExW(root, op.key.c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key);
        if (st == ERROR_FILE_NOT_FOUND)
            return true;
        if (st != ERROR_SUCCESS)
            return fail(error, reg_error(st));
        st = RegDeleteValueW(key.get(), op.name.c_str());
        if (st != ERROR_SUCCESS && st != ERROR_FILE_NOT_FOUND)
            return fail(error, reg_error(st));
        return true;
    }
    wil::unique_hkey key;
    LSTATUS st = RegCreateKeyExW(root, op.key.c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
    if (st != ERROR_SUCCESS)
        return fail(error, reg_error(st));
    std::vector<uint8_t> data = v.data;
    if (v.reg_type == REG_SZ || v.reg_type == REG_EXPAND_SZ) {
        data.push_back(0);
        data.push_back(0);
    }
    st = RegSetValueExW(key.get(), op.name.c_str(), 0, v.reg_type, data.data(), static_cast<DWORD>(data.size()));
    if (st != ERROR_SUCCESS)
        return fail(error, reg_error(st));
    return true;
}

std::optional<Value> read_registry_key(const Op& op, std::wstring* error)
{
    HKEY root = root_of(op.hive);
    wil::unique_hkey key;
    const LSTATUS st = root ? RegOpenKeyExW(root, op.key.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) : ERROR_INVALID_PARAMETER;
    if (st == ERROR_SUCCESS)
        return Value::key_present();
    if (st == ERROR_FILE_NOT_FOUND)
        return Value::absent();
    fail(error, reg_error(st));
    return std::nullopt;
}

bool write_registry_key(const Op& op, const Value& v, std::wstring* error)
{
    HKEY root = root_of(op.hive);
    if (!root)
        return fail(error, L"hive sconosciuto");
    if (v.present) {
        wil::unique_hkey key;
        const LSTATUS st = RegCreateKeyExW(root, op.key.c_str(), 0, nullptr, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
        return st == ERROR_SUCCESS || fail(error, reg_error(st));
    }
    wil::unique_hkey key;
    LSTATUS st = RegOpenKeyExW(root, op.key.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key);
    if (st == ERROR_FILE_NOT_FOUND)
        return true;
    if (st != ERROR_SUCCESS)
        return fail(error, reg_error(st));
    DWORD subkeys = 0, values = 0;
    st = RegQueryInfoKeyW(key.get(), nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
    if (st != ERROR_SUCCESS)
        return fail(error, reg_error(st));
    if (subkeys || values)
        return fail(error, L"la chiave non è vuota: la lascio com'è");
    key.reset();
    st = RegDeleteKeyExW(root, op.key.c_str(), KEY_WOW64_64KEY, 0);
    return st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND || fail(error, reg_error(st));
}

// ---------------------------------------------------------------- services
unique_sc open_service(const std::wstring& name, DWORD access, std::wstring* error)
{
    unique_sc scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        fail(error, win32_error_text(GetLastError()));
        return {};
    }
    unique_sc svc(OpenServiceW(scm.get(), name.c_str(), access));
    if (!svc) {
        const DWORD e = GetLastError();
        fail(error, e == ERROR_SERVICE_DOES_NOT_EXIST ? L"il servizio non esiste su questo PC" : win32_error_text(e));
    }
    return svc;
}

std::optional<Value> read_service(const Op& op, std::wstring* error)
{
    unique_sc svc = open_service(op.key, SERVICE_QUERY_CONFIG, error);
    if (!svc)
        return std::nullopt;
    DWORD needed = 0;
    QueryServiceConfigW(svc.get(), nullptr, 0, &needed);
    std::vector<BYTE> buf(needed ? needed : sizeof(QUERY_SERVICE_CONFIGW));
    auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if (!QueryServiceConfigW(svc.get(), cfg, static_cast<DWORD>(buf.size()), &needed)) {
        fail(error, win32_error_text(GetLastError()));
        return std::nullopt;
    }
    switch (cfg->dwStartType) {
    case SERVICE_AUTO_START: {
        SERVICE_DELAYED_AUTO_START_INFO delayed{};
        DWORD n = 0;
        const bool is_delayed = QueryServiceConfig2W(svc.get(), SERVICE_CONFIG_DELAYED_AUTO_START_INFO, reinterpret_cast<BYTE*>(&delayed),
                                                     sizeof(delayed), &n) &&
                                delayed.fDelayedAutostart;
        return Value::of_text(is_delayed ? L"delayed-auto" : L"auto");
    }
    case SERVICE_DEMAND_START:
        return Value::of_text(L"manual");
    case SERVICE_DISABLED:
        return Value::of_text(L"disabled");
    case SERVICE_BOOT_START:
        return Value::of_text(L"boot");
    default:
        return Value::of_text(L"system");
    }
}

bool write_service(const Op& op, const Value& v, std::wstring* error)
{
    DWORD start = 0;
    if (v.text == L"auto" || v.text == L"delayed-auto")
        start = SERVICE_AUTO_START;
    else if (v.text == L"manual")
        start = SERVICE_DEMAND_START;
    else if (v.text == L"disabled")
        start = SERVICE_DISABLED;
    else
        return fail(error, L"tipo di avvio non gestito: " + v.text);
    {
        unique_sc svc = open_service(op.key, SERVICE_CHANGE_CONFIG | SERVICE_QUERY_CONFIG, error);
        if (!svc)
            return false;
        if (!ChangeServiceConfigW(svc.get(), SERVICE_NO_CHANGE, start, SERVICE_NO_CHANGE, nullptr, nullptr, nullptr, nullptr, nullptr,
                                  nullptr, nullptr))
            return fail(error, win32_error_text(GetLastError()));
        if (start == SERVICE_AUTO_START) {
            SERVICE_DELAYED_AUTO_START_INFO delayed{ v.text == L"delayed-auto" };
            if (!ChangeServiceConfig2W(svc.get(), SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &delayed))
                return fail(error, win32_error_text(GetLastError()));
        }
    }
    // The running state follows the start type: disabled means stopped now, automatic means running.
    unsigned long e = 0;
    if (start == SERVICE_DISABLED)
        stop_service(op.key.c_str(), 20000, &e);
    else if (start == SERVICE_AUTO_START)
        start_service(op.key.c_str(), 20000, &e);
    return true;
}

// ---------------------------------------------------------------- commands
std::optional<Value> read_hibernation()
{
    SYSTEM_POWER_CAPABILITIES caps{};
    if (!GetPwrCapabilities(&caps))
        return std::nullopt;
    return Value::of_text(caps.SystemS4 && caps.HiberFilePresent ? L"on" : L"off");
}

// Errors of the system tools with a known cause, explained with what to do.
const wchar_t* known_tool_error(const wchar_t* exe, unsigned long code)
{
    // DISM, 0x800F0975 and 0x800F0978: "This operation is not supported when reserved storage is in
    // use. Please wait for any servicing operations to complete and then try again later."
    if (_wcsicmp(exe, L"dism.exe") == 0 && (code == 0x800F0975ul || code == 0x800F0978ul))
        return L"Windows sta usando lo spazio riservato per un aggiornamento in corso o appena installato, e finché non ha "
               L"finito non permette di cambiarlo. Installa gli aggiornamenti in sospeso, riavvia il PC (riavvia, non spegnere), "
               L"aspetta qualche minuto e riprova.";
    return nullptr;
}

// Exit codes that are HRESULTs (DISM) in hex, like Windows shows them; the others in decimal.
std::wstring exit_code_text(unsigned long code)
{
    return (code & 0x80000000ul) ? std::format(L"0x{:08X}", code) : std::to_wstring(code);
}

// The tool's own explanation: the last meaningful paragraph of its output (DISM wraps long
// messages over several lines), without DISM's banner, the error code and the "log file" line.
std::wstring tool_message(const std::wstring& output)
{
    std::wstring best, paragraph;
    auto finish = [&] {
        if (!paragraph.empty() && !paragraph.starts_with(L"The DISM log file") && !paragraph.starts_with(L"Deployment Image Servicing")
            && !paragraph.starts_with(L"Version:") && !paragraph.starts_with(L"Image Version:") && !paragraph.starts_with(L"Error: "))
            best = paragraph;
        paragraph.clear();
    };
    size_t start = 0;
    while (start <= output.size()) {
        size_t end = output.find(L'\n', start);
        if (end == std::wstring::npos)
            end = output.size();
        std::wstring line = output.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' '))
            line.pop_back();
        while (!line.empty() && line.front() == L' ')
            line.erase(line.begin());
        if (line.empty()) {
            finish();
            continue;
        }
        paragraph += (paragraph.empty() ? L"" : L" ") + line;
    }
    finish();
    return best;
}

bool run_tool(const wchar_t* exe, const std::wstring& args, unsigned long timeout_ms, std::wstring* error, std::string* output = nullptr)
{
    const auto path = find_program(exe);
    if (path.empty())
        return fail(error, std::wstring(exe) + L" non trovato");
    const ProcessResult r = run_hidden(path, args, timeout_ms);
    if (output)
        *output = r.output;
    if (!r.started)
        return fail(error, std::wstring(exe) + L" non parte");
    if (r.timed_out)
        return fail(error, std::wstring(exe) + L" non ha finito in tempo");
    if (r.exit_code == ERROR_ELEVATION_REQUIRED)
        return fail(error, L"serve amministratore");
    if (r.exit_code != 0) {
        if (const wchar_t* known = known_tool_error(exe, r.exit_code))
            return fail(error, known);
        const std::wstring text = tool_message(to_wide(r.output));
        return fail(error, std::format(L"{} è terminato con il codice {}{}", exe, exit_code_text(r.exit_code), text.empty() ? L"" : L": " + text));
    }
    return true;
}

std::optional<Value> read_reserved_storage(std::wstring* error)
{
    std::string out;
    if (!run_tool(L"dism.exe", L"/English /Online /Get-ReservedStorageState", 120000, error, &out))
        return std::nullopt;
    if (out.find("Reserved storage is enabled") != std::string::npos)
        return Value::of_text(L"on");
    if (out.find("Reserved storage is disabled") != std::string::npos)
        return Value::of_text(L"off");
    fail(error, L"risposta di DISM non riconosciuta");
    return std::nullopt;
}

std::optional<Value> read_trim()
{
    DWORD v = 0, size = sizeof(v);
    const LSTATUS st = RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"DisableDeleteNotification",
                                    RRF_RT_REG_DWORD, nullptr, &v, &size);
    if (st == ERROR_FILE_NOT_FOUND)
        return Value::of_text(L"on");
    if (st != ERROR_SUCCESS)
        return std::nullopt;
    return Value::of_text(v == 0 ? L"on" : L"off");
}

// ---------------------------------------------------------------- power
std::optional<GUID> parse_guid(const std::wstring& text)
{
    GUID g{};
    const std::wstring braced = L"{" + text + L"}";
    if (FAILED(CLSIDFromString(braced.c_str(), &g)))
        return std::nullopt;
    return g;
}

std::wstring guid_text(const GUID& g)
{
    return std::format(L"{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", g.Data1, g.Data2, g.Data3, g.Data4[0],
                       g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}

std::optional<GUID> active_scheme()
{
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) != ERROR_SUCCESS || !active)
        return std::nullopt;
    const GUID g = *active;
    LocalFree(active);
    return g;
}

struct PowerTarget {
    GUID scheme, subgroup, setting;
    bool ac = true;
};

std::optional<PowerTarget> power_target(const Op& op)
{
    const size_t a = op.key.find(L'/');
    const size_t b = a == std::wstring::npos ? a : op.key.find(L'/', a + 1);
    if (b == std::wstring::npos)
        return std::nullopt;
    const auto scheme = parse_guid(op.key.substr(0, a));
    const auto sub = parse_guid(op.key.substr(a + 1, b - a - 1));
    const auto setting = parse_guid(op.key.substr(b + 1));
    if (!scheme || !sub || !setting || (op.name != L"ac" && op.name != L"dc"))
        return std::nullopt;
    return PowerTarget{ *scheme, *sub, *setting, op.name == L"ac" };
}

// ---------------------------------------------------------------- display
std::optional<DEVMODEW> current_mode(const std::wstring& device)
{
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsW(device.c_str(), ENUM_CURRENT_SETTINGS, &dm))
        return std::nullopt;
    return dm;
}

bool write_refresh(const std::wstring& device, unsigned long hz, std::wstring* error)
{
    auto cur = current_mode(device);
    if (!cur)
        return fail(error, L"lo schermo non risponde (" + device + L")");
    bool offered = false;
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    for (DWORD i = 0; EnumDisplaySettingsW(device.c_str(), i, &mode); ++i)
        if (mode.dmPelsWidth == cur->dmPelsWidth && mode.dmPelsHeight == cur->dmPelsHeight && mode.dmBitsPerPel == cur->dmBitsPerPel &&
            mode.dmDisplayFrequency == hz)
            offered = true;
    if (!offered)
        return fail(error, std::format(L"lo schermo non offre {} Hz alla risoluzione attuale", hz));
    DEVMODEW dm = *cur;
    dm.dmDisplayFrequency = hz;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
    const LONG rc = ChangeDisplaySettingsExW(device.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY, nullptr);
    if (rc != DISP_CHANGE_SUCCESSFUL)
        return fail(error, std::format(L"Windows ha rifiutato la modalità (codice {})", rc));
    return true;
}

// Absent: removed for every user and deprovisioned. Present again: never winget's msstore source
// (it may have been removed on purpose); the Microsoft Store itself comes back with wsreset -i,
// the other apps from their page in the Store, where the user presses «Ottieni».
bool write_appx(const std::wstring& family, bool present, std::wstring* error)
{
    if (!present) {
        const std::wstring e = remove_package_everywhere(family, {}, [](const std::wstring&) {});
        return e.empty() || fail(error, e);
    }
    if (package_present_anywhere(family).value_or(false))
        return true;
    const bool store = family.rfind(L"Microsoft.WindowsStore_", 0) == 0;
    if (store) {
        if (!run_tool(L"wsreset.exe", L"-i", 60000, error))
            return false;
        // wsreset -i installs in the background: up to three minutes.
        for (int i = 0; i < 90; ++i) {
            if (package_present_anywhere(family).value_or(false))
                return true;
            Sleep(2000);
        }
        return fail(error, L"il Microsoft Store si sta ancora reinstallando: tra qualche minuto premi «Ricarica»");
    }
    if (!store_app_installed())
        return fail(error, L"per rimetterla serve il Microsoft Store, che non c'è: rimetti prima lo Store (Debloat › Sistema e aggiornamenti › "
                           L"«Togli il Microsoft Store», interruttore spento) e riprova");
    if (!open_store_page(family))
        return fail(error, L"non riesco ad aprire la pagina dell'app nel Microsoft Store");
    return fail(error, L"ho aperto la sua pagina nel Microsoft Store: premi «Ottieni», poi «Ricarica» nell'app");
}

} // namespace

std::optional<Value> SystemBackend::read(const Op& op, std::wstring* error)
{
    switch (op.type) {
    case OpType::RegistryValue:
        return read_registry_value(op, error);
    case OpType::RegistryKey:
        return read_registry_key(op, error);
    case OpType::Service:
        return read_service(op, error);
    case OpType::Hibernation: {
        auto v = read_hibernation();
        if (!v)
            fail(error, L"stato dell'ibernazione non leggibile");
        return v;
    }
    case OpType::ReservedStorage:
        return read_reserved_storage(error);
    case OpType::Trim: {
        auto v = read_trim();
        if (!v)
            fail(error, L"stato del TRIM non leggibile");
        return v;
    }
    case OpType::PowerScheme: {
        const auto g = active_scheme();
        if (!g) {
            fail(error, L"piano energetico attivo non leggibile");
            return std::nullopt;
        }
        return Value::of_text(guid_text(*g));
    }
    case OpType::PowerSetting: {
        const auto t = power_target(op);
        if (!t) {
            fail(error, L"impostazione di risparmio energia non valida");
            return std::nullopt;
        }
        DWORD value = 0;
        const DWORD rc = t->ac ? PowerReadACValueIndex(nullptr, &t->scheme, &t->subgroup, &t->setting, &value)
                               : PowerReadDCValueIndex(nullptr, &t->scheme, &t->subgroup, &t->setting, &value);
        if (rc != ERROR_SUCCESS) {
            fail(error, win32_error_text(rc));
            return std::nullopt;
        }
        return Value::of_text(std::to_wstring(value));
    }
    case OpType::DisplayRefresh: {
        const auto dm = current_mode(op.key);
        if (!dm) {
            fail(error, L"lo schermo non risponde (" + op.key + L")");
            return std::nullopt;
        }
        return Value::of_text(std::to_wstring(dm->dmDisplayFrequency));
    }
    case OpType::Appx: {
        std::wstring why;
        const auto present = package_present_anywhere(op.key, &why);
        if (!present) {
            fail(error, why.empty() ? std::wstring(L"pacchetti dello Store non leggibili") : why);
            return std::nullopt;
        }
        return Value::of_text(*present ? L"present" : L"absent");
    }
    case OpType::ScheduledTask: {
        std::wstring why;
        const auto v = scheduled_task_state(op.key, &why);
        if (!v) {
            fail(error, why);
            return std::nullopt;
        }
        return Value::of_text(*v);
    }
    case OpType::DesktopApp: {
        std::wstring why;
        const auto v = desktop_app_present(op.key, &why);
        if (!v) {
            fail(error, why);
            return std::nullopt;
        }
        return Value::of_text(*v ? L"present" : L"absent");
    }
    case OpType::AppSetting: {
        std::wstring why;
        const auto v = read_app_bool(op.key, op.name, &why);
        if (!v) {
            fail(error, why);
            return std::nullopt;
        }
        return v->present ? Value::of_text(v->value ? L"true" : L"false") : Value::absent();
    }
    case OpType::WingetSource: {
        std::wstring why;
        const auto present = winget_source_present(op.key, &why);
        if (!present) {
            fail(error, why);
            return std::nullopt;
        }
        return Value::of_text(*present ? L"present" : L"absent");
    }
    case OpType::SystemProtection: {
        bool denied = false;
        const auto on = system_protection_on(op.key, &denied);
        if (!on) {
            fail(error, denied ? L"serve amministratore" : L"stato della Protezione sistema non leggibile");
            return std::nullopt;
        }
        return Value::of_text(*on ? L"on" : L"off");
    }
    }
    fail(error, L"operazione sconosciuta");
    return std::nullopt;
}

bool SystemBackend::write(const Op& op, const Value& v, std::wstring* error)
{
    switch (op.type) {
    case OpType::RegistryValue:
        return write_registry_value(op, v, error);
    case OpType::RegistryKey:
        return write_registry_key(op, v, error);
    case OpType::Service:
        return write_service(op, v, error);
    case OpType::Hibernation:
        return run_tool(L"powercfg.exe", v.text == L"on" ? L"/hibernate on" : L"/hibernate off", 60000, error);
    case OpType::ReservedStorage:
        return run_tool(L"dism.exe", v.text == L"on" ? L"/English /Online /Set-ReservedStorageState /State:Enabled"
                                                     : L"/English /Online /Set-ReservedStorageState /State:Disabled",
                        300000, error);
    case OpType::Trim:
        return run_tool(L"fsutil.exe", v.text == L"on" ? L"behavior set DisableDeleteNotify NTFS 0" : L"behavior set DisableDeleteNotify NTFS 1",
                        30000, error);
    case OpType::PowerScheme: {
        const auto g = parse_guid(v.text);
        if (!g)
            return fail(error, L"piano energetico non valido");
        const DWORD rc = PowerSetActiveScheme(nullptr, &*g);
        return rc == ERROR_SUCCESS || fail(error, win32_error_text(rc));
    }
    case OpType::PowerSetting: {
        const auto t = power_target(op);
        if (!t)
            return fail(error, L"impostazione di risparmio energia non valida");
        const DWORD value = std::wcstoul(v.text.c_str(), nullptr, 10);
        DWORD rc = t->ac ? PowerWriteACValueIndex(nullptr, &t->scheme, &t->subgroup, &t->setting, value)
                         : PowerWriteDCValueIndex(nullptr, &t->scheme, &t->subgroup, &t->setting, value);
        if (rc != ERROR_SUCCESS)
            return fail(error, win32_error_text(rc));
        // A change to the active scheme takes effect when the scheme is set again.
        if (const auto active = active_scheme(); active && IsEqualGUID(*active, t->scheme))
            rc = PowerSetActiveScheme(nullptr, &t->scheme);
        return rc == ERROR_SUCCESS || fail(error, win32_error_text(rc));
    }
    case OpType::DisplayRefresh:
        return write_refresh(op.key, std::wcstoul(v.text.c_str(), nullptr, 10), error);
    case OpType::SystemProtection:
        return set_system_protection(op.key, v.text == L"on", error);
    case OpType::Appx:
        return write_appx(op.key, v.text == L"present", error);
    case OpType::WingetSource:
        return winget_source_set(op.key, v.text == L"present", error);
    case OpType::AppSetting:
        return write_app_bool(op.key, op.name, AppBool{ v.present, v.text == L"true" }, error);
    case OpType::ScheduledTask:
        return set_scheduled_task_enabled(op.key, v.text == L"enabled", error);
    case OpType::DesktopApp:
        if (v.text == L"absent")
            return remove_desktop_app(op.key, error);
        if (desktop_app_present(op.key, nullptr).value_or(false))
            return true;
        return reinstall_desktop_app(op.key, error);
    }
    return fail(error, L"operazione sconosciuta");
}

bool SystemBackend::key_exists(const std::wstring& hive, const std::wstring& key)
{
    HKEY root = root_of(hive);
    if (!root)
        return false;
    wil::unique_hkey k;
    const LSTATUS st = RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k);
    return st != ERROR_FILE_NOT_FOUND;  // access denied: it exists
}

namespace {

// explorer.exe processes of this session.
std::vector<DWORD> explorer_processes()
{
    std::vector<DWORD> out;
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    wil::unique_handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap)
        return out;
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap.get(), &pe); ok; ok = Process32NextW(snap.get(), &pe)) {
        DWORD s = 0;
        if (_wcsicmp(pe.szExeFile, L"explorer.exe") == 0 && ProcessIdToSessionId(pe.th32ProcessID, &s) && s == session)
            out.push_back(pe.th32ProcessID);
    }
    return out;
}

bool token_is_elevated(HANDLE token)
{
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) && elevation.TokenIsElevated;
}

// User SID of a token, as bytes.
std::vector<BYTE> token_user(HANDLE token)
{
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buf(size);
    if (!size || !GetTokenInformation(token, TokenUser, buf.data(), size, &size))
        return {};
    const PSID sid = reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid;
    const BYTE* p = static_cast<const BYTE*>(sid);
    return std::vector<BYTE>(p, p + GetLengthSid(sid));
}

// A primary token with the user's normal (not elevated) rights, taken from another process of the
// same user in this session (sihost.exe first). The linked token of this elevated process cannot be
// used: without SeTcbPrivilege Windows returns it at identification level only.
wil::unique_handle unelevated_user_token(std::wstring* source)
{
    wil::unique_handle own;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &own))
        return {};
    const std::vector<BYTE> me = token_user(own.get());
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    if (me.empty())
        return {};

    struct Candidate {
        DWORD pid;
        std::wstring name;
        int rank;
    };
    std::vector<Candidate> candidates;
    wil::unique_handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap)
        return {};
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap.get(), &pe); ok; ok = Process32NextW(snap.get(), &pe)) {
        DWORD s = 0;
        if (pe.th32ProcessID == GetCurrentProcessId() || !ProcessIdToSessionId(pe.th32ProcessID, &s) || s != session)
            continue;
        int rank = 3;
        if (_wcsicmp(pe.szExeFile, L"sihost.exe") == 0)
            rank = 0;
        else if (_wcsicmp(pe.szExeFile, L"ctfmon.exe") == 0)
            rank = 1;
        else if (_wcsicmp(pe.szExeFile, L"taskhostw.exe") == 0 || _wcsicmp(pe.szExeFile, L"RuntimeBroker.exe") == 0)
            rank = 2;
        candidates.push_back({ pe.th32ProcessID, pe.szExeFile, rank });
    }
    std::ranges::stable_sort(candidates, {}, &Candidate::rank);

    for (const auto& c : candidates) {
        wil::unique_handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, c.pid));
        wil::unique_handle token;
        if (!process || !OpenProcessToken(process.get(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY, &token))
            continue;
        if (token_is_elevated(token.get()) || token_user(token.get()) != me)
            continue;
        wil::unique_handle primary;
        if (!DuplicateTokenEx(token.get(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID,
                              nullptr, SecurityImpersonation, TokenPrimary, &primary))
            continue;
        if (source)
            *source = c.name;
        return primary;
    }
    return {};
}

std::wstring explorer_path()
{
    wchar_t windows[MAX_PATH] = {};
    GetWindowsDirectoryW(windows, MAX_PATH);
    return std::wstring(windows) + L"\\explorer.exe";
}

bool start_explorer_with(HANDLE token, std::wstring* error)
{
    wchar_t windows[MAX_PATH] = {};
    GetWindowsDirectoryW(windows, MAX_PATH);
    const std::wstring exe = explorer_path();
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    const BOOL ok = token ? CreateProcessWithTokenW(token, 0, exe.c_str(), nullptr, 0, nullptr, windows, &si, &pi)
                          : CreateProcessW(exe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, windows, &si, &pi);
    if (!ok) {
        if (error)
            *error = win32_error_text(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool wait_for_explorer(int milliseconds)
{
    for (int waited = 0; waited < milliseconds; waited += 250) {
        Sleep(250);
        if (!explorer_processes().empty())
            return true;
    }
    return false;
}

} // namespace

bool restart_explorer(std::wstring* details)
{
    auto note = [&](const std::wstring& s) {
        if (details)
            *details += (details->empty() ? L"" : L"; ") + s;
    };
    const bool elevated = [] {
        wil::unique_handle own;
        return OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &own) && token_is_elevated(own.get());
    }();
    // Never close the shell without a sure way to start it again with normal rights.
    std::wstring source;
    wil::unique_handle token;
    if (elevated) {
        token = unelevated_user_token(&source);
        if (!token) {
            note(L"nessun token utente non elevato disponibile: Esplora file non è stato chiuso");
            return false;
        }
    }
    bool closed = false;
    for (DWORD pid : explorer_processes()) {
        wil::unique_handle h(OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid));
        if (h && TerminateProcess(h.get(), 1)) {
            WaitForSingleObject(h.get(), 3000);
            closed = true;
        }
    }
    if (!closed) {
        note(L"non riesco a chiudere Esplora file");
        // If it is not running at all, start it anyway.
        if (!explorer_processes().empty())
            return false;
    }
    // Windows often starts the shell again by itself.
    if (wait_for_explorer(3000)) {
        note(L"riavviato da Windows");
        return true;
    }
    std::wstring error;
    if (start_explorer_with(token.get(), &error) && wait_for_explorer(5000)) {
        note(elevated ? L"riavviato con i diritti di " + source : L"riavviato");
        return true;
    }
    note(L"avvio non riuscito" + (error.empty() ? std::wstring() : L" (" + error + L")"));
    // Last resort: a desktop is better than none, even with this process's rights.
    if (elevated && start_explorer_with(nullptr, &error) && wait_for_explorer(5000)) {
        note(L"riavviato come amministratore (ultima possibilità)");
        return true;
    }
    return false;
}

} // namespace md
