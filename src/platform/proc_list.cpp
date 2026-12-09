#include "platform/proc_list.h"

#include "platform/startup.h"

#include <windows.h>
#include <appmodel.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <softpub.h>
#include <taskschd.h>
#include <wintrust.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <cwctype>
#include <format>
#include <functional>

namespace md {
namespace {

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

// SYSTEM_PROCESS_INFORMATION as the kernel fills it (winternl.h shows only a part of it).
struct ProcessInfo {
    ULONG NextEntryOffset;
    ULONG NumberOfThreads;
    LARGE_INTEGER WorkingSetPrivateSize;
    ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime;
    USHORT NameLength;
    USHORT NameMaximumLength;
    PWSTR NameBuffer;
    LONG BasePriority;
    HANDLE UniqueProcessId;
    HANDLE InheritedFromUniqueProcessId;
    ULONG HandleCount;
    ULONG SessionId;
    ULONG_PTR UniqueProcessKey;
    SIZE_T PeakVirtualSize;
    SIZE_T VirtualSize;
    ULONG PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage;
    SIZE_T QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage;
    SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage;
    SIZE_T PeakPagefileUsage;
    SIZE_T PrivatePageCount;
    LARGE_INTEGER ReadOperationCount;
    LARGE_INTEGER WriteOperationCount;
    LARGE_INTEGER OtherOperationCount;
    LARGE_INTEGER ReadTransferCount;
    LARGE_INTEGER WriteTransferCount;
    LARGE_INTEGER OtherTransferCount;
};

using NtQuerySystemInformationFn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);
constexpr ULONG kSystemProcessInformation = 5;
constexpr LONG kStatusInfoLengthMismatch = static_cast<LONG>(0xC0000004L);

std::vector<unsigned char> query_processes()
{
    static const auto query =
        reinterpret_cast<NtQuerySystemInformationFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    std::vector<unsigned char> buf;
    if (!query)
        return buf;
    ULONG size = 512 * 1024;
    for (int attempt = 0; attempt < 6; ++attempt) {
        buf.resize(size);
        ULONG needed = 0;
        const LONG status = query(kSystemProcessInformation, buf.data(), size, &needed);
        if (status == kStatusInfoLengthMismatch) {
            size = std::max(size * 2, needed + 64 * 1024);
            continue;
        }
        if (status < 0)
            buf.clear();
        return buf;
    }
    buf.clear();
    return buf;
}

// Processes with a visible window on the desktop (not the hidden windows of suspended apps).
std::set<uint32_t> processes_with_windows()
{
    std::set<uint32_t> pids;
    EnumWindows(
        [](HWND hwnd, LPARAM param) -> BOOL {
            if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) || GetWindowTextLengthW(hwnd) == 0)
                return TRUE;
            DWORD cloaked = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            reinterpret_cast<std::set<uint32_t>*>(param)->insert(pid);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&pids));
    return pids;
}

using unique_sc = wil::unique_any<SC_HANDLE, decltype(&CloseServiceHandle), CloseServiceHandle>;

// The program of a service command line: the quoted part, or up to ".exe".
std::wstring program_of(const std::wstring& command)
{
    std::wstring c = command;
    while (!c.empty() && c.front() == L' ')
        c.erase(c.begin());
    if (!c.empty() && c.front() == L'"') {
        const size_t end = c.find(L'"', 1);
        return c.substr(1, end == std::wstring::npos ? std::wstring::npos : end - 1);
    }
    const size_t exe = lower(c).find(L".exe");
    return exe == std::wstring::npos ? c : c.substr(0, exe + 4);
}

std::wstring read_start_type(SC_HANDLE scm, const std::wstring& name, std::wstring* binary)
{
    unique_sc svc(OpenServiceW(scm, name.c_str(), SERVICE_QUERY_CONFIG));
    if (!svc)
        return {};
    DWORD needed = 0;
    QueryServiceConfigW(svc.get(), nullptr, 0, &needed);
    std::vector<BYTE> buf(needed ? needed : sizeof(QUERY_SERVICE_CONFIGW));
    auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if (!QueryServiceConfigW(svc.get(), cfg, static_cast<DWORD>(buf.size()), &needed))
        return {};
    if (cfg->lpBinaryPathName)
        *binary = program_of(cfg->lpBinaryPathName);
    switch (cfg->dwStartType) {
    case SERVICE_AUTO_START: {
        SERVICE_DELAYED_AUTO_START_INFO delayed{};
        DWORD n = 0;
        const bool is_delayed = QueryServiceConfig2W(svc.get(), SERVICE_CONFIG_DELAYED_AUTO_START_INFO, reinterpret_cast<BYTE*>(&delayed),
                                                     sizeof(delayed), &n) &&
                                delayed.fDelayedAutostart;
        return is_delayed ? L"delayed-auto" : L"auto";
    }
    case SERVICE_DEMAND_START: return L"manual";
    case SERVICE_DISABLED: return L"disabled";
    case SERVICE_BOOT_START: return L"boot";
    default: return L"system";
    }
}

std::wstring expand(const std::wstring& s)
{
    wchar_t buf[2048] = {};
    const DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, 2048);
    return n > 0 && n <= 2048 ? std::wstring(buf) : s;
}

} // namespace

monitor::Sample ProcessReader::read()
{
    monitor::Sample s;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    s.at = static_cast<int64_t>((static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime);
    s.cpus = std::max<DWORD>(1, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    MEMORYSTATUSEX mem{ sizeof(mem) };
    if (GlobalMemoryStatusEx(&mem)) {
        s.ram_total = mem.ullTotalPhys;
        s.ram_available = mem.ullAvailPhys;
    }

    const auto windows = processes_with_windows();
    const auto buf = query_processes();
    std::map<uint32_t, Known> seen;
    for (size_t offset = 0; !buf.empty() && offset + sizeof(ProcessInfo) <= buf.size();) {
        const auto* info = reinterpret_cast<const ProcessInfo*>(buf.data() + offset);
        monitor::Process p;
        p.pid = static_cast<uint32_t>(reinterpret_cast<ULONG_PTR>(info->UniqueProcessId));
        p.parent = static_cast<uint32_t>(reinterpret_cast<ULONG_PTR>(info->InheritedFromUniqueProcessId));
        p.session = info->SessionId;
        p.threads = info->NumberOfThreads;
        p.name = info->NameBuffer && info->NameLength ? std::wstring(info->NameBuffer, info->NameLength / sizeof(wchar_t))
                                                      : (p.pid == 0 ? L"System Idle Process" : L"");
        p.cpu_100ns = static_cast<uint64_t>(info->UserTime.QuadPart + info->KernelTime.QuadPart);
        p.private_bytes = static_cast<uint64_t>(std::max<LONGLONG>(0, info->WorkingSetPrivateSize.QuadPart));
        p.io_bytes = static_cast<uint64_t>(info->ReadTransferCount.QuadPart + info->WriteTransferCount.QuadPart);
        p.created = info->CreateTime.QuadPart;
        p.has_window = windows.count(p.pid) != 0;

        // Path and package: once per process.
        Known k;
        if (const auto it = processes_.find(p.pid); it != processes_.end() && it->second.created == p.created) {
            k = it->second;
        } else if (p.pid > 4) {
            k.created = p.created;
            wil::unique_handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid));
            if (h) {
                wchar_t path[MAX_PATH * 2] = {};
                DWORD size = MAX_PATH * 2;
                if (QueryFullProcessImageNameW(h.get(), 0, path, &size))
                    k.path.assign(path, size);
                wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1] = {};
                UINT32 len = PACKAGE_FAMILY_NAME_MAX_LENGTH + 1;
                if (GetPackageFamilyName(h.get(), &len, family) == ERROR_SUCCESS)
                    k.family = family;
            }
        }
        p.path = k.path;
        p.package_family = k.family;
        seen[p.pid] = std::move(k);
        s.processes.push_back(std::move(p));
        if (info->NextEntryOffset == 0)
            break;
        offset += info->NextEntryOffset;
    }
    processes_ = std::move(seen);

    // Running services and their PID; the start type is read again once a minute.
    unique_sc scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
    if (scm) {
        const ULONGLONG tick = GetTickCount64();
        if (service_start_read_at_ == 0 || tick - service_start_read_at_ > 60000) {
            service_config_.clear();
            service_start_read_at_ = tick;
        }
        DWORD needed = 0, count = 0, resume = 0;
        EnumServicesStatusExW(scm.get(), SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, nullptr, 0, &needed, &count, &resume, nullptr);
        std::vector<BYTE> list(needed + 4096);
        resume = 0;
        if (EnumServicesStatusExW(scm.get(), SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, list.data(), static_cast<DWORD>(list.size()),
                                  &needed, &count, &resume, nullptr)) {
            const auto* items = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(list.data());
            for (DWORD i = 0; i < count; ++i) {
                monitor::Service svc;
                svc.name = items[i].lpServiceName ? items[i].lpServiceName : L"";
                svc.display_name = items[i].lpDisplayName ? items[i].lpDisplayName : L"";
                svc.pid = items[i].ServiceStatusProcess.dwProcessId;
                auto config = service_config_.find(svc.name);
                if (config == service_config_.end()) {
                    ServiceConfig c;
                    c.start = read_start_type(scm.get(), svc.name, &c.binary);
                    config = service_config_.emplace(svc.name, std::move(c)).first;
                }
                svc.start = config->second.start;
                svc.binary = config->second.binary;
                s.services.push_back(std::move(svc));
            }
        }
    }
    return s;
}

monitor::FileFacts read_file_facts(const std::wstring& path, bool check_signature)
{
    monitor::FileFacts f;
    if (path.empty())
        return f;
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (size > 0) {
        std::vector<uint8_t> data(size);
        struct Translation {
            WORD language, codepage;
        }* tr = nullptr;
        UINT len = 0;
        if (GetFileVersionInfoW(path.c_str(), 0, size, data.data()) &&
            VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len) && len >= sizeof(Translation)) {
            auto text = [&](const wchar_t* field) -> std::wstring {
                wchar_t* value = nullptr;
                UINT n = 0;
                const std::wstring key = std::format(L"\\StringFileInfo\\{:04x}{:04x}\\{}", tr->language, tr->codepage, field);
                if (!VerQueryValueW(data.data(), key.c_str(), reinterpret_cast<void**>(&value), &n) || !value || n == 0)
                    return {};
                std::wstring s(value);
                while (!s.empty() && std::iswspace(s.back()))
                    s.pop_back();
                return s;
            };
            f.description = text(L"FileDescription");
            f.company = text(L"CompanyName");
        }
    }
    if (!check_signature)
        return f;
    f.signature_checked = true;
    WINTRUST_FILE_INFO file{ sizeof(file) };
    file.pcwszFilePath = path.c_str();
    WINTRUST_DATA data{ sizeof(data) };
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    if (status == ERROR_SUCCESS) {
        if (CRYPT_PROVIDER_DATA* prov = WTHelperProvDataFromStateData(data.hWVTStateData)) {
            if (CRYPT_PROVIDER_SGNR* signer = WTHelperGetProvSignerFromChain(prov, 0, FALSE, 0); signer && signer->csCertChain > 0) {
                wchar_t name[256] = {};
                if (CertGetNameStringW(signer->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256) > 1)
                    f.signer = name;
            }
        }
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    return f;
}

std::vector<monitor::TaskAction> read_task_actions()
{
    std::vector<monitor::TaskAction> out;
    wil::com_ptr_nothrow<ITaskService> service;
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service))) ||
        FAILED(service->Connect(VARIANT{}, VARIANT{}, VARIANT{}, VARIANT{})))
        return out;
    std::function<void(ITaskFolder*, int)> walk = [&](ITaskFolder* folder, int depth) {
        if (depth > 12)
            return;
        wil::com_ptr_nothrow<IRegisteredTaskCollection> tasks;
        if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, &tasks))) {
            LONG count = 0;
            tasks->get_Count(&count);
            for (LONG i = 1; i <= count; ++i) {
                wil::com_ptr_nothrow<IRegisteredTask> task;
                VARIANT index{};
                index.vt = VT_I4;
                index.lVal = i;
                if (FAILED(tasks->get_Item(index, &task)))
                    continue;
                wil::unique_bstr path;
                VARIANT_BOOL enabled = VARIANT_TRUE;
                task->get_Path(&path);
                task->get_Enabled(&enabled);
                wil::com_ptr_nothrow<ITaskDefinition> def;
                wil::com_ptr_nothrow<IActionCollection> actions;
                if (FAILED(task->get_Definition(&def)) || FAILED(def->get_Actions(&actions)))
                    continue;
                LONG n = 0;
                actions->get_Count(&n);
                for (LONG a = 1; a <= n; ++a) {
                    wil::com_ptr_nothrow<IAction> action;
                    TASK_ACTION_TYPE type{};
                    if (FAILED(actions->get_Item(a, &action)) || FAILED(action->get_Type(&type)) || type != TASK_ACTION_EXEC)
                        continue;
                    wil::com_ptr_nothrow<IExecAction> exec;
                    wil::unique_bstr program;
                    if (FAILED(action->QueryInterface(IID_PPV_ARGS(&exec))) || FAILED(exec->get_Path(&program)) || !program)
                        continue;
                    std::wstring p = program.get();
                    p.erase(std::remove(p.begin(), p.end(), L'"'), p.end());
                    out.push_back({ path ? path.get() : L"", lower(expand(p)), enabled != VARIANT_FALSE });
                }
            }
        }
        wil::com_ptr_nothrow<ITaskFolderCollection> folders;
        if (SUCCEEDED(folder->GetFolders(0, &folders))) {
            LONG count = 0;
            folders->get_Count(&count);
            for (LONG i = 1; i <= count; ++i) {
                wil::com_ptr_nothrow<ITaskFolder> sub;
                VARIANT index{};
                index.vt = VT_I4;
                index.lVal = i;
                if (SUCCEEDED(folders->get_Item(index, &sub)))
                    walk(sub.get(), depth + 1);
            }
        }
    };
    wil::com_ptr_nothrow<ITaskFolder> root;
    wil::unique_bstr root_path(SysAllocString(L"\\"));
    if (SUCCEEDED(service->GetFolder(root_path.get(), &root)))
        walk(root.get(), 0);
    return out;
}

std::set<std::wstring> background_off_families()
{
    std::set<std::wstring> out;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications", 0, KEY_READ, &key) != ERROR_SUCCESS)
        return out;
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD len = 256;
        if (RegEnumKeyExW(key, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        for (const wchar_t* value : { L"DisabledByUser", L"Disabled" }) {
            DWORD v = 0, size = sizeof(v);
            if (RegGetValueW(key, name, value, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS && v == 1) {
                out.insert(lower(name));
                break;
            }
        }
    }
    RegCloseKey(key);
    return out;
}

std::wstring windows_dir_lower()
{
    wchar_t dir[MAX_PATH] = {};
    GetWindowsDirectoryW(dir, MAX_PATH);
    return lower(dir);
}

std::wstring profile_dir_lower()
{
    wil::unique_cotaskmem_string p;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &p)) || !p)
        return {};
    return lower(p.get());
}

MonitorReport read_monitor_report()
{
    MonitorReport r;
    std::wstring error;
    const auto kb = monitor::load_knowledge(&error);
    if (!kb) {
        r.error = error;
        return r;
    }
    monitor::Context ctx;
    ctx.kb = &*kb;
    ctx.windir = windows_dir_lower();
    ctx.profile = profile_dir_lower();
    ctx.self_pid = GetCurrentProcessId();
    ctx.startup = read_startup_entries();
    ctx.tasks = read_task_actions();
    ctx.background_off = background_off_families();
    ProcessReader reader;
    const monitor::Sample first = reader.read();
    Sleep(1000);
    const monitor::Sample now = reader.read();
    for (const auto& p : now.processes) {
        const std::wstring key = lower(p.path);
        if (p.path.empty() || ctx.facts.count(key))
            continue;
        ctx.facts[key] = read_file_facts(p.path, key.rfind(ctx.windir + L"\\", 0) != 0);
    }
    const auto groups = monitor::build_groups(now, &first, ctx);
    r.markdown = monitor::processes_markdown(groups, *kb, now);
    r.json = monitor::processes_json(groups, *kb, now);
    return r;
}

} // namespace md
