#include "platform/programs.h"

#include "core/format.h"
#include "core/tweaks/restore_file.h"
#include "platform/fileops.h"
#include "platform/process.h"
#include "platform/strings.h"
#include "platform/system.h"

#include <windows.h>
#include <sddl.h>
#include <shlobj.h>

#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Management.Deployment.h>
#include <winrt/Windows.Storage.h>

#include <wil/resource.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <mutex>
#include <thread>

namespace md {
namespace {

namespace fs = std::filesystem;
using winrt::Windows::Management::Deployment::PackageManager;

constexpr wchar_t kUninstallKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";

struct ViewPlace {
    UninstallView view;
    HKEY root;
    REGSAM wow;
};
const ViewPlace kViews[] = {
    { UninstallView::Machine64, HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY },
    { UninstallView::Machine32, HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY },
    { UninstallView::User, HKEY_CURRENT_USER, KEY_WOW64_64KEY },
};

std::wstring read_string(HKEY key, const wchar_t* name)
{
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size == 0)
        return {};
    std::wstring s(size / sizeof(wchar_t) + 1, L'\0');
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(s.data()), &size) != ERROR_SUCCESS)
        return {};
    s.resize(wcsnlen(s.c_str(), s.size()));
    return s;
}

std::optional<uint32_t> read_dword(HKEY key, const wchar_t* name)
{
    DWORD type = 0, v = 0, size = sizeof(v);
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&v), &size) != ERROR_SUCCESS || type != REG_DWORD)
        return std::nullopt;
    return v;
}

std::vector<UninstallEntry> read_uninstall_view(const ViewPlace& place, std::wstring* error)
{
    std::vector<UninstallEntry> out;
    wil::unique_hkey root;
    const LSTATUS st = RegOpenKeyExW(place.root, kUninstallKey, 0, KEY_READ | place.wow, root.put());
    if (st != ERROR_SUCCESS) {
        if (st != ERROR_FILE_NOT_FOUND && error)
            *error = std::format(L"Non riesco a leggere i programmi installati ({})", win32_error_text(st));
        return out;
    }
    for (DWORD i = 0;; ++i) {
        wchar_t name[256];
        DWORD len = static_cast<DWORD>(std::size(name));
        const LSTATUS e = RegEnumKeyExW(root.get(), i, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (e == ERROR_NO_MORE_ITEMS)
            break;
        if (e != ERROR_SUCCESS)
            continue;
        wil::unique_hkey k;
        if (RegOpenKeyExW(root.get(), name, 0, KEY_READ | place.wow, k.put()) != ERROR_SUCCESS)
            continue;
        UninstallEntry u;
        u.view = place.view;
        u.key_name = name;
        u.display_name = read_string(k.get(), L"DisplayName");
        u.display_version = read_string(k.get(), L"DisplayVersion");
        u.publisher = read_string(k.get(), L"Publisher");
        u.install_date = read_string(k.get(), L"InstallDate");
        u.install_location = read_string(k.get(), L"InstallLocation");
        u.uninstall_string = read_string(k.get(), L"UninstallString");
        u.quiet_uninstall_string = read_string(k.get(), L"QuietUninstallString");
        u.parent_key_name = read_string(k.get(), L"ParentKeyName");
        u.release_type = read_string(k.get(), L"ReleaseType");
        u.estimated_size_kb = read_dword(k.get(), L"EstimatedSize");
        u.system_component = read_dword(k.get(), L"SystemComponent");
        u.windows_installer = read_dword(k.get(), L"WindowsInstaller");
        u.no_remove = read_dword(k.get(), L"NoRemove");
        out.push_back(std::move(u));
    }
    return out;
}

// Folders whose size would not be the program's own.
bool measurable_folder(const fs::path& p)
{
    std::error_code ec;
    if (p.empty() || !p.is_absolute() || !fs::is_directory(p, ec))
        return false;
    const fs::path rel = p.relative_path();
    if (std::distance(rel.begin(), rel.end()) < 2)  // a drive root or "C:\Program Files"
        return false;
    const std::wstring folded = fold_case(p.wstring());
    for (const wchar_t* bad : { L"\\windows", L"\\program files", L"\\program files (x86)", L"\\programdata", L"\\users" }) {
        const std::wstring b = bad;
        if (folded.size() >= b.size() && folded.compare(folded.size() - b.size(), b.size(), b) == 0)
            return false;
    }
    return true;
}

// The folder of the uninstaller, for programs that do not say where they are installed
// ("C:\Users\x\miniforge3\Uninstall-Miniforge3.exe" -> "C:\Users\x\miniforge3"). Not for shared
// tools (MsiExec, rundll32) nor for installer caches.
std::wstring folder_of_uninstaller(const std::wstring& command)
{
    std::wstring exe;
    if (!command.empty() && command.front() == L'"') {
        const size_t end = command.find(L'"', 1);
        if (end == std::wstring::npos)
            return {};
        exe = command.substr(1, end - 1);
    } else {
        const size_t dot = fold_case(command).find(L".exe");
        if (dot == std::wstring::npos)
            return {};
        exe = command.substr(0, dot + 4);
    }
    const fs::path path(exe);
    if (!path.is_absolute())
        return {};
    const std::wstring folded = fold_case(path.wstring());
    for (const wchar_t* bad : { L"\\windows\\", L"\\package cache\\", L"\\installer\\", L"\\temp\\" })
        if (folded.find(bad) != std::wstring::npos)
            return {};
    return path.parent_path().wstring();
}

uint64_t folder_size(const fs::path& root, const std::atomic<bool>* cancel)
{
    uint64_t total = 0;
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (cancel && cancel->load())
            break;
        const auto& entry = *it;
        std::error_code e2;
        if (entry.is_symlink(e2)) {  // junctions and links: not followed (plan, 7.5)
            it.disable_recursion_pending();
            continue;
        }
        const DWORD attrs = GetFileAttributesW(entry.path().c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
            it.disable_recursion_pending();
            continue;
        }
        if (entry.is_regular_file(e2))
            total += entry.file_size(e2);
    }
    return total;
}

std::vector<PackageEntry> read_packages(std::wstring* error)
{
    std::vector<PackageEntry> out;
    try {
        PackageManager pm;
        for (const auto& pkg : pm.FindPackagesForUser(L"")) {
            PackageEntry e;
            try {
                const auto id = pkg.Id();
                e.full_name = id.FullName().c_str();
                e.family_name = id.FamilyName().c_str();
                const auto v = id.Version();
                e.version = std::format(L"{}.{}.{}.{}", v.Major, v.Minor, v.Build, v.Revision);
                e.framework = pkg.IsFramework();
                e.resource = pkg.IsResourcePackage();
                const auto kind = pkg.SignatureKind();
                e.system = kind == winrt::Windows::ApplicationModel::PackageSignatureKind::System;
                e.store_signed = kind == winrt::Windows::ApplicationModel::PackageSignatureKind::Store;
                if (e.framework || e.resource || e.system) {
                    out.push_back(std::move(e));
                    continue;
                }
                try { e.display_name = pkg.DisplayName().c_str(); } catch (...) {}
                try { e.publisher = pkg.PublisherDisplayName().c_str(); } catch (...) {}
                try { e.location = pkg.InstalledLocation().Path().c_str(); } catch (...) {}
                try {
                    e.installed_utc_ticks = static_cast<int64_t>(winrt::clock::to_file_time(pkg.InstalledDate()).value);
                } catch (...) {}
            } catch (...) {
                continue;
            }
            out.push_back(std::move(e));
        }
    } catch (const winrt::hresult_error& ex) {
        if (error)
            *error = L"Non riesco a leggere le app dello Store: " + std::wstring(ex.message().c_str());
    }
    return out;
}

bool parse_id(const std::wstring& id, const ViewPlace** place, std::wstring& key)
{
    for (const auto& v : kViews) {
        const std::wstring prefix = v.view == UninstallView::Machine64 ? L"HKLM64\\" : v.view == UninstallView::Machine32 ? L"HKLM32\\" : L"HKCU\\";
        if (id.rfind(prefix, 0) == 0) {
            *place = &v;
            key = id.substr(prefix.size());
            return true;
        }
    }
    return false;
}

// Full names of the package installed for any user (needs administrator rights; without them,
// only for this user).
std::vector<std::wstring> installed_full_names(PackageManager& pm, const std::wstring& family, bool* every_user = nullptr)
{
    std::vector<std::wstring> out;
    auto add = [&](const winrt::Windows::ApplicationModel::Package& pkg) {
        const std::wstring full = pkg.Id().FullName().c_str();
        if (std::find(out.begin(), out.end(), full) == out.end())
            out.push_back(full);
    };
    try {
        for (const auto& pkg : pm.FindPackages(family))
            add(pkg);
        if (every_user)
            *every_user = true;
    } catch (const winrt::hresult_error&) {
        for (const auto& pkg : pm.FindPackagesForUser(L"", family))
            add(pkg);
        if (every_user)
            *every_user = false;
    }
    return out;
}

// The provisioned family names, kept for two seconds: the catalog reads many packages in a row.
// nullopt when Windows does not say (it needs administrator rights).
std::optional<std::vector<std::wstring>> provisioned_families(PackageManager& pm, bool fresh = false)
{
    static std::mutex mutex;
    static std::optional<std::vector<std::wstring>> cached;
    static ULONGLONG cached_at = 0;
    std::lock_guard lock(mutex);
    const ULONGLONG now = GetTickCount64();
    if (!fresh && cached_at != 0 && now - cached_at < 2000)
        return cached;
    std::optional<std::vector<std::wstring>> out;
    try {
        std::vector<std::wstring> list;
        for (const auto& pkg : pm.FindProvisionedPackages())
            list.push_back(fold_case(pkg.Id().FamilyName().c_str()));
        out = std::move(list);
    } catch (const winrt::hresult_error&) {
    }
    cached = out;
    cached_at = now;
    return out;
}

bool provisioned(PackageManager& pm, const std::wstring& family)
{
    const auto all = provisioned_families(pm);
    return all && std::find(all->begin(), all->end(), fold_case(family)) != all->end();
}

// Installed for some user, or still provisioned for new accounts.
bool package_present(const std::wstring& family)
{
    return package_present_anywhere(family).value_or(true);  // unknown: do not claim it is gone
}

std::wstring deployment_error(const winrt::Windows::Management::Deployment::DeploymentResult& result)
{
    if (SUCCEEDED(result.ExtendedErrorCode()))
        return {};
    std::wstring e = result.ErrorText().c_str();
    if (e.empty())
        e = std::format(L"Windows ha risposto con il codice 0x{:08X}", static_cast<uint32_t>(result.ExtendedErrorCode()));
    return e;
}

std::wstring hresult_text(const winrt::hresult_error& ex)
{
    std::wstring e = ex.message().c_str();
    if (e.empty())
        e = std::format(L"Windows ha risposto con il codice 0x{:08X}", static_cast<uint32_t>(ex.code()));
    return e;
}

UninstallOutcome run_uninstaller(const Program& p, const std::function<void(const std::wstring&)>& progress)
{
    UninstallOutcome r;
    // Environment variables appear in some uninstall strings ("%ProgramFiles%\...").
    std::wstring cmd(32768, L'\0');
    const DWORD n = ExpandEnvironmentStringsW(p.uninstall_command.c_str(), cmd.data(), static_cast<DWORD>(cmd.size()));
    if (n == 0 || n > cmd.size()) {
        r.error = L"Il comando di disinstallazione non è valido.";
        return r;
    }
    cmd.resize(n - 1);

    wil::unique_handle job(CreateJobObjectW(nullptr, nullptr));
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, nullptr, nullptr, &si, &pi)) {
        r.error = L"Non riesco ad avviare il programma di disinstallazione: " + win32_error_text(GetLastError());
        return r;
    }
    wil::unique_handle process(pi.hProcess), thread(pi.hThread);
    const bool in_job = job && AssignProcessToJobObject(job.get(), process.get());
    ResumeThread(thread.get());
    progress(L"Segui la finestra del programma di disinstallazione: l'app aspetta che finisca.");

    // The uninstaller and every process it starts (many copy themselves to a temporary folder).
    for (;;) {
        if (in_job) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
            if (!QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr) ||
                info.ActiveProcesses == 0)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        } else {
            WaitForSingleObject(process.get(), INFINITE);
            break;
        }
    }
    // Some uninstallers finish their work just after closing.
    for (int i = 0; i < 10 && program_still_installed(p); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    r.still_installed = program_still_installed(p);
    r.ok = !r.still_installed;
    return r;
}

// Every installed version, for every user; then the provisioned copy, so new accounts and
// feature updates do not bring it back.
UninstallOutcome remove_package(const Program& p, const std::function<void(const std::wstring&)>& progress)
{
    UninstallOutcome r;
    r.error = remove_package_everywhere(p.id.substr(5), p.package_full_name, progress);  // "appx\" + family
    r.still_installed = program_still_installed(p);
    r.ok = r.error.empty() && !r.still_installed;
    if (!r.ok && r.error.empty())
        r.error = L"Windows dice di averla tolta, ma risulta ancora installata per qualche utente o preinstallata per gli account nuovi.";
    return r;
}

// ---------------------------------------------------------------- leftovers

std::wstring known_folder_path(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw)) && raw)
        out = raw;
    CoTaskMemFree(raw);
    return out;
}

std::wstring current_user_sid()
{
    wil::unique_handle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.put()))
        return {};
    DWORD size = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buf(size);
    if (!size || !GetTokenInformation(token.get(), TokenUser, buf.data(), size, &size))
        return {};
    PWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &text))
        return {};
    std::wstring sid = text;
    LocalFree(text);
    return sid;
}

struct Profile {
    std::wstring sid, folder, name;  // name: the last part of the folder
};

// The people's profiles of the PC (S-1-5-21-...), from ProfileList.
std::vector<Profile> user_profiles()
{
    std::vector<Profile> out;
    const std::wstring list = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
    wil::unique_hkey root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, list.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, root.put()) != ERROR_SUCCESS)
        return out;
    for (DWORD i = 0;; ++i) {
        wchar_t name[256];
        DWORD len = static_cast<DWORD>(std::size(name));
        const LSTATUS e = RegEnumKeyExW(root.get(), i, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (e == ERROR_NO_MORE_ITEMS)
            break;
        if (e != ERROR_SUCCESS || std::wstring(name).rfind(L"S-1-5-21-", 0) != 0)
            continue;
        wil::unique_hkey k;
        if (RegOpenKeyExW(root.get(), name, 0, KEY_READ | KEY_WOW64_64KEY, k.put()) != ERROR_SUCCESS)
            continue;
        const std::wstring raw = read_string(k.get(), L"ProfileImagePath");
        wchar_t expanded[MAX_PATH * 2] = {};
        if (raw.empty() || !ExpandEnvironmentStringsW(raw.c_str(), expanded, static_cast<DWORD>(std::size(expanded))))
            continue;
        Profile p{ name, expanded, {} };
        const size_t slash = p.folder.find_last_of(L'\\');
        p.name = slash == std::wstring::npos ? p.folder : p.folder.substr(slash + 1);
        out.push_back(std::move(p));
    }
    return out;
}

bool plain_directory(const fs::path& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

bool key_present(HKEY root, const std::wstring& path)
{
    wil::unique_hkey k;
    return RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, k.put()) == ERROR_SUCCESS;
}

// "HKLM\SOFTWARE\X" or "HKU\<SID>\Software\X" -> root and path.
bool split_key(const std::wstring& full, HKEY& root, std::wstring& path)
{
    if (full.rfind(L"HKLM\\", 0) == 0) {
        root = HKEY_LOCAL_MACHINE;
        path = full.substr(5);
        return true;
    }
    if (full.rfind(L"HKU\\", 0) == 0) {
        root = HKEY_USERS;
        path = full.substr(4);
        return true;
    }
    return false;
}

// A .reg file written by reg.exe (UTF-16 LE with BOM) without its first line.
std::wstring reg_export_body(const fs::path& file)
{
    std::string bytes;
    if (!read_file_bytes(file, bytes) || bytes.size() < 2)
        return {};
    size_t start = (static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE) ? 2 : 0;
    std::wstring text((bytes.size() - start) / 2, L'\0');
    memcpy(text.data(), bytes.data() + start, text.size() * 2);
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text)
        if (c != L'\r')
            out += c;
    const size_t nl = out.find(L'\n');
    return nl == std::wstring::npos ? std::wstring() : out.substr(nl + 1);
}

} // namespace

std::vector<Leftover> find_leftovers(const Program& removed, const std::vector<Program>& installed)
{
    std::vector<Leftover> out;
    if (removed.kind != ProgramKind::Desktop)
        return out;  // Windows removes a package's files and data itself

    // Names that also belong to a program still installed are never used.
    std::vector<std::wstring> others;
    for (const auto& p : installed)
        if (p.id != removed.id)
            for (const auto& n : leftover_names(p))
                others.push_back(fold_case(n));
    std::vector<std::wstring> names;
    for (const auto& n : leftover_names(removed))
        if (std::find(others.begin(), others.end(), fold_case(n)) == others.end())
            names.push_back(n);
    const auto publishers = publisher_folder_names(removed.publisher);

    auto holds_other_program = [&](const fs::path& folder) {
        for (const auto& p : installed)
            if (p.id != removed.id && !p.location.empty() &&
                (path_within(p.location, folder) || path_within(folder, p.location)))
                return true;
        return false;
    };
    auto add_folder = [&](const fs::path& folder) {
        if (!folder.is_absolute() || !plain_directory(folder))
            return;
        for (const auto& l : out)
            if (l.kind == Leftover::Kind::Folder && path_within(folder, l.path))
                return;  // already inside a found folder
        if (!protected_reason(folder, TargetKind::Folder, true).empty() || holds_other_program(folder))
            return;
        DeleteContext ctx;
        ctx.allow_inside_program_files = true;
        const DeleteStats st = measure_target({ folder, TargetKind::Folder }, ctx);
        if (!st.refused.empty())
            return;
        out.push_back({ Leftover::Kind::Folder, folder.wstring(), folder.wstring(), st.bytes });
    };

    // The install folder, if the uninstaller left it.
    // Only when its own name is the program's: some programs give a shared folder
    // ("AppData\Local\Programs") as their install location.
    if (!removed.location.empty()) {
        const std::wstring last = fs::path(removed.location).filename().wstring();
        if (std::any_of(names.begin(), names.end(), [&](const std::wstring& n) { return fold_case(n) == fold_case(last); }))
            add_folder(removed.location);
    }

    std::vector<fs::path> roots;
    for (const auto* id : { &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramData })
        if (const auto f = known_folder_path(*id); !f.empty())
            roots.emplace_back(f);
    const auto profiles = user_profiles();
    for (const auto& pr : profiles)
        for (const wchar_t* sub : { L"AppData\\Roaming", L"AppData\\Local", L"AppData\\LocalLow", L"AppData\\Local\\Programs" })
            roots.push_back(fs::path(pr.folder) / sub);
    for (const auto& r : roots)
        for (const auto& n : names) {
            add_folder(r / n);
            for (const auto& pub : publishers)
                add_folder(r / pub / n);
        }

    // Registry: SOFTWARE of the machine (both views) and of every loaded user hive.
    const std::wstring me = current_user_sid();
    struct KeyRoot {
        std::wstring full, label;
    };
    std::vector<KeyRoot> key_roots = { { L"HKLM\\SOFTWARE", L"HKLM\\SOFTWARE" }, { L"HKLM\\SOFTWARE\\WOW6432Node", L"HKLM\\SOFTWARE\\WOW6432Node" } };
    for (DWORD i = 0;; ++i) {
        wchar_t sid[256];
        DWORD len = static_cast<DWORD>(std::size(sid));
        const LSTATUS e = RegEnumKeyExW(HKEY_USERS, i, sid, &len, nullptr, nullptr, nullptr, nullptr);
        if (e == ERROR_NO_MORE_ITEMS)
            break;
        const std::wstring s = sid;
        if (e != ERROR_SUCCESS || s.rfind(L"S-1-5-21-", 0) != 0 || s.find(L"_Classes") != std::wstring::npos)
            continue;
        std::wstring label = L"HKCU\\Software";
        if (s != me) {
            std::wstring who = s;
            for (const auto& pr : profiles)
                if (pr.sid == s)
                    who = pr.name;
            label = L"Utente " + who + L" › HKCU\\Software";
        }
        key_roots.push_back({ L"HKU\\" + s + L"\\Software", label });
    }
    auto add_key = [&](const KeyRoot& kr, const std::wstring& rel) {
        HKEY root{};
        std::wstring path;
        const std::wstring full = kr.full + L"\\" + rel;
        if (!split_key(full, root, path) || !key_present(root, path))
            return;
        for (const auto& l : out)
            if (l.kind == Leftover::Kind::RegistryKey && fold_case(l.path) == fold_case(full))
                return;
        out.push_back({ Leftover::Kind::RegistryKey, full, kr.label + L"\\" + rel, 0 });
    };
    for (const auto& kr : key_roots)
        for (const auto& n : names) {
            add_key(kr, n);
            for (const auto& pub : publishers)
                add_key(kr, pub + L"\\" + n);
        }
    return out;
}

LeftoverOutcome remove_leftovers(const std::vector<Leftover>& leftovers, const std::filesystem::path& restore_dir, const std::wstring& title)
{
    LeftoverOutcome r;

    // Registry keys: exported first, as regedit would, into one restore file.
    std::vector<const Leftover*> keys;
    for (const auto& l : leftovers)
        if (l.kind == Leftover::Kind::RegistryKey)
            keys.push_back(&l);
    std::vector<const Leftover*> exported;
    if (!keys.empty()) {
        const auto reg = find_program(L"reg.exe");
        std::wstring body;
        std::error_code ec;
        fs::create_directories(restore_dir, ec);
        for (size_t i = 0; i < keys.size(); ++i) {
            const fs::path tmp = restore_dir / std::format(L"~export-{}-{}.reg", GetCurrentProcessId(), i);
            const ProcessResult pr = reg.empty() ? ProcessResult{} : run_hidden(reg, L"export \"" + keys[i]->path + L"\" \"" + tmp.wstring() + L"\" /y", 60000);
            const std::wstring part = pr.started && pr.exit_code == 0 ? reg_export_body(tmp) : std::wstring();
            fs::remove(tmp, ec);
            if (part.empty()) {
                r.problems.push_back(keys[i]->label + L": non riesco a salvarla nel file di ripristino, quindi resta");
                continue;
            }
            body += part;
            exported.push_back(keys[i]);
        }
        if (!exported.empty()) {
            const int64_t now = fmt::now_utc_ticks();
            const SYSTEMTIME t = fmt::local_time_of(now);
            const std::wstring stamp = std::format(L"{:04}-{:02}-{:02} {:02}-{:02}-{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
            const fs::path file = restore_dir / tweaks::restore_file_name(stamp, title);
            std::wstring text = L"Windows Registry Editor Version 5.00\n\n; MegaDebloater · file di ripristino\n; " + title + L" · " +
                                fmt::timestamp_utc_ticks(now) +
                                L"\n; Rimette le chiavi del registro tolte con i residui: doppio clic sul file, poi «Sì».\n"
                                L"; I file e le cartelle tolti non si recuperano da qui.\n\n" + body;
            std::wstring error;
            if (tweaks::write_restore_file(file, text, &error)) {
                r.restore_file = file;
            } else {
                r.file_error = error;
                exported.clear();  // without the file no key is deleted
            }
        }
    }
    for (const Leftover* l : exported) {
        HKEY root{};
        std::wstring path;
        if (!split_key(l->path, root, path))
            continue;
        const size_t slash = path.find_last_of(L'\\');
        wil::unique_hkey parent;
        const LSTATUS open = RegOpenKeyExW(root, path.substr(0, slash).c_str(), 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, parent.put());
        LSTATUS st = open;
        if (open == ERROR_SUCCESS) {
            const std::wstring leaf = path.substr(slash + 1);
            st = RegDeleteTreeW(parent.get(), leaf.c_str());
            const LSTATUS st2 = RegDeleteKeyExW(parent.get(), leaf.c_str(), KEY_WOW64_64KEY, 0);
            if (st == ERROR_SUCCESS && st2 != ERROR_SUCCESS && st2 != ERROR_FILE_NOT_FOUND)
                st = st2;
        }
        if (st == ERROR_SUCCESS)
            ++r.keys;
        else
            r.problems.push_back(l->label + L": " + win32_error_text(st));
    }

    // Folders: the safe engine of the Pulizia (files in use skipped, links not followed).
    DeleteContext ctx;
    ctx.allow_inside_program_files = true;
    for (const auto& l : leftovers) {
        if (l.kind != Leftover::Kind::Folder)
            continue;
        const DeleteStats st = delete_target({ l.path, TargetKind::Folder }, ctx);
        if (!st.refused.empty()) {
            r.problems.push_back(l.label + L": " + st.refused);
            continue;
        }
        r.bytes += st.bytes;
        r.skipped_files += st.skipped();
        if (plain_directory(l.path))
            r.problems.push_back(std::format(L"{}: restano {} file in uso o protetti", l.label, st.skipped() + st.errors));
        else
            ++r.folders;
    }
    return r;
}

ProgramList read_installed_programs(bool measure, const std::atomic<bool>* cancel)
{
    ProgramList list;
    std::vector<Program> all;
    for (const auto& v : kViews) {
        std::wstring error;
        for (const auto& e : read_uninstall_view(v, &error))
            if (auto p = program_from_uninstall(e))
                all.push_back(std::move(*p));
        if (!error.empty() && list.error.empty())
            list.error = error;
    }
    std::wstring package_error;
    for (const auto& e : read_packages(&package_error))
        if (auto p = program_from_package(e))
            all.push_back(std::move(*p));
    if (!package_error.empty() && list.error.empty())
        list.error = package_error;

    list.programs = merge_programs(std::move(all));
    // Programs that do not say where they are: the folder of their uninstaller.
    for (auto& p : list.programs)
        if (p.location.empty() && p.kind == ProgramKind::Desktop)
            p.location = folder_of_uninstaller(p.uninstall_command);
    if (measure) {
        for (auto& p : list.programs) {
            if (cancel && cancel->load())
                break;
            if (p.size_known)
                continue;
            if (!measurable_folder(p.location))
                continue;
            p.size = folder_size(p.location, cancel);
            p.size_known = p.size > 0;
        }
    }
    return list;
}

std::optional<bool> package_present_anywhere(const std::wstring& family, std::wstring* error)
{
    try {
        PackageManager pm;
        bool every_user = false;
        if (!installed_full_names(pm, family, &every_user).empty())
            return true;
        const auto prov = provisioned_families(pm);
        if (!every_user || !prov) {
            if (error)
                *error = L"serve amministratore";
            return std::nullopt;
        }
        return std::find(prov->begin(), prov->end(), fold_case(family)) != prov->end();
    } catch (const winrt::hresult_error& ex) {
        if (error)
            *error = L"pacchetti dello Store non leggibili: " + hresult_text(ex);
    } catch (...) {
        if (error)
            *error = L"pacchetti dello Store non leggibili";
    }
    return std::nullopt;
}

std::wstring remove_package_everywhere(const std::wstring& family, const std::wstring& fallback_full_name,
                                       const std::function<void(const std::wstring&)>& progress)
{
    using winrt::Windows::Management::Deployment::RemovalOptions;
    std::wstring error;
    try {
        PackageManager pm;
        auto names = installed_full_names(pm, family);
        if (names.empty() && !fallback_full_name.empty() && !provisioned(pm, family))
            names.push_back(fallback_full_name);
        for (const auto& full : names) {
            progress(L"Tolgo l'app per tutti gli utenti del PC…");
            try {
                const std::wstring e = deployment_error(pm.RemovePackageAsync(full, RemovalOptions::RemoveForAllUsers).get());
                if (!e.empty() && error.empty())
                    error = e;
            } catch (const winrt::hresult_error& ex) {
                if (error.empty())
                    error = hresult_text(ex);
            }
        }
        provisioned_families(pm, true);  // read again after the removal
        if (provisioned(pm, family)) {
            progress(L"Tolgo l'app dall'installazione per gli account nuovi…");
            try {
                const std::wstring e = deployment_error(pm.DeprovisionPackageForAllUsersAsync(family).get());
                if (!e.empty() && error.empty())
                    error = L"tolta per gli utenti, ma resta preinstallata per gli account nuovi: " + e;
            } catch (const winrt::hresult_error& ex) {
                if (error.empty())
                    error = L"tolta per gli utenti, ma resta preinstallata per gli account nuovi: " + hresult_text(ex);
            }
        }
        // The check right after must see the list as it is now, not the copy kept for the catalog.
        provisioned_families(pm, true);
    } catch (const winrt::hresult_error& ex) {
        if (error.empty())
            error = hresult_text(ex);
    }
    return error;
}

bool store_app_installed()
{
    try {
        PackageManager pm;
        for (const auto& pkg : pm.FindPackagesForUser(L"", L"Microsoft.WindowsStore_8wekyb3d8bbwe")) {
            (void)pkg;
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool open_store_page(const std::wstring& family)
{
    return open_store_package_page(family);
}

bool program_still_installed(const Program& p)
{
    if (p.kind == ProgramKind::Store)
        return package_present(p.id.substr(5));  // "appx\" + family
    const ViewPlace* place = nullptr;
    std::wstring key;
    if (!parse_id(p.id, &place, key))
        return true;
    wil::unique_hkey k;
    const LSTATUS st = RegOpenKeyExW(place->root, (std::wstring(kUninstallKey) + L"\\" + key).c_str(), 0, KEY_READ | place->wow, k.put());
    return st != ERROR_FILE_NOT_FOUND;
}

UninstallOutcome uninstall_program(const Program& p, const std::function<void(const std::wstring&)>& progress)
{
    if (!p.can_uninstall) {
        UninstallOutcome r;
        r.error = p.cannot_reason;
        return r;
    }
    return p.kind == ProgramKind::Store ? remove_package(p, progress) : run_uninstaller(p, progress);
}

} // namespace md
