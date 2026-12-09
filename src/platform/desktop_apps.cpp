#include "platform/desktop_apps.h"

#include "core/programs.h"
#include "core/log.h"
#include "platform/fileops.h"
#include "platform/process.h"
#include "platform/programs.h"
#include "platform/strings.h"
#include "platform/system.h"

#include <windows.h>
#include <shlobj.h>

#include <wil/resource.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <vector>

namespace md {
namespace fs = std::filesystem;
namespace {

std::wstring env(const wchar_t* name)
{
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
    return n && n < std::size(buf) ? std::wstring(buf) : std::wstring();
}

std::wstring known_folder(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw)) && raw)
        out = raw;
    CoTaskMemFree(raw);
    return out;
}

bool path_exists(const fs::path& p)
{
    std::error_code ec;
    return fs::exists(p, ec);
}

std::wstring reg_string(HKEY root, const std::wstring& key, const wchar_t* value)
{
    wchar_t buf[1024] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key.c_str(), value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return buf;
}

// ---------------------------------------------------------------- Edge
fs::path edge_folder()
{
    return fs::path(known_folder(FOLDERID_ProgramFilesX86)) / L"Microsoft" / L"Edge" / L"Application";
}

bool edge_present()
{
    return path_exists(edge_folder() / L"msedge.exe") || path_exists(fs::path(known_folder(FOLDERID_ProgramFiles)) / L"Microsoft" / L"Edge" / L"Application" / L"msedge.exe");
}

std::wstring default_browser_prog_id()
{
    const std::wstring base = L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\https";
    std::wstring id = reg_string(HKEY_CURRENT_USER, base + L"\\UserChoiceLatest\\ProgId", L"ProgId");
    if (id.empty())
        id = reg_string(HKEY_CURRENT_USER, base + L"\\UserChoice", L"ProgId");
    return id;
}

unsigned long device_region()
{
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Control Panel\\DeviceRegion", L"DeviceRegion",
                     RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS)
        return v;
    return 0;
}

void remove_file_quietly(const fs::path& p)
{
    std::error_code ec;
    if (path_exists(p))
        fs::remove(p, ec);
}

// Edge's uninstaller (Windows 11 24H2 and later) refuses to run unless Settings starts it: exit
// code 532. The method of Win11Debloat (Scripts/AppRemoval/Invoke-ForceRemoveEdge.ps1): the flag
// HKLM\SOFTWARE\Microsoft\EdgeUpdateDev\AllowUninstall (32-bit view) and an empty
// %SystemRoot%\SystemApps\Microsoft.MicrosoftEdge_8wekyb3d8bbwe\MicrosoftEdge.exe make it accept
// --force-uninstall. Both are taken away afterwards, when the app created them.
bool run_edge_uninstaller(std::wstring* error)
{
    // "C:\...\Installer\setup.exe" --uninstall --msedge --channel=stable --system-level --verbose-logging
    std::wstring command;
    {
        wchar_t buf[2048] = {};
        DWORD size = sizeof(buf);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Microsoft Edge", L"UninstallString",
                         RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, nullptr, buf, &size) == ERROR_SUCCESS)
            command = buf;
    }
    fs::path exe;
    std::wstring args;
    if (!command.empty() && command.front() == L'"') {
        const size_t end = command.find(L'"', 1);
        if (end != std::wstring::npos) {
            exe = command.substr(1, end - 1);
            args = command.substr(end + 1);
        }
    }
    if (exe.empty() || !path_exists(exe)) {
        *error = L"non trovo il programma di disinstallazione di Edge (chiave Uninstall «Microsoft Edge»)";
        return false;
    }

    // The flag, remembered so it can be taken away.
    bool created_key = false, created_value = false;
    HKEY dev = nullptr;
    DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\EdgeUpdateDev", 0, nullptr, 0, KEY_READ | KEY_WRITE | KEY_WOW64_32KEY, nullptr,
                        &dev, &disposition) == ERROR_SUCCESS) {
        created_key = disposition == REG_CREATED_NEW_KEY;
        if (RegQueryValueExW(dev, L"AllowUninstall", nullptr, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND) {
            const wchar_t empty[] = L"";
            created_value = RegSetValueExW(dev, L"AllowUninstall", 0, REG_SZ, reinterpret_cast<const BYTE*>(empty), sizeof(empty)) == ERROR_SUCCESS;
        }
    }
    // The empty stub.
    const fs::path stub_dir = fs::path(known_folder(FOLDERID_Windows)) / L"SystemApps" / L"Microsoft.MicrosoftEdge_8wekyb3d8bbwe";
    const fs::path stub = stub_dir / L"MicrosoftEdge.exe";
    const bool created_dir = !path_exists(stub_dir);
    bool created_file = false;
    std::error_code ec;
    fs::create_directories(stub_dir, ec);
    if (!path_exists(stub)) {
        HANDLE h = CreateFileW(stub.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            created_file = true;
        }
    }

    // Edge's setup.exe checks who starts it: only a caller under %windir% may uninstall
    // («Caller is not under windir… Not a Windows caller… 532» in msedge_installer.log). Like
    // Win11Debloat, setup.exe is started by cmd.exe from System32: /s /c "…": the outer quotes are the
    // only ones cmd strips, so "Program Files (x86)" stays quoted.
    const std::wstring windir = env(L"windir");
    fs::path cmd = windir.empty() ? fs::path() : fs::path(windir + L"\\System32\\cmd.exe");
    if (cmd.empty() || !path_exists(cmd))
        cmd = find_program(L"cmd.exe");
    if (cmd.empty()) {
        *error = L"cmd.exe non trovato";
        return false;
    }
    // And the check compares the parent's path with the windir variable letter by letter: Windows
    // always reports "C:\Windows\System32\cmd.exe", while windir is often "C:\WINDOWS". For setup.exe
    // only, windir is set to the folder's real spelling (as on the disk).
    std::wstring real_windir = windir;
    {
        wil::unique_hfile dir(CreateFileW(windir.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                          OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        wchar_t final_path[MAX_PATH] = {};
        if (dir && GetFinalPathNameByHandleW(dir.get(), final_path, MAX_PATH, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) > 0) {
            real_windir = final_path;
            if (real_windir.rfind(L"\\\\?\\", 0) == 0)
                real_windir = real_windir.substr(4);
        }
    }
    const std::wstring set_windir = real_windir.empty() ? std::wstring() : L"set \"windir=" + real_windir + L"\"&& ";
    const ProcessResult r = run_hidden(cmd, L"/s /c \"" + set_windir + L"\"" + exe.wstring() + L"\"" + args + L" --force-uninstall\"", 600000);

    // Put back what was not there.
    if (created_file)
        fs::remove(stub, ec);
    if (created_dir)
        fs::remove(stub_dir, ec);
    if (dev) {
        if (created_value)
            RegDeleteValueW(dev, L"AllowUninstall");
        RegCloseKey(dev);
        if (created_key)
            RegDeleteKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\EdgeUpdateDev", KEY_WOW64_32KEY, 0);
    }

    if (!r.started || r.timed_out) {
        *error = L"il programma di disinstallazione di Edge non è partito o non ha finito";
        return false;
    }
    if (edge_present()) {
        *error = std::format(L"Edge risulta ancora installato (codice {}). Il registro della disinstallazione è in "
                             L"C:\\Windows\\SystemTemp\\msedge_installer.log",
                             r.exit_code);
        // The installer's own reason, in the app's log (that file is readable by administrators only).
        for (const fs::path& f : { fs::path(known_folder(FOLDERID_Windows)) / L"SystemTemp" / L"msedge_installer.log",
                                   fs::path(env(L"TEMP")) / L"msedge_installer.log" }) {
            std::string bytes;
            if (!read_file_bytes(f, bytes))
                continue;
            if (bytes.size() > 12000)
                bytes = bytes.substr(bytes.size() - 12000);
            log::warning(L"Edge: ultime righe di " + f.wstring() + L":\n" + to_wide(bytes));
        }
        return false;
    }
    return true;
}

bool remove_edge(std::wstring* error)
{
    const unsigned long region = device_region();
    if (!region_in_eea(region)) {
        *error = L"la disinstallazione ufficiale di Edge è permessa solo se la regione scelta all'installazione di Windows è nello "
                 L"Spazio economico europeo; qui non lo è";
        return false;
    }
    const std::wstring browser = default_browser_prog_id();
    if (browser.empty() || edge_is_default_browser(browser)) {
        *error = L"prima scegli un altro browser come predefinito (Impostazioni › App › App predefinite), poi riprova";
        return false;
    }
    if (edge_present() && !run_edge_uninstaller(error) && edge_present()) {
        // Recent Edge versions (Windows 11 24H2 and later) accept only a «Windows caller»: the log says
        // «Stable is not uninstallable for process», exit code 532, whatever starts setup.exe. Settings
        // is such a caller, so the app opens it; applying the item again afterwards removes what is left.
        log::warning(L"Edge: il programma di disinstallazione ha rifiutato la riga di comando (" + *error + L"); apro Impostazioni");
        if (!open_windows_setting(L"ms-settings:appsfeatures")) {
            *error = L"questa versione di Edge si toglie solo da Impostazioni: apri Impostazioni › App › App installate, cerca "
                     L"«Microsoft Edge», premi ⋯ › Disinstalla, poi applica di nuovo questa voce per togliere i resti";
            return false;
        }
        *error = L"questa versione di Edge si toglie solo da Impostazioni, che ho aperto su App › App installate: cerca «Microsoft Edge», "
                 L"premi ⋯ › Disinstalla, poi torna qui, premi «Ricarica» e applica di nuovo la voce per togliere i resti "
                 L"(collegamenti, avvio automatico, pacchetto dello Store)";
        return false;
    }
    // What is left: shortcuts (Start, desktop, Quick Launch, taskbar pins and their tombstones), the
    // automatic start values, and the Store stub that keeps «Microsoft Edge» among the apps.
    const fs::path quick = fs::path(env(L"APPDATA")) / L"Microsoft" / L"Internet Explorer" / L"Quick Launch";
    for (const fs::path& link : { fs::path(known_folder(FOLDERID_PublicDesktop)) / L"Microsoft Edge.lnk",
                                  fs::path(known_folder(FOLDERID_Desktop)) / L"Microsoft Edge.lnk",
                                  fs::path(known_folder(FOLDERID_CommonPrograms)) / L"Microsoft Edge.lnk",
                                  fs::path(known_folder(FOLDERID_Programs)) / L"Microsoft Edge.lnk", quick / L"Microsoft Edge.lnk",
                                  quick / L"User Pinned" / L"TaskBar" / L"Microsoft Edge.lnk",
                                  quick / L"User Pinned" / L"TaskBar" / L"Tombstones" / L"Microsoft Edge.lnk" })
        remove_file_quietly(link);
    for (const wchar_t* key : { L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                                L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run" })
        for (const wchar_t* name : { L"MicrosoftEdgeAutoLaunch_A9F6DCE4ABADF4F51CF45CD7129E3C6C", L"Microsoft Edge Update" })
            RegDeleteKeyValueW(HKEY_CURRENT_USER, key, name);
    remove_package_everywhere(L"Microsoft.MicrosoftEdge.Stable_8wekyb3d8bbwe", {}, [](const std::wstring&) {});
    return true;
}

// ---------------------------------------------------------------- OneDrive
std::vector<fs::path> onedrive_exes()
{
    return { fs::path(env(L"LOCALAPPDATA")) / L"Microsoft" / L"OneDrive" / L"OneDrive.exe",
             fs::path(known_folder(FOLDERID_ProgramFiles)) / L"Microsoft OneDrive" / L"OneDrive.exe",
             fs::path(known_folder(FOLDERID_ProgramFilesX86)) / L"Microsoft OneDrive" / L"OneDrive.exe" };
}

bool onedrive_present()
{
    const auto exes = onedrive_exes();  // one list: begin and end of the same vector
    return std::any_of(exes.begin(), exes.end(), [](const fs::path& p) { return path_exists(p); });
}

// OneDriveSetup.exe: in System32 on a fresh Windows, otherwise next to the installed versions.
std::vector<fs::path> onedrive_setups()
{
    std::vector<fs::path> out;
    for (const fs::path& p : { fs::path(known_folder(FOLDERID_System)) / L"OneDriveSetup.exe",
                               fs::path(known_folder(FOLDERID_SystemX86)) / L"OneDriveSetup.exe" })
        if (path_exists(p))
            out.push_back(p);
    std::error_code ec;
    for (const auto& exe : onedrive_exes())
        for (const auto& e : fs::directory_iterator(exe.parent_path(), ec))
            if (path_exists(e.path() / L"OneDriveSetup.exe"))
                out.push_back(e.path() / L"OneDriveSetup.exe");
    return out;
}

bool remove_onedrive(std::wstring* error)
{
    // Personal folders inside OneDrive would vanish from where the user expects them.
    std::vector<std::wstring> inside;
    const std::wstring usf = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
    for (const auto& [value, label] : std::vector<std::pair<const wchar_t*, const wchar_t*>>{
             { L"Desktop", L"Desktop" }, { L"Personal", L"Documenti" }, { L"My Pictures", L"Immagini" }, { L"My Music", L"Musica" },
             { L"My Video", L"Video" }, { L"{374DE290-123F-4565-9164-39C4925E467B}", L"Download" } }) {
        const std::wstring raw = reg_string(HKEY_CURRENT_USER, usf, value);
        wchar_t expanded[MAX_PATH * 2] = {};
        ExpandEnvironmentStringsW(raw.c_str(), expanded, static_cast<DWORD>(std::size(expanded)));
        if (path_inside_onedrive(expanded))
            inside.push_back(std::wstring(label) + L" (" + expanded + L")");
    }
    if (!inside.empty()) {
        std::wstring list;
        for (const auto& f : inside)
            list += (list.empty() ? L"" : L", ") + f;
        *error = L"queste cartelle sono dentro OneDrive: " + list +
                 L". Riportale in locale prima (Esplora file › tasto destro sulla cartella › Proprietà › Percorso › Ripristina "
                 L"predefinite, oppure da OneDrive › Impostazioni › Backup › Gestisci backup), poi riprova";
        return false;
    }
    if (onedrive_present()) {
        const auto setups = onedrive_setups();
        if (setups.empty()) {
            *error = L"non trovo OneDriveSetup.exe per disinstallare OneDrive";
            return false;
        }
        for (const auto& s : setups) {
            run_hidden(s, L"/uninstall", 300000);
            run_hidden(s, L"/uninstall /allusers", 300000);
            if (!onedrive_present())
                break;
        }
        if (onedrive_present()) {
            *error = L"OneDrive risulta ancora installato";
            return false;
        }
    }
    for (const fs::path& link : { fs::path(known_folder(FOLDERID_Programs)) / L"OneDrive.lnk",
                                  fs::path(known_folder(FOLDERID_CommonPrograms)) / L"OneDrive.lnk" })
        remove_file_quietly(link);
    return true;
}

} // namespace

bool region_in_eea(unsigned long geo)
{
    // EU members plus Iceland, Liechtenstein and Norway (Windows GeoIDs).
    static const unsigned long kEea[] = { 14,  21,  35,  108, 59,  75,  61,  70,  77,  84,  94,  98,  109, 68,  118,
                                          140, 141, 147, 163, 176, 191, 193, 200, 143, 212, 217, 221, 110, 145, 177 };
    return std::find(std::begin(kEea), std::end(kEea), geo) != std::end(kEea);
}

bool edge_is_default_browser(const std::wstring& prog_id)
{
    return fold_case(prog_id).rfind(L"msedgehtm", 0) == 0 || fold_case(prog_id).rfind(L"appx", 0) == 0 && fold_case(prog_id).find(L"edge") != std::wstring::npos;
}

bool path_inside_onedrive(const std::wstring& path)
{
    const std::wstring f = fold_case(path);
    return f.find(L"\\onedrive\\") != std::wstring::npos || f.find(L"\\onedrive -") != std::wstring::npos ||
           (f.size() >= 9 && f.compare(f.size() - 9, 9, L"\\onedrive") == 0);
}

std::optional<bool> desktop_app_present(const std::wstring& name, std::wstring* error)
{
    if (name == L"edge")
        return edge_present();
    if (name == L"onedrive")
        return onedrive_present();
    if (error)
        *error = L"programma sconosciuto: " + name;
    return std::nullopt;
}

bool remove_desktop_app(const std::wstring& name, std::wstring* error)
{
    std::wstring why;
    const bool ok = name == L"edge" ? remove_edge(&why) : name == L"onedrive" ? remove_onedrive(&why) : (why = L"programma sconosciuto", false);
    if (!ok && error)
        *error = why;
    return ok;
}

bool reinstall_desktop_app(const std::wstring& name, std::wstring* error)
{
    const std::wstring url = name == L"edge" ? L"https://www.microsoft.com/edge" : L"https://www.microsoft.com/microsoft-365/onedrive/download";
    const bool opened = open_https_url(url);
    if (error)
        *error = opened ? L"ho aperto la pagina ufficiale per scaricarlo: installalo da lì, poi premi «Ricarica»"
                        : L"scaricalo dalla pagina ufficiale: " + url;
    return false;
}

} // namespace md
