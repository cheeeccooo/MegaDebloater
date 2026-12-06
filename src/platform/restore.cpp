#include "platform/restore.h"

#include "platform/registry.h"
#include "platform/strings.h"
#include "platform/wmi.h"

#include <windows.h>
#include <srrestoreptapi.h>

#include <format>

namespace md {
namespace {

std::wstring lower_text(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(towlower(c));
    return s;
}

} // namespace

std::wstring windows_drive()
{
    wchar_t dir[MAX_PATH] = {};
    GetWindowsDirectoryW(dir, MAX_PATH);
    return std::wstring(dir).substr(0, 2);
}

std::optional<bool> system_protection_on(const std::wstring& drive, bool* access_denied)
{
    if (access_denied)
        *access_denied = false;
    // The protected drives are listed in SPP\Clients, as "...(C%3A)".
    long error = 0;
    const auto clients = reg::get_multi_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SPP\\Clients",
                                               L"{09F7EDC5-294E-4180-AF6A-FB0E6A0E9513}", &error);
    if (!clients) {
        if (error == ERROR_ACCESS_DENIED) {
            if (access_denied)
                *access_denied = true;
            return std::nullopt;
        }
        return error == ERROR_FILE_NOT_FOUND ? std::optional<bool>(false) : std::nullopt;
    }
    const std::wstring needle = L"(" + lower_text(drive.substr(0, 1)) + L"%3a)";
    for (const auto& c : *clients)
        if (lower_text(c).find(needle) != std::wstring::npos)
            return true;
    return false;
}

bool set_system_protection(const std::wstring& drive, bool on, std::wstring* error)
{
    long rv = -1;
    const long hr = wmi_call_static(L"root\\default", L"SystemRestore", on ? L"Enable" : L"Disable", { { L"Drive", drive.substr(0, 2) + L"\\" } }, &rv);
    if (hr < 0 || rv != 0) {
        if (error)
            *error = hr < 0 ? std::format(L"WMI SystemRestore non risponde (0x{:08x})", static_cast<unsigned long>(hr))
                            : std::format(L"Windows ha rifiutato la richiesta (codice {})", rv);
        return false;
    }
    return true;
}

RestorePointResult create_restore_point(const std::wstring& description)
{
    RestorePointResult r;
    HMODULE lib = LoadLibraryExW(L"srclient.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    using SetFn = BOOL(WINAPI*)(PRESTOREPOINTINFOW, PSTATEMGRSTATUS);
    const auto set_point = lib ? reinterpret_cast<SetFn>(GetProcAddress(lib, "SRSetRestorePointW")) : nullptr;
    if (!set_point) {
        r.error = L"la funzione dei punti di ripristino di Windows non è disponibile (srclient.dll)";
        if (lib)
            FreeLibrary(lib);
        return r;
    }

    RESTOREPOINTINFOW info{};
    info.dwEventType = BEGIN_SYSTEM_CHANGE;
    info.dwRestorePtType = MODIFY_SETTINGS;
    const std::wstring text = (L"MegaDebloater: " + description).substr(0, MAX_DESC_W - 1);
    wcsncpy_s(info.szDescription, text.c_str(), _TRUNCATE);
    STATEMGRSTATUS status{};
    if (!set_point(&info, &status)) {
        switch (status.nStatus) {
        case ERROR_SERVICE_DISABLED:
            r.error = L"la Protezione sistema è spenta";
            break;
        case ERROR_DISK_FULL:
            r.error = L"non c'è abbastanza spazio per il punto di ripristino";
            break;
        case ERROR_TIMEOUT:
            r.error = L"Windows non ha risposto in tempo";
            break;
        default:
            r.error = L"Windows non l'ha creato: " + win32_error_text(status.nStatus);
        }
        FreeLibrary(lib);
        return r;
    }
    r.created = true;
    r.sequence = status.llSequenceNumber;
    info.dwEventType = END_SYSTEM_CHANGE;
    info.llSequenceNumber = status.llSequenceNumber;
    STATEMGRSTATUS end_status{};
    set_point(&info, &end_status);
    FreeLibrary(lib);

    // Verified only when Windows lists it: the whole list is read and compared here (the provider
    // does not filter reliably), a few times because the list can lag behind the creation.
    // Recognized by its sequence number or, failing that, by its description among the newest points.
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (attempt)
            Sleep(1000);
        const WmiResult list = wmi_query(L"root\\default", L"SELECT SequenceNumber, Description, CreationTime FROM SystemRestore");
        if (!list.ok()) {
            r.error = std::format(L"creato, ma non riesco a verificarlo (WMI 0x{:08x})", static_cast<unsigned long>(list.hr));
            continue;
        }
        int64_t newest = -1;
        std::wstring newest_text;
        for (const auto& row : list.rows) {
            const int64_t seq = row.i64(L"SequenceNumber").value_or(-1);
            if (seq > newest) {
                newest = seq;
                newest_text = row.str(L"Description");
            }
            if (seq == r.sequence)
                r.verified = true;
        }
        if (!r.verified && newest > 0 && newest >= r.sequence && newest_text == text)
            r.verified = true;
        r.details = std::format(L"numero restituito {}, {} punti nell'elenco, il più recente {} «{}»", r.sequence, list.rows.size(), newest,
                                newest_text);
        if (r.verified) {
            r.error.clear();
            return r;
        }
        // Windows accepts the request but skips the point when another one is too recent.
        r.error = L"Windows ha accettato la richiesta ma il punto non compare nell'elenco";
    }
    return r;
}

} // namespace md
