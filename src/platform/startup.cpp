#include "platform/startup.h"

#include "platform/registry.h"
#include "platform/system_ops.h"

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <format>

namespace md {
namespace {

using tweaks::StartupEntry;
using tweaks::StartupSource;

constexpr const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kAppData = L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\SystemAppData";
constexpr const wchar_t* kPackages =
    L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages";

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring expand(const std::wstring& s)
{
    const DWORD n = ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
    if (n == 0)
        return s;
    std::wstring out(n, L'\0');
    ExpandEnvironmentStringsW(s.c_str(), out.data(), n);
    out.resize(n - 1);
    return out;
}

std::wstring windows_folder()
{
    wchar_t dir[MAX_PATH] = {};
    GetWindowsDirectoryW(dir, MAX_PATH);
    return lower(dir) + L"\\";
}

// FileDescription and CompanyName of a program.
void read_version_info(StartupEntry& e)
{
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(e.program.c_str(), &ignored);
    if (size == 0)
        return;
    std::vector<uint8_t> data(size);
    if (!GetFileVersionInfoW(e.program.c_str(), 0, size, data.data()))
        return;
    struct Translation {
        WORD language, codepage;
    }* tr = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len) || len < sizeof(Translation))
        return;
    auto text = [&](const wchar_t* field) -> std::wstring {
        wchar_t* value = nullptr;
        UINT n = 0;
        const std::wstring path = std::format(L"\\StringFileInfo\\{:04x}{:04x}\\{}", tr->language, tr->codepage, field);
        if (!VerQueryValueW(data.data(), path.c_str(), reinterpret_cast<void**>(&value), &n) || !value || n == 0)
            return {};
        std::wstring s(value);
        while (!s.empty() && std::iswspace(s.back()))
            s.pop_back();
        return s;
    };
    e.description = text(L"FileDescription");
    e.publisher = text(L"CompanyName");
}

void finish_entry(StartupEntry& e, SystemBackend& backend, const std::wstring& windows)
{
    if (e.program.empty())
        e.program = expand(tweaks::program_of_command(e.command));
    if (!e.program.empty()) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(e.program, ec))
            read_version_info(e);
        e.windows_component = lower(e.program).rfind(windows, 0) == 0;
    }
    std::wstring error;
    const auto v = backend.read(e.approval, &error);
    e.enabled = tweaks::startup_enabled(e.source, v.value_or(tweaks::Value::absent()), &e.policy);
}

void add_run(std::vector<StartupEntry>& out, HKEY root, REGSAM view, StartupSource source, const wchar_t* prefix)
{
    wil::unique_hkey key;
    if (RegOpenKeyExW(root, kRun, 0, KEY_READ | view, &key) != ERROR_SUCCESS)
        return;
    for (DWORD i = 0;; ++i) {
        wchar_t name[16384];
        DWORD name_len = static_cast<DWORD>(std::size(name));
        DWORD type = 0, size = 0;
        LSTATUS st = RegEnumValueW(key.get(), i, name, &name_len, nullptr, &type, nullptr, &size);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st != ERROR_SUCCESS && st != ERROR_MORE_DATA)
            break;
        if (type != REG_SZ && type != REG_EXPAND_SZ)
            continue;
        std::vector<wchar_t> data(size / sizeof(wchar_t) + 1, L'\0');
        name_len = static_cast<DWORD>(std::size(name));
        DWORD bytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
        if (RegEnumValueW(key.get(), i, name, &name_len, nullptr, &type, reinterpret_cast<BYTE*>(data.data()), &bytes) != ERROR_SUCCESS)
            continue;
        StartupEntry e;
        e.source = source;
        e.name = name;
        e.id = std::wstring(prefix) + L"|" + e.name;
        e.command = data.data();
        e.approval = tweaks::startup_approval_op(source, e.name);
        out.push_back(std::move(e));
    }
}

// Target and arguments of a .lnk file.
std::wstring resolve_link(const std::filesystem::path& link, std::wstring& target)
{
    wil::com_ptr_nothrow<IShellLinkW> shell_link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell_link))))
        return {};
    wil::com_ptr_nothrow<IPersistFile> file;
    if (FAILED(shell_link->QueryInterface(IID_PPV_ARGS(&file))) || FAILED(file->Load(link.c_str(), STGM_READ)))
        return {};
    wchar_t path[MAX_PATH] = {};
    wchar_t args[INFOTIPSIZE] = {};
    shell_link->GetPath(path, MAX_PATH, nullptr, SLGP_RAWPATH);
    shell_link->GetArguments(args, INFOTIPSIZE);
    target = expand(path);
    return target.empty() ? std::wstring() : L"\"" + target + L"\"" + (args[0] ? L" " + std::wstring(args) : L"");
}

void add_folder(std::vector<StartupEntry>& out, REFKNOWNFOLDERID folder, StartupSource source, const wchar_t* prefix)
{
    wil::unique_cotaskmem_string dir;
    if (FAILED(SHGetKnownFolderPath(folder, 0, nullptr, &dir)))
        return;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir.get(), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec))
            continue;
        const std::filesystem::path p = it->path();
        if (_wcsicmp(p.filename().c_str(), L"desktop.ini") == 0)
            continue;
        StartupEntry e;
        e.source = source;
        e.name = p.stem().wstring();
        e.id = std::wstring(prefix) + L"|" + p.filename().wstring();
        if (_wcsicmp(p.extension().c_str(), L".lnk") == 0) {
            std::wstring target;
            e.command = resolve_link(p, target);
            e.program = target;
        }
        if (e.command.empty())
            e.command = L"\"" + p.wstring() + L"\"";
        e.approval = tweaks::startup_approval_op(source, p.filename().wstring());
        out.push_back(std::move(e));
    }
}

// Display name of a Store app from its family name ("Name_publisherid"): the DisplayName of the
// installed package, else the last part of the name.
std::wstring store_app_name(const std::wstring& family, const std::vector<std::wstring>& packages)
{
    const size_t us = family.find(L'_');
    const std::wstring name = family.substr(0, us);
    const std::wstring publisher = us == std::wstring::npos ? L"" : family.substr(us + 1);
    for (const auto& full : packages) {
        if (full.rfind(name + L"_", 0) != 0 || (!publisher.empty() && !full.ends_with(L"_" + publisher)))
            continue;
        const auto display = reg::get_string(HKEY_CURRENT_USER, std::wstring(kPackages) + L"\\" + full, L"DisplayName");
        if (!display || display->empty())
            break;
        // "@{...}" is an indirect string already; "ms-resource:X" is a resource of the package.
        std::vector<std::wstring> sources;
        if ((*display)[0] == L'@') {
            sources.push_back(*display);
        } else if (display->rfind(L"ms-resource:", 0) == 0) {
            const std::wstring rest = display->substr(12);
            if (rest.rfind(L"//", 0) == 0)
                sources.push_back(L"@{" + full + L"?ms-resource:" + rest + L"}");
            else if (rest.rfind(L"/", 0) == 0)
                sources.push_back(L"@{" + full + L"?ms-resource://" + name + rest + L"}");
            else {
                sources.push_back(L"@{" + full + L"?ms-resource://" + name + L"/Resources/" + rest + L"}");
                sources.push_back(L"@{" + full + L"?ms-resource://" + name + L"/" + rest + L"}");
            }
        } else {
            return *display;
        }
        for (const auto& src : sources) {
            wchar_t text[512] = {};
            if (SUCCEEDED(SHLoadIndirectString(src.c_str(), text, static_cast<UINT>(std::size(text)), nullptr)) && text[0])
                return text;
        }
        break;
    }
    const size_t dot = name.rfind(L'.');
    return dot == std::wstring::npos ? name : name.substr(dot + 1);
}

void add_store(std::vector<StartupEntry>& out)
{
    const auto packages = reg::subkeys(HKEY_CURRENT_USER, kPackages);
    for (const auto& family : reg::subkeys(HKEY_CURRENT_USER, kAppData)) {
        for (const auto& task : reg::subkeys(HKEY_CURRENT_USER, std::wstring(kAppData) + L"\\" + family)) {
            const std::wstring key = family + L"\\" + task;
            if (!reg::get_dword(HKEY_CURRENT_USER, std::wstring(kAppData) + L"\\" + key, L"State"))
                continue;
            StartupEntry e;
            e.source = StartupSource::StoreApp;
            e.name = store_app_name(family, packages);
            e.id = L"store|" + key;
            e.command = family + L" (" + task + L")";
            e.approval = tweaks::startup_approval_op(StartupSource::StoreApp, e.name, key);
            out.push_back(std::move(e));
        }
    }
}

} // namespace

std::vector<tweaks::StartupEntry> read_startup_entries()
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::vector<StartupEntry> out;
    add_run(out, HKEY_CURRENT_USER, 0, StartupSource::RunUser, L"run-user");
    add_run(out, HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, StartupSource::RunMachine, L"run-machine");
    add_run(out, HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, StartupSource::RunMachine32, L"run-machine32");
    add_folder(out, FOLDERID_Startup, StartupSource::FolderUser, L"folder-user");
    add_folder(out, FOLDERID_CommonStartup, StartupSource::FolderCommon, L"folder-common");
    add_store(out);

    SystemBackend backend;
    const std::wstring windows = windows_folder();
    for (auto& e : out)
        finish_entry(e, backend, windows);
    std::sort(out.begin(), out.end(), [](const StartupEntry& a, const StartupEntry& b) {
        return _wcsicmp(a.display_name().c_str(), b.display_name().c_str()) < 0;
    });
    if (SUCCEEDED(com))
        CoUninitialize();
    return out;
}

} // namespace md
