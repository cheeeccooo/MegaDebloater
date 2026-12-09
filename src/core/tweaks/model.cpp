#include "core/tweaks/model.h"

#include <cwchar>
#include <format>

namespace md::tweaks {
namespace {

struct TypeName {
    OpType type;
    const wchar_t* name;
};
constexpr TypeName kTypeNames[] = {
    { OpType::RegistryValue, L"registry" },     { OpType::RegistryKey, L"registry-key" },
    { OpType::Service, L"service" },            { OpType::Hibernation, L"hibernation" },
    { OpType::ReservedStorage, L"reserved-storage" }, { OpType::Trim, L"trim" },
    { OpType::PowerScheme, L"power-scheme" },   { OpType::PowerSetting, L"power-setting" },
    { OpType::DisplayRefresh, L"display-refresh" }, { OpType::SystemProtection, L"system-protection" },
    { OpType::Appx, L"appx" },                  { OpType::WingetSource, L"winget-source" },
    { OpType::AppSetting, L"app-setting" },     { OpType::ScheduledTask, L"scheduled-task" },
    { OpType::DesktopApp, L"desktop-app" },
};

std::wstring string_of(const std::vector<uint8_t>& data)
{
    std::wstring s(data.size() / 2, L'\0');
    for (size_t i = 0; i < s.size(); ++i)
        s[i] = static_cast<wchar_t>(data[2 * i] | (data[2 * i + 1] << 8));
    while (!s.empty() && s.back() == L'\0')
        s.pop_back();
    return s;
}

uint64_t little_endian(const std::vector<uint8_t>& data, size_t bytes)
{
    uint64_t v = 0;
    for (size_t i = 0; i < bytes && i < data.size(); ++i)
        v |= static_cast<uint64_t>(data[i]) << (8 * i);
    return v;
}

// Power setting GUIDs used by the app (lower case).
constexpr const wchar_t* kStandbyTimeout = L"29f6c1db-86da-48c5-9fdb-f2b67b1f44da";
constexpr const wchar_t* kVideoTimeout = L"3c0bc021-c8a8-4e07-a973-6b14cbcb2b7e";
constexpr const wchar_t* kBoostMode = L"be337238-0d82-4146-a960-4f3749d470c7";

std::wstring setting_of(const std::wstring& key)
{
    const size_t slash = key.rfind(L'/');
    return slash == std::wstring::npos ? key : key.substr(slash + 1);
}

std::wstring duration(unsigned long seconds)
{
    if (seconds == 0)
        return L"Mai";
    if (seconds % 3600 == 0)
        return std::format(L"{} h", seconds / 3600);
    if (seconds % 60 == 0)
        return std::format(L"{} min", seconds / 60);
    return std::format(L"{} s", seconds);
}

std::wstring on_off(const std::wstring& t)
{
    if (t == L"on")
        return L"Attivo";
    if (t == L"off")
        return L"Spento";
    return t;
}

} // namespace

const wchar_t* op_type_name(OpType t)
{
    for (const auto& n : kTypeNames)
        if (n.type == t)
            return n.name;
    return L"?";
}

std::optional<OpType> op_type_from_name(const std::wstring& name)
{
    for (const auto& n : kTypeNames)
        if (name == n.name)
            return n.type;
    return std::nullopt;
}

Value Value::dword(uint32_t v)
{
    Value r;
    r.present = true;
    r.reg_type = kRegDword;
    for (int i = 0; i < 4; ++i)
        r.data.push_back(static_cast<uint8_t>(v >> (8 * i)));
    return r;
}

Value Value::qword(uint64_t v)
{
    Value r;
    r.present = true;
    r.reg_type = kRegQword;
    for (int i = 0; i < 8; ++i)
        r.data.push_back(static_cast<uint8_t>(v >> (8 * i)));
    return r;
}

Value Value::string(const std::wstring& s, bool expand)
{
    Value r;
    r.present = true;
    r.reg_type = expand ? kRegExpandSz : kRegSz;
    for (wchar_t c : s) {
        r.data.push_back(static_cast<uint8_t>(c & 0xFF));
        r.data.push_back(static_cast<uint8_t>((c >> 8) & 0xFF));
    }
    return r;
}

Value Value::of_text(const std::wstring& t)
{
    Value r;
    r.present = true;
    r.text = t;
    return r;
}

Value Value::key_present()
{
    Value r;
    r.present = true;
    return r;
}

std::wstring describe_target(const Op& op)
{
    auto power_side = [&] { return op.name == L"dc" ? L" (a batteria)" : L" (con alimentazione)"; };
    switch (op.type) {
    case OpType::RegistryValue:
        return op.hive + L"\\" + op.key + L" → " + (op.name.empty() ? L"(predefinito)" : op.name);
    case OpType::RegistryKey:
        return op.hive + L"\\" + op.key;
    case OpType::Service:
        return L"Servizio " + op.key + L": tipo di avvio";
    case OpType::Hibernation:
        return L"Ibernazione e Avvio rapido";
    case OpType::ReservedStorage:
        return L"Spazio riservato di Windows";
    case OpType::Trim:
        return L"TRIM (NTFS)";
    case OpType::PowerScheme:
        return L"Piano energetico attivo";
    case OpType::PowerSetting: {
        const std::wstring s = setting_of(op.key);
        if (s == kStandbyTimeout)
            return std::wstring(L"Sospensione dopo") + power_side();
        if (s == kVideoTimeout)
            return std::wstring(L"Spegnimento dello schermo dopo") + power_side();
        if (s == kBoostMode)
            return std::wstring(L"Boost del processore") + power_side();
        return L"Impostazione di risparmio energia " + s + power_side();
    }
    case OpType::DisplayRefresh: {
        std::wstring name = op.key;
        if (name.rfind(L"\\\\.\\", 0) == 0)
            name = name.substr(4);
        return L"Frequenza di aggiornamento di " + name;
    }
    case OpType::SystemProtection:
        return L"Protezione sistema su " + op.key;
    case OpType::Appx:
        return L"App " + op.key.substr(0, op.key.find(L'_'));
    case OpType::WingetSource:
        return L"Sorgente «" + op.key + L"» di winget";
    case OpType::AppSetting:
        return L"App " + op.key.substr(0, op.key.find(L'_')) + L" → " + op.name.substr(op.name.find_last_of(L'\\') + 1);
    case OpType::ScheduledTask:
        return L"Attività pianificata " + op.key;
    case OpType::DesktopApp:
        return op.key == L"edge" ? L"Microsoft Edge" : op.key == L"onedrive" ? L"OneDrive" : op.key;
    }
    return op.key;
}

std::wstring describe_value(const Op& op, const Value& v)
{
    switch (op.type) {
    case OpType::RegistryValue:
        // The switches of the programs at startup (core/tweaks/startup.h), in words.
        if (op.key.find(L"\\StartupApproved\\") != std::wstring::npos) {
            if (!v.present)
                return L"(assente: parte all'avvio)";
            return !v.data.empty() && (v.data[0] & 1) ? L"non parte all'avvio" : L"parte all'avvio";
        }
        if (op.name == L"State" && op.key.find(L"\\AppModel\\SystemAppData\\") != std::wstring::npos && v.present && v.data.size() >= 4) {
            static const wchar_t* states[] = { L"non parte all'avvio", L"non parte all'avvio (scelta tua)", L"parte all'avvio",
                                               L"non parte all'avvio (criterio)", L"parte all'avvio (criterio)" };
            return v.data[0] < std::size(states) ? states[v.data[0]] : L"stato " + std::to_wstring(v.data[0]);
        }
        if (!v.present)
            return L"(assente)";
        switch (v.reg_type) {
        case kRegDword:
            return std::to_wstring(little_endian(v.data, 4));
        case kRegQword:
            return std::to_wstring(little_endian(v.data, 8));
        case kRegSz:
        case kRegExpandSz:
            return L"«" + string_of(v.data) + L"»";
        case kRegMultiSz: {
            std::wstring all = string_of(v.data);
            for (auto& c : all)
                if (c == L'\0')
                    c = L';';
            return L"«" + all + L"»";
        }
        default: {
            std::wstring hex;
            for (size_t i = 0; i < v.data.size() && i < 24; ++i)
                hex += std::format(L"{:02x}", v.data[i]);
            return hex + (v.data.size() > 24 ? L"…" : L"") + std::format(L" ({} byte)", v.data.size());
        }
        }
    case OpType::RegistryKey:
        return v.present ? L"presente" : L"(assente)";
    case OpType::Service:
        if (v.text == L"auto")
            return L"Automatico";
        if (v.text == L"delayed-auto")
            return L"Automatico (ritardato)";
        if (v.text == L"manual")
            return L"Manuale";
        if (v.text == L"disabled")
            return L"Disabilitato";
        return v.text;
    case OpType::Hibernation:
    case OpType::ReservedStorage:
    case OpType::Trim:
    case OpType::SystemProtection:
        return on_off(v.text);
    case OpType::PowerScheme:
        if (v.text == L"381b4222-f694-41f0-9685-ff5bb260df2e")
            return L"Bilanciato";
        if (v.text == L"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c")
            return L"Prestazioni elevate";
        if (v.text == L"a1841308-3541-4fab-bc81-f71556f20b4a")
            return L"Risparmio di energia";
        if (v.text == L"e9a42b02-d5df-448d-aa00-03f14749eb61")
            return L"Prestazioni eccellenti";
        return L"Piano " + v.text;
    case OpType::PowerSetting: {
        const std::wstring s = setting_of(op.key);
        const unsigned long n = std::wcstoul(v.text.c_str(), nullptr, 10);
        if (s == kStandbyTimeout || s == kVideoTimeout)
            return duration(n);
        if (s == kBoostMode) {
            static const wchar_t* names[] = { L"Disattivato", L"Attivo", L"Aggressivo", L"Attivo efficiente", L"Aggressivo efficiente",
                                              L"Aggressivo garantito", L"Aggressivo efficiente garantito" };
            return n < std::size(names) ? names[n] : v.text;
        }
        return v.text;
    }
    case OpType::DisplayRefresh:
        return v.text + L" Hz";
    case OpType::Appx:
        return v.text == L"present" ? L"installata" : v.text == L"absent" ? L"tolta per tutti gli utenti" : v.text;
    case OpType::WingetSource:
        return v.text == L"present" ? L"presente" : v.text == L"absent" ? L"tolta" : v.text;
    case OpType::AppSetting:
        if (!v.present)
            return L"(predefinito dell'app)";
        return v.text == L"true" ? L"sì" : v.text == L"false" ? L"no" : v.text;
    case OpType::ScheduledTask:
        return v.text == L"enabled" ? L"attiva" : v.text == L"disabled" ? L"disattivata" : v.text == L"missing" ? L"non c'è in questa versione" : v.text;
    case OpType::DesktopApp:
        return v.text == L"present" ? L"installato" : v.text == L"absent" ? L"tolto" : v.text;
    }
    return v.text;
}

} // namespace md::tweaks
