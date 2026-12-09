#include "core/tweaks/restore_file.h"

#include <cwchar>
#include <format>
#include <fstream>
#include <system_error>

namespace md::tweaks {
namespace {

std::wstring hive_name(const std::wstring& hive)
{
    return hive == L"HKLM" ? L"HKEY_LOCAL_MACHINE" : hive == L"HKU" ? L"HKEY_USERS" : L"HKEY_CURRENT_USER";
}

std::wstring quoted(const std::wstring& s)
{
    std::wstring out = L"\"";
    for (wchar_t c : s) {
        if (c == L'\\' || c == L'"')
            out += L'\\';
        out += c;
    }
    return out + L"\"";
}

std::wstring hex_list(const std::vector<uint8_t>& data)
{
    std::wstring out;
    for (size_t i = 0; i < data.size(); ++i)
        out += std::format(L"{}{:02x}", i ? L"," : L"", data[i]);
    return out;
}

std::wstring utf16_text(const std::vector<uint8_t>& data)
{
    std::wstring s(data.size() / 2, L'\0');
    for (size_t i = 0; i < s.size(); ++i)
        s[i] = static_cast<wchar_t>(data[2 * i] | (data[2 * i + 1] << 8));
    return s;
}

// `"Name"=...` with the value in the .reg syntax; `"Name"=-` deletes it.
std::wstring value_line(const std::wstring& name, const Value& v)
{
    std::wstring line = (name.empty() ? std::wstring(L"@") : quoted(name)) + L"=";
    if (!v.present)
        return line + L"-";
    if (v.reg_type == kRegDword && v.data.size() == 4) {
        const uint32_t d = v.data[0] | (v.data[1] << 8) | (v.data[2] << 16) | (static_cast<uint32_t>(v.data[3]) << 24);
        return line + std::format(L"dword:{:08x}", d);
    }
    if (v.reg_type == kRegSz) {
        const std::wstring s = utf16_text(v.data);
        if (s.find_first_of(std::wstring(L"\r\n\0", 3)) == std::wstring::npos)
            return line + quoted(s);
    }
    std::vector<uint8_t> data = v.data;
    // Strings are kept without the final NUL: the .reg form wants it.
    if (v.reg_type == kRegSz || v.reg_type == kRegExpandSz) {
        data.push_back(0);
        data.push_back(0);
    }
    if (v.reg_type == kRegBinary)
        return line + L"hex:" + hex_list(data);
    return line + std::format(L"hex({:x}):", v.reg_type) + hex_list(data);
}

std::wstring key_line(const std::wstring& hive, const std::wstring& key, bool remove)
{
    return L"[" + std::wstring(remove ? L"-" : L"") + hive_name(hive) + L"\\" + key + L"]";
}

// Service start types are registry values of the service key.
void service_lines(const SavedValue& s, std::wstring& out)
{
    const std::wstring& t = s.before.text;
    const uint32_t start = t == L"disabled" ? 4 : t == L"manual" ? 3 : 2;
    out += key_line(L"HKLM", L"SYSTEM\\CurrentControlSet\\Services\\" + s.op.key, false) + L"\n";
    out += value_line(L"Start", Value::dword(start)) + L"\n";
    out += value_line(L"DelayedAutostart", Value::dword(t == L"delayed-auto" ? 1 : 0)) + L"\n";
}

std::wstring on_off(const Value& v, const wchar_t* on, const wchar_t* off)
{
    return v.text == L"on" ? on : off;
}

// What a .reg file cannot do: the command to run, or where to change it by hand.
std::wstring manual_line(const SavedValue& s)
{
    const Op& op = s.op;
    const Value& v = s.before;
    switch (op.type) {
    case OpType::Hibernation:
        return L"powercfg /hibernate " + on_off(v, L"on", L"off");
    case OpType::ReservedStorage:
        return L"dism /Online /Set-ReservedStorageState /State:" + on_off(v, L"Enabled", L"Disabled");
    case OpType::Trim:
        return L"fsutil behavior set DisableDeleteNotify NTFS " + on_off(v, L"0", L"1");
    case OpType::PowerScheme:
        return L"powercfg /setactive " + v.text;
    case OpType::PowerSetting: {
        // key = "<scheme>/<subgroup>/<setting>"
        std::wstring parts = op.key;
        for (auto& c : parts)
            if (c == L'/')
                c = L' ';
        return std::format(L"powercfg /set{}valueindex {} {}", op.name == L"dc" ? L"dc" : L"ac", parts, v.text);
    }
    case OpType::SystemProtection:
        return std::format(L"powershell -Command \"{}-ComputerRestore -Drive '{}\\'\"", v.text == L"on" ? L"Enable" : L"Disable", op.key);
    case OpType::Appx: {
        const std::wstring name = op.key.substr(0, op.key.find(L'_'));
        if (v.text == L"present")
            return name == L"Microsoft.WindowsStore" ? std::wstring(L"wsreset -i")
                                                     : L"start ms-windows-store://pdp/?PFN=" + op.key + L"   (poi «Ottieni» nel Microsoft Store)";
        return L"powershell -Command \"Get-AppxPackage -AllUsers " + name + L" | Remove-AppxPackage -AllUsers\"";
    }
    case OpType::ScheduledTask:
        if (v.text == L"missing")
            return {};
        return L"schtasks /change /tn \"" + op.key + L"\" " + (v.text == L"enabled" ? L"/enable" : L"/disable");
    case OpType::DesktopApp:
        if (v.text != L"present")
            return {};
        return op.key == L"edge" ? L"start https://www.microsoft.com/edge   (poi installa Microsoft Edge)"
                                 : L"start https://www.microsoft.com/microsoft-365/onedrive/download   (poi installa OneDrive)";
    case OpType::WingetSource:
        return v.text == L"present" ? L"winget source add --name " + op.key + L" --arg https://storeedgefd.dsx.mp.microsoft.com/v9.0 --type Microsoft.Rest"
                                    : L"winget source remove --name " + op.key;
    default:
        return {};
    }
}

} // namespace

void add_current_values(Backend& b, const std::wstring& title, const std::vector<Step>& steps, std::vector<SavedValue>& saved)
{
    auto add = [&](const Op& op, const Value& before) {
        for (const auto& s : saved)
            if (s.op == op)
                return;
        saved.push_back({ title, op, before });
    };
    // Against the exact values applying writes: a step that only "also matches" (e.g. missing) is
    // still written, so its state before must be in the file.
    std::vector<Step> exact = steps;
    for (auto& s : exact)
        s.also_matches.clear();
    const ItemState st = read_state(b, exact);
    for (size_t i = 0; i < steps.size() && i < st.steps.size(); ++i) {
        if (st.steps[i] != StepState::Differs || !st.current[i])
            continue;
        const Step& step = steps[i];
        if (step.op.type == OpType::RegistryValue && step.value.present && !b.key_exists(step.op.hive, step.op.key))
            add(Op{ OpType::RegistryKey, step.op.hive, step.op.key, L"" }, Value::absent());
        add(step.op, *st.current[i]);
    }
}

std::wstring restore_file_text(const std::vector<SavedValue>& saved, const std::wstring& title, const std::wstring& when)
{
    std::wstring out = L"Windows Registry Editor Version 5.00\n\n";
    out += L"; MegaDebloater · file di ripristino\n";
    out += L"; " + title + L" · " + when + L"\n";
    out += L"; Rimette i valori com'erano prima di questa modifica: doppio clic sul file, poi «Sì».\n";
    out += L"; Windows chiede la conferma come amministratore per i valori di HKEY_LOCAL_MACHINE.\n";
    out += L"; Alcune impostazioni si vedono dopo il riavvio di Esplora file, la disconnessione o il riavvio del PC.\n";

    std::vector<const SavedValue*> manual;
    std::vector<const SavedValue*> displays;
    for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
        const SavedValue& s = *it;
        switch (s.op.type) {
        case OpType::RegistryValue:
            out += L"\n; " + s.item_title + L"\n";
            out += key_line(s.op.hive, s.op.key, false) + L"\n";
            out += value_line(s.op.name, s.before) + L"\n";
            break;
        case OpType::RegistryKey:
            out += L"\n; " + s.item_title + L"\n";
            out += key_line(s.op.hive, s.op.key, !s.before.present) + L"\n";
            break;
        case OpType::Service:
            out += L"\n; " + s.item_title + L" (vale dal prossimo riavvio)\n";
            service_lines(s, out);
            break;
        case OpType::DisplayRefresh:
        case OpType::AppSetting:
            displays.push_back(&s);
            break;
        default:
            manual.push_back(&s);
            break;
        }
    }

    if (!manual.empty() || !displays.empty()) {
        out += L"\n; ----------------------------------------------------------------\n";
        out += L"; Da rimettere a mano: un file .reg non può farlo.\n";
    }
    if (!manual.empty()) {
        out += L"; Apri «Prompt dei comandi» come amministratore e scrivi, una riga alla volta:\n";
        // The active power scheme last, so that the power settings written before it take effect.
        bool power_setting = false, scheme = false;
        std::wstring scheme_line;
        for (const SavedValue* s : manual) {
            if (s->op.type == OpType::PowerScheme) {
                scheme = true;
                scheme_line = manual_line(*s);
                continue;
            }
            power_setting = power_setting || s->op.type == OpType::PowerSetting;
            const std::wstring line = manual_line(*s);
            if (!line.empty())
                out += L";   " + line + L"      (" + s->item_title + L")\n";
        }
        if (scheme)
            out += L";   " + scheme_line + L"\n";
        else if (power_setting)
            out += L";   powercfg /setactive scheme_current\n";
        for (const SavedValue* s : manual)
            if (s->op.type == OpType::SystemProtection && s->before.text != L"on")
                out += L"; Attenzione: spegnere la Protezione sistema cancella i punti di ripristino di " + s->op.key + L".\n";
    }
    for (const SavedValue* s : displays) {
        if (s->op.type == OpType::AppSetting)
            out += L"; " + s->item_title + L": " + describe_target(s->op) + L" era «" + describe_value(s->op, s->before) +
                   L"». Si rimette dalle impostazioni dell'app (o spegnendo l'interruttore in MegaDebloater).\n";
        else
            out += L"; " + s->item_title + L": era " + describe_value(s->op, s->before) +
                   L". Impostazioni → Sistema → Schermo → Schermo avanzato → Scegli una frequenza di aggiornamento.\n";
    }
    return out;
}

std::wstring restore_file_name(const std::wstring& stamp, const std::wstring& title)
{
    std::wstring name = stamp + L" " + title;
    for (auto& c : name)
        if (c < 32 || std::wcschr(L"<>:\"/\\|?*", c))
            c = L'-';
    while (!name.empty() && (name.back() == L' ' || name.back() == L'.'))
        name.pop_back();
    return name + L".reg";
}

bool write_restore_file(const std::filesystem::path& file, const std::wstring& text, std::wstring* error)
{
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (ec) {
        if (error)
            *error = L"non riesco a creare la cartella " + file.parent_path().wstring();
        return false;
    }
    std::string bytes = "\xFF\xFE";
    auto put = [&](wchar_t c) {
        bytes += static_cast<char>(c & 0xFF);
        bytes += static_cast<char>((c >> 8) & 0xFF);
    };
    for (wchar_t c : text) {
        if (c == L'\n')
            put(L'\r');
        put(c);
    }
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    f.close();
    if (!f) {
        if (error)
            *error = L"non riesco a scrivere " + file.wstring();
        return false;
    }
    return true;
}

} // namespace md::tweaks
