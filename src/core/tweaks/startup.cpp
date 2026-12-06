#include "core/tweaks/startup.h"

#include <cwctype>

namespace md::tweaks {
namespace {

constexpr const wchar_t* kApproved = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";
constexpr const wchar_t* kAppData = L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\SystemAppData\\";

uint32_t dword_of(const Value& v)
{
    if (!v.present || v.data.size() < 4)
        return 0;
    return v.data[0] | (v.data[1] << 8) | (v.data[2] << 16) | (static_cast<uint32_t>(v.data[3]) << 24);
}

} // namespace

const wchar_t* startup_source_text(StartupSource s)
{
    switch (s) {
    case StartupSource::RunUser: return L"Registro, solo per te (Run)";
    case StartupSource::RunMachine: return L"Registro, per tutti gli utenti (Run)";
    case StartupSource::RunMachine32: return L"Registro, per tutti gli utenti (Run a 32 bit)";
    case StartupSource::FolderUser: return L"Cartella Esecuzione automatica, solo per te";
    case StartupSource::FolderCommon: return L"Cartella Esecuzione automatica, per tutti gli utenti";
    case StartupSource::StoreApp: return L"App di Microsoft Store";
    }
    return L"";
}

Op startup_approval_op(StartupSource s, const std::wstring& name, const std::wstring& store_task_key)
{
    switch (s) {
    case StartupSource::RunUser: return { OpType::RegistryValue, L"HKCU", std::wstring(kApproved) + L"Run", name };
    case StartupSource::RunMachine: return { OpType::RegistryValue, L"HKLM", std::wstring(kApproved) + L"Run", name };
    case StartupSource::RunMachine32: return { OpType::RegistryValue, L"HKLM", std::wstring(kApproved) + L"Run32", name };
    case StartupSource::FolderUser: return { OpType::RegistryValue, L"HKCU", std::wstring(kApproved) + L"StartupFolder", name };
    case StartupSource::FolderCommon: return { OpType::RegistryValue, L"HKLM", std::wstring(kApproved) + L"StartupFolder", name };
    case StartupSource::StoreApp: return { OpType::RegistryValue, L"HKCU", std::wstring(kAppData) + store_task_key, L"State" };
    }
    return {};
}

bool startup_enabled(StartupSource s, const Value& v, bool* policy)
{
    if (policy)
        *policy = false;
    if (s == StartupSource::StoreApp) {
        const uint32_t state = dword_of(v);
        if (policy)
            *policy = state == 3 || state == 4;
        return !v.present || state == 2 || state == 4;
    }
    return !v.present || v.data.empty() || (v.data[0] & 1) == 0;
}

Value startup_value(StartupSource s, bool on)
{
    if (s == StartupSource::StoreApp)
        return Value::dword(on ? 2 : 1);  // 1 = turned off by the user
    // What Task Manager writes: 02 (on) or 03 (off), then 11 bytes (a time it may fill; zero here).
    Value v;
    v.present = true;
    v.reg_type = kRegBinary;
    v.data.assign(12, 0);
    v.data[0] = on ? 2 : 3;
    return v;
}

Item startup_item(const StartupEntry& e, bool on)
{
    Item it;
    it.id = L"startup:" + e.id;
    it.title = (on ? L"Parte all'avvio: " : L"Non parte all'avvio: ") + e.display_name();
    it.explanation = on ? L"Il programma riparte all'accensione del PC." : L"Il programma non parte più all'accensione; resta installato.";
    it.impact = 0;
    it.steps = { { e.approval, startup_value(e.source, on) } };
    it.windows_default = { { e.approval, startup_value(e.source, true) } };
    it.requires_admin = e.approval.hive == L"HKLM";
    if (!on && e.windows_component) {
        it.advanced = true;
        it.effect = L"Il programma non parte più all'accensione.";
        it.drawback = L"È un componente di Windows o di un driver: possono sparire icone (per esempio Sicurezza di Windows) o funzioni del "
                      L"driver.";
        it.undo_text = L"Riaccendi l'interruttore, o doppio clic sul file di ripristino.";
    }
    return it;
}

std::wstring program_of_command(const std::wstring& command)
{
    size_t start = 0;
    while (start < command.size() && std::iswspace(command[start]))
        ++start;
    if (start < command.size() && command[start] == L'"') {
        const size_t end = command.find(L'"', start + 1);
        return command.substr(start + 1, end == std::wstring::npos ? std::wstring::npos : end - start - 1);
    }
    std::wstring lower = command;
    for (auto& c : lower)
        c = static_cast<wchar_t>(std::towlower(c));
    const size_t exe = lower.find(L".exe", start);
    if (exe != std::wstring::npos)
        return command.substr(start, exe + 4 - start);
    const size_t space = command.find(L' ', start);
    return command.substr(start, space == std::wstring::npos ? std::wstring::npos : space - start);
}

} // namespace md::tweaks
