#include "platform/change_watch.h"

#include "core/log.h"

#include <shlobj.h>

#include <wil/resource.h>

#include <algorithm>
#include <format>
#include <set>
#include <string>
#include <tuple>

namespace md {
namespace {

using tweaks::Op;
using tweaks::OpType;

struct Place {
    HKEY root = nullptr;
    std::wstring key;
    REGSAM view = KEY_WOW64_64KEY;
    bool subtree = false;
    auto tie() const { return std::tie(root, key, view, subtree); }
    bool operator<(const Place& o) const { return tie() < o.tie(); }
};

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

constexpr const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kStartupApproved = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved";
constexpr const wchar_t* kStoreTasks = L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\SystemAppData";

void add_places(const Op& op, std::set<Place>& out)
{
    switch (op.type) {
    case OpType::RegistryValue:
    case OpType::RegistryKey:
        if (HKEY root = root_of(op.hive))
            out.insert({ root, op.key });
        break;
    case OpType::Service:
        out.insert({ HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\" + op.key });
        break;
    case OpType::Hibernation:
        out.insert({ HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power" });
        break;
    case OpType::ReservedStorage:
        out.insert({ HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\ReserveManager", KEY_WOW64_64KEY, true });
        break;
    case OpType::Trim:
        out.insert({ HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem" });
        break;
    case OpType::PowerScheme:
    case OpType::PowerSetting:
        out.insert({ HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\User\\PowerSchemes", KEY_WOW64_64KEY, true });
        break;
    case OpType::SystemProtection:
        out.insert({ HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore" });
        break;
    case OpType::DisplayRefresh:
        break;  // no registry key: the window checks again on WM_DISPLAYCHANGE
    case OpType::Appx:          // the package store changes at every Store update: checked when the window is activated
    case OpType::WingetSource:  // a file of winget's own
    case OpType::AppSetting:    // the app's settings.dat: checked when the window is activated
    case OpType::ScheduledTask:
    case OpType::DesktopApp:
        break;
    }
}

} // namespace

struct ChangeWatch::Impl {
    struct Key {
        wil::unique_hkey key;
        wil::unique_event event;
    };
    std::vector<Key> keys;
    std::vector<wil::unique_hfind_change> folders;

    // Opens the key (or its nearest existing parent) and asks for one notification.
    bool watch(const Place& p)
    {
        std::wstring path = p.key;
        bool parent = false;
        for (;;) {
            HKEY h = nullptr;
            const LSTATUS st = RegOpenKeyExW(p.root, path.c_str(), 0, KEY_NOTIFY | p.view, &h);
            if (st == ERROR_SUCCESS) {
                Key k;
                k.key.reset(h);
                k.event.create(wil::EventOptions::None);
                // The key itself: values and subkeys. A parent standing in for a missing key: only
                // its subkeys, so the creation of the missing one wakes us up.
                const DWORD filter = parent ? REG_NOTIFY_CHANGE_NAME : REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET;
                const BOOL subtree = parent ? FALSE : p.subtree;
                if (RegNotifyChangeKeyValue(h, subtree, filter | REG_NOTIFY_THREAD_AGNOSTIC, k.event.get(), TRUE) != ERROR_SUCCESS)
                    return false;
                keys.push_back(std::move(k));
                return true;
            }
            if (st != ERROR_FILE_NOT_FOUND)
                return false;
            const size_t slash = path.rfind(L'\\');
            if (slash == std::wstring::npos)
                return false;
            path.resize(slash);
            parent = true;
        }
    }

    void watch_folder(REFKNOWNFOLDERID id)
    {
        wil::unique_cotaskmem_string dir;
        if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &dir)))
            return;
        wil::unique_hfind_change h(FindFirstChangeNotificationW(dir.get(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE));
        if (h)
            folders.push_back(std::move(h));
    }
};

ChangeWatch::ChangeWatch() : impl_(std::make_unique<Impl>()) {}
ChangeWatch::~ChangeWatch() = default;

size_t ChangeWatch::arm(const std::vector<tweaks::Op>& ops, bool startup)
{
    impl_->keys.clear();
    impl_->folders.clear();
    std::set<Place> places;
    for (const auto& op : ops)
        add_places(op, places);
    if (startup) {
        places.insert({ HKEY_CURRENT_USER, kRun });
        places.insert({ HKEY_LOCAL_MACHINE, kRun });
        places.insert({ HKEY_LOCAL_MACHINE, kRun, KEY_WOW64_32KEY });
        places.insert({ HKEY_CURRENT_USER, kStartupApproved, KEY_WOW64_64KEY, true });
        places.insert({ HKEY_LOCAL_MACHINE, kStartupApproved, KEY_WOW64_64KEY, true });
        places.insert({ HKEY_CURRENT_USER, kStoreTasks, KEY_WOW64_64KEY, true });
        impl_->watch_folder(FOLDERID_Startup);
        impl_->watch_folder(FOLDERID_CommonStartup);
    }
    // WaitForMultipleObjects takes at most 64 handles; a few are left for the caller's events.
    constexpr size_t kMax = MAXIMUM_WAIT_OBJECTS - 8;
    size_t skipped = 0;
    for (const auto& p : places) {
        if (impl_->keys.size() + impl_->folders.size() >= kMax) {
            ++skipped;
            continue;
        }
        impl_->watch(p);
    }
    if (skipped)
        log::warning(std::format(L"Controllo dei cambiamenti: {} chiavi non sorvegliate (troppe); restano i controlli quando torni sull'app", skipped));
    return impl_->keys.size() + impl_->folders.size();
}

ChangeWatch::Wake ChangeWatch::wait(const std::vector<HANDLE>& extra, DWORD timeout_ms, size_t* extra_index)
{
    std::vector<HANDLE> handles(extra.begin(), extra.end());
    for (const auto& k : impl_->keys)
        handles.push_back(k.event.get());
    for (const auto& f : impl_->folders)
        handles.push_back(f.get());
    handles.resize(std::min<size_t>(handles.size(), MAXIMUM_WAIT_OBJECTS));
    const DWORD r = WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE, timeout_ms);
    if (r == WAIT_TIMEOUT)
        return Wake::Timeout;
    if (r == WAIT_FAILED || r >= WAIT_OBJECT_0 + handles.size())
        return Wake::Failed;
    const size_t i = r - WAIT_OBJECT_0;
    if (i < extra.size()) {
        if (extra_index)
            *extra_index = i;
        return Wake::Extra;
    }
    return Wake::Changed;
}

} // namespace md
