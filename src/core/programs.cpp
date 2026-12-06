#include "core/programs.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <format>
#include <map>

namespace md {
namespace {

bool starts_with_i(const std::wstring& s, const std::wstring& prefix)
{
    return s.size() >= prefix.size() && CompareStringOrdinal(s.c_str(), static_cast<int>(prefix.size()), prefix.c_str(),
                                                             static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL;
}

bool contains_i(const std::wstring& s, const std::wstring& part)
{
    return fold_case(s).find(fold_case(part)) != std::wstring::npos;
}

bool is_guid(const std::wstring& s)
{
    if (s.size() != 38 || s.front() != L'{' || s.back() != L'}')
        return false;
    for (size_t i = 1; i < 37; ++i) {
        const wchar_t c = s[i];
        const bool dash = i == 9 || i == 14 || i == 19 || i == 24;
        if (dash ? c != L'-' : !std::iswxdigit(c))
            return false;
    }
    return true;
}

std::wstring view_prefix(UninstallView v)
{
    switch (v) {
    case UninstallView::Machine64: return L"HKLM64";
    case UninstallView::Machine32: return L"HKLM32";
    case UninstallView::User: return L"HKCU";
    }
    return L"?";
}

// Runtimes other programs need: removable, but the confirmation says so.
const wchar_t* runtime_warning(const std::wstring& name)
{
    if (contains_i(name, L"Visual C++") && contains_i(name, L"Redistributable"))
        return L"È un componente che serve ad altri programmi: se lo togli, alcuni potrebbero non aprirsi più.";
    if (contains_i(name, L".NET") && (contains_i(name, L"Runtime") || contains_i(name, L"Desktop Runtime")))
        return L"È un componente che serve ad altri programmi: se lo togli, alcuni potrebbero non aprirsi più.";
    if (contains_i(name, L"DirectX") || contains_i(name, L"PhysX"))
        return L"È un componente che serve ai giochi: se lo togli, alcuni potrebbero non aprirsi più.";
    if (contains_i(name, L"Driver") || contains_i(name, L"Chipset"))
        return L"È un driver: senza, il dispositivo potrebbe funzionare peggio o non funzionare finché non lo reinstalli.";
    return nullptr;
}

constexpr wchar_t kAdvancedOnly[] = L"Si toglie dalla sezione Debloat (livello Avanzato), che prima fa i controlli necessari e "
                                    L"toglie anche i resti.";

// Count of known facts, to choose among duplicates.
int facts(const Program& p)
{
    return (p.size_known ? 4 : 0) + (p.install_date.empty() ? 0 : 2) + (p.location.empty() ? 0 : 1) + (p.publisher.empty() ? 0 : 1);
}

} // namespace

std::wstring fold_case(const std::wstring& s)
{
    std::wstring out = s;
    if (!out.empty())
        CharLowerBuffW(out.data(), static_cast<DWORD>(out.size()));
    return out;
}

std::wstring install_date_from_registry(const std::wstring& d)
{
    if (d.size() != 8 || !std::all_of(d.begin(), d.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
        return {};
    const int y = std::stoi(d.substr(0, 4)), m = std::stoi(d.substr(4, 2)), day = std::stoi(d.substr(6, 2));
    if (y < 1990 || y > 2100 || m < 1 || m > 12 || day < 1 || day > 31)
        return {};
    return d.substr(0, 4) + L"-" + d.substr(4, 2) + L"-" + d.substr(6, 2);
}

std::wstring desktop_uninstall_command(const UninstallEntry& e)
{
    if (e.windows_installer.value_or(0) == 1 && is_guid(e.key_name))
        return L"MsiExec.exe /X" + e.key_name;
    return e.uninstall_string;
}

std::optional<Program> program_from_uninstall(const UninstallEntry& e)
{
    std::wstring name = e.display_name;
    while (!name.empty() && name.back() == L' ')
        name.pop_back();
    if (name.empty())
        return std::nullopt;
    // Parts of Windows or of another program, and updates: not programs of their own.
    if (e.system_component.value_or(0) == 1 || !e.parent_key_name.empty())
        return std::nullopt;
    if (fold_case(e.release_type) == L"update" || fold_case(e.release_type) == L"hotfix" || fold_case(e.release_type) == L"security update")
        return std::nullopt;
    const std::wstring command = desktop_uninstall_command(e);
    if (command.empty())
        return std::nullopt;

    Program p;
    p.id = view_prefix(e.view) + L"\\" + e.key_name;
    p.kind = ProgramKind::Desktop;
    p.name = name;
    p.publisher = e.publisher;
    p.version = e.display_version;
    p.install_date = install_date_from_registry(e.install_date);
    if (e.estimated_size_kb && *e.estimated_size_kb > 0) {
        p.size = static_cast<uint64_t>(*e.estimated_size_kb) * 1024;
        p.size_known = true;
    }
    p.location = e.install_location;
    while (!p.location.empty() && (p.location.back() == L'\\' || p.location.back() == L'"'))
        p.location.pop_back();
    if (!p.location.empty() && p.location.front() == L'"')
        p.location.erase(p.location.begin());
    p.uninstall_command = command;
    if (e.no_remove.value_or(0) == 1) {
        p.can_uninstall = false;
        p.cannot_reason = L"Il programma stesso non permette di essere disinstallato da qui.";
    }
    if (contains_i(name, L"Microsoft Edge WebView2")) {
        p.can_uninstall = false;
        p.cannot_reason = L"Serve ad altre app e a parti di Windows per mostrare le pagine web: non si toglie.";
    } else if (fold_case(name) == L"microsoft edge" || fold_case(name) == L"microsoft onedrive") {
        p.can_uninstall = false;
        p.cannot_reason = kAdvancedOnly;
    }
    if (const wchar_t* w = runtime_warning(name))
        p.warning = w;
    return p;
}

bool is_protected_package(const std::wstring& family_name)
{
    static const wchar_t* const kPrefixes[] = {
        L"Microsoft.DesktopAppInstaller_",   // App Installer: winget, needed by the app
        L"Microsoft.Winget.Source_",         // winget's package list
        L"Microsoft.SecHealthUI_",           // Sicurezza di Windows
        L"Microsoft.WindowsStore_",          // removed only from the Debloat catalog (Advanced level)
        L"Microsoft.StorePurchaseApp_",
        L"Microsoft.Services.Store.Engagement_",
        L"Microsoft.HEIFImageExtension_",
        L"Microsoft.HEVCVideoExtension_",
        L"Microsoft.VP9VideoExtensions_",
        L"Microsoft.WebpImageExtension_",
        L"Microsoft.AV1VideoExtension_",
        L"Microsoft.RawImageExtension_",
        L"Microsoft.WebMediaExtensions_",
        L"Microsoft.MPEG2VideoExtension_",
        L"Microsoft.VCLibs.",
        L"Microsoft.UI.Xaml.",
        L"Microsoft.NET.Native.",
        L"Microsoft.WindowsAppRuntime.",
        L"Microsoft.WinAppRuntime.",
        L"MicrosoftWindows.",  // Windows' own parts (Client.WebExperience, CrossDevice...); Photos & co. stay removable
        L"windows.",
        L"Microsoft.AAD.BrokerPlugin_",
        L"Microsoft.AccountsControl_",
        L"Microsoft.LockApp_",
        L"Microsoft.ECApp_",
        L"Microsoft.CredDialogHost_",
        L"Microsoft.Win32WebViewHost_",
        L"Microsoft.AsyncTextService_",
        L"Microsoft.BioEnrollment_",
        L"Microsoft.ApplicationCompatibilityEnhancements_",
        L"Microsoft.WidgetsPlatformRuntime_",
        L"Microsoft.StartExperiencesApp_",
    };
    for (const wchar_t* p : kPrefixes)
        if (starts_with_i(family_name, p))
            return true;
    return false;
}

std::optional<Program> program_from_package(const PackageEntry& e)
{
    if (e.framework || e.resource || e.system)
        return std::nullopt;
    std::wstring name = e.display_name;
    // Unresolved resource names ("ms-resource:AppName") are not for people.
    if (name.empty() || starts_with_i(name, L"ms-resource:"))
        return std::nullopt;
    Program p;
    p.id = L"appx\\" + e.family_name;
    p.kind = ProgramKind::Store;
    p.name = name;
    p.publisher = e.publisher;
    p.version = e.version;
    if (e.installed_utc_ticks > 0) {
        FILETIME ft{ static_cast<DWORD>(e.installed_utc_ticks & 0xFFFFFFFF), static_cast<DWORD>(e.installed_utc_ticks >> 32) };
        FILETIME local{};
        SYSTEMTIME st{};
        if (FileTimeToLocalFileTime(&ft, &local) && FileTimeToSystemTime(&local, &st))
            p.install_date = std::format(L"{:04}-{:02}-{:02}", st.wYear, st.wMonth, st.wDay);
    }
    p.location = e.location;
    p.package_full_name = e.full_name;
    p.store_app = e.store_signed;
    if (starts_with_i(e.family_name, L"Microsoft.MicrosoftEdge") || starts_with_i(e.family_name, L"Microsoft.OneDriveSync_")) {
        p.can_uninstall = false;
        p.cannot_reason = kAdvancedOnly;
    } else if (e.non_removable || is_protected_package(e.family_name)) {
        p.can_uninstall = false;
        p.cannot_reason = L"È una parte di Windows o serve ad altre app (per esempio a winget, che l'app usa per gli aggiornamenti): "
                          L"non si toglie.";
    }
    return p;
}

namespace {

// Names shared by many programs or by Windows: never a program's own leftover.
bool generic_name(const std::wstring& name)
{
    static const wchar_t* const kGeneric[] = {
        L"microsoft", L"windows", L"common files", L"microsoft shared", L"packages", L"temp", L"tmp", L"programs", L"program files",
        L"programdata", L"appdata", L"local", L"roaming", L"locallow", L"users", L"public", L"default", L"system32", L"drivers",
        L"cache", L"caches", L"data", L"logs", L"log", L"config", L"settings", L"update", L"updates", L"installer", L"setup",
        L"uninstall", L"bin", L"lib", L"tools", L"software", L"apps", L"app", L"games", L"steam library", L"nvidia",
        L"nvidia corporation", L"intel", L"amd", L"realtek", L"google", L"mozilla", L"adobe", L"apple", L"oracle", L"java",
        L"python", L"node", L"npm", L"ssh", L"wsl", L"docker",
    };
    const std::wstring f = fold_case(name);
    for (const wchar_t* g : kGeneric)
        if (f == g)
            return true;
    return f.size() < 3;
}

void add_name(std::vector<std::wstring>& out, std::wstring name)
{
    while (!name.empty() && (name.back() == L' ' || name.back() == L'.' || name.back() == L'-' || name.back() == L'_'))
        name.pop_back();
    if (name.empty() || generic_name(name) || name.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos)
        return;
    for (const auto& n : out)
        if (fold_case(n) == fold_case(name))
            return;
    out.push_back(std::move(name));
}

bool version_like(const std::wstring& token)
{
    if (token.empty())
        return false;
    const std::wstring t = (token[0] == L'v' || token[0] == L'V') ? token.substr(1) : token;
    return !t.empty() && std::iswdigit(t[0]) &&
           std::all_of(t.begin(), t.end(), [](wchar_t c) { return std::iswdigit(c) || c == L'.' || c == L'-' || c == L'_'; });
}

} // namespace

std::vector<std::wstring> leftover_names(const Program& p)
{
    std::vector<std::wstring> out;
    if (!p.location.empty()) {
        const size_t slash = p.location.find_last_of(L"\\/");
        add_name(out, slash == std::wstring::npos ? p.location : p.location.substr(slash + 1));
    }
    // The name without what is in brackets and without version-like words at the end.
    std::wstring name;
    int depth = 0;
    for (wchar_t c : p.name) {
        if (c == L'(' || c == L'[')
            ++depth;
        else if ((c == L')' || c == L']') && depth > 0)
            --depth;
        else if (depth == 0)
            name += c;
    }
    std::vector<std::wstring> words;
    for (size_t i = 0; i < name.size();) {
        while (i < name.size() && name[i] == L' ')
            ++i;
        size_t j = i;
        while (j < name.size() && name[j] != L' ')
            ++j;
        if (j > i)
            words.push_back(name.substr(i, j - i));
        i = j;
    }
    while (!words.empty() && (version_like(words.back()) || words.back() == L"-" || fold_case(words.back()) == L"x64" ||
                              fold_case(words.back()) == L"x86" || fold_case(words.back()) == L"(user)"))
        words.pop_back();
    std::wstring base;
    for (const auto& w : words)
        base += (base.empty() ? L"" : L" ") + w;
    add_name(out, base);
    return out;
}

std::vector<std::wstring> publisher_folder_names(const std::wstring& publisher)
{
    std::vector<std::wstring> out;
    std::wstring p = publisher;
    while (!p.empty() && (p.back() == L' ' || p.back() == L'.'))
        p.pop_back();
    add_name(out, p);
    static const wchar_t* const kSuffixes[] = { L", Inc", L" Inc", L" Corporation", L" Corp", L" Ltd", L" LLC", L" GmbH", L" S.p.A",
                                                L" S.r.l", L" Software", L" Co", L" Limited", L" AG", L" B.V" };
    for (bool again = true; again;) {
        again = false;
        for (const wchar_t* s : kSuffixes) {
            const std::wstring suf = s;
            if (p.size() > suf.size() && fold_case(p.substr(p.size() - suf.size())) == fold_case(suf)) {
                p = p.substr(0, p.size() - suf.size());
                while (!p.empty() && (p.back() == L' ' || p.back() == L'.' || p.back() == L','))
                    p.pop_back();
                again = true;
            }
        }
    }
    add_name(out, p);
    return out;
}

std::vector<Program> merge_programs(std::vector<Program> programs)
{
    std::map<std::wstring, size_t> seen;  // name|version|publisher -> index in out
    std::vector<Program> out;
    for (auto& p : programs) {
        const std::wstring key = fold_case(p.name) + L"|" + fold_case(p.version) + L"|" + fold_case(p.publisher) + L"|" +
                                 (p.kind == ProgramKind::Store ? L"s" : L"d");
        const auto it = seen.find(key);
        if (it == seen.end()) {
            seen.emplace(key, out.size());
            out.push_back(std::move(p));
        } else if (facts(p) > facts(out[it->second])) {
            out[it->second] = std::move(p);
        }
    }
    std::sort(out.begin(), out.end(), [](const Program& a, const Program& b) {
        const std::wstring fa = fold_case(a.name), fb = fold_case(b.name);
        return fa != fb ? fa < fb : a.id < b.id;
    });
    return out;
}

} // namespace md
