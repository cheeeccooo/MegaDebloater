// Tweak engine on a fake registry (plan, 7.3 and 7.7): every catalog item is applied after its
// restore file is written; importing the file must bring the fake system back exactly as it was.

#include "core/settings_link.h"
#include "core/tweaks/catalog.h"
#include "core/tweaks/engine.h"
#include "core/tweaks/restore_file.h"
#include "core/tweaks/setup_actions.h"
#include "core/tweaks/startup.h"
#include "platform/change_watch.h"
#include "platform/system_ops.h"
#include "platform/fileops.h"
#include "platform/strings.h"

#include <doctest/doctest.h>

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

using namespace md;
using namespace md::tweaks;
using md::tweaks::StartupEntry;

namespace {

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(towlower(c));
    return s;
}

// In-memory registry and system: case-insensitive keys, parents created with their children.
struct FakeBackend : Backend {
    std::map<std::wstring, Value> values;  // "hklm\key|name"
    std::set<std::wstring> keys;           // "hklm\key"
    std::map<std::wstring, Value> others;  // "type|key|name"
    std::set<std::wstring> fail_on;        // targets whose write fails
    int writes = 0;

    static std::wstring key_id(const std::wstring& hive, const std::wstring& key) { return lower(hive + L"\\" + key); }
    static std::wstring id(const Op& op)
    {
        if (op.type == OpType::RegistryValue)
            return key_id(op.hive, op.key) + L"|" + lower(op.name);
        if (op.type == OpType::RegistryKey)
            return key_id(op.hive, op.key);
        return std::wstring(op_type_name(op.type)) + L"|" + op.key + L"|" + op.name;
    }
    void create_path(const std::wstring& hive, const std::wstring& key)
    {
        for (size_t pos = 0;;) {
            pos = key.find(L'\\', pos);
            keys.insert(key_id(hive, pos == std::wstring::npos ? key : key.substr(0, pos)));
            if (pos == std::wstring::npos)
                break;
            ++pos;
        }
    }
    void set(const std::wstring& hive, const std::wstring& key, const std::wstring& name, const Value& v)
    {
        create_path(hive, key);
        values[key_id(hive, key) + L"|" + lower(name)] = v;
    }

    std::optional<Value> read(const Op& op, std::wstring* error) override
    {
        if (op.type == OpType::RegistryValue) {
            const auto it = values.find(id(op));
            return it == values.end() ? Value::absent() : it->second;
        }
        if (op.type == OpType::RegistryKey)
            return keys.count(id(op)) ? Value::key_present() : Value::absent();
        const auto it = others.find(id(op));
        if (it == others.end()) {
            if (op.type == OpType::Appx || op.type == OpType::WingetSource)
                return Value::of_text(L"present");  // a fresh Windows has its apps and msstore
            if (op.type == OpType::AppSetting)
                return Value::absent();  // the app's defaults
            if (op.type == OpType::ScheduledTask)
                return Value::of_text(L"enabled");
            if (op.type == OpType::DesktopApp)
                return Value::of_text(L"present");
            if (error)
                *error = L"non c'è";
            return std::nullopt;
        }
        return it->second;
    }
    bool write(const Op& op, const Value& v, std::wstring* error) override
    {
        ++writes;
        if (fail_on.count(id(op))) {
            if (error)
                *error = L"scrittura rifiutata";
            return false;
        }
        if (op.type == OpType::RegistryValue) {
            if (v.present) {
                create_path(op.hive, op.key);
                values[id(op)] = v;
            } else {
                values.erase(id(op));
            }
            return true;
        }
        if (op.type == OpType::RegistryKey) {
            const std::wstring k = id(op);
            if (v.present) {
                create_path(op.hive, op.key);
                return true;
            }
            for (const auto& other : keys)
                if (other.size() > k.size() && other.rfind(k + L"\\", 0) == 0) {
                    if (error)
                        *error = L"non vuota";
                    return false;
                }
            for (const auto& [vid, _] : values)
                if (vid.rfind(k + L"|", 0) == 0) {
                    if (error)
                        *error = L"non vuota";
                    return false;
                }
            keys.erase(k);
            return true;
        }
        if (!others.count(id(op)) && op.type != OpType::Appx && op.type != OpType::WingetSource && op.type != OpType::AppSetting &&
            op.type != OpType::ScheduledTask && op.type != OpType::DesktopApp) {
            if (error)
                *error = L"non c'è";
            return false;
        }
        others[id(op)] = v;
        return true;
    }
    bool key_exists(const std::wstring& hive, const std::wstring& key) override { return keys.count(key_id(hive, key)) != 0; }

    bool same_as(const FakeBackend& o) const { return values == o.values && keys == o.keys && others == o.others; }
    // After a restore file: the same values; keys of before still there (empty parents created by
    // the app may stay, they hold nothing).
    bool same_values_as(const FakeBackend& o) const
    {
        // Apps and winget's source are "present" when not written: the same as written "present".
        auto normal = [](std::map<std::wstring, Value> m) {
            std::erase_if(m, [](const auto& kv) {
                return ((kv.first.rfind(L"appx|", 0) == 0 || kv.first.rfind(L"winget-source|", 0) == 0) && kv.second.text == L"present") ||
                       (kv.first.rfind(L"app-setting|", 0) == 0 && !kv.second.present) ||
                       (kv.first.rfind(L"scheduled-task|", 0) == 0 && kv.second.text == L"enabled") ||
                       (kv.first.rfind(L"desktop-app|", 0) == 0 && kv.second.text == L"present");
            });
            return m;
        };
        if (values != o.values || normal(others) != normal(o.others))
            return false;
        return std::all_of(o.keys.begin(), o.keys.end(), [&](const std::wstring& k) { return keys.count(k) != 0; });
    }
};

// A fresh Windows: the other kinds at their usual state.
FakeBackend fresh_system()
{
    FakeBackend b;
    b.keys.insert(L"hkcu\\software");
    b.keys.insert(L"hklm\\software");
    b.set(L"HKLM", L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion", Value::string(L"25H2"));
    b.others[L"service|DiagTrack|"] = Value::of_text(L"auto");
    b.others[L"service|WSAIFabricSvc|"] = Value::of_text(L"auto");
    b.others[L"hibernation||"] = Value::of_text(L"on");
    b.others[L"reserved-storage||"] = Value::of_text(L"on");
    b.others[L"trim||"] = Value::of_text(L"off");
    b.others[L"power-scheme||"] = Value::of_text(L"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c");
    b.others[L"system-protection|C:|"] = Value::of_text(L"off");
    return b;
}

std::string read_text(const std::filesystem::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

Catalog real_catalog()
{
    std::wstring error;
    auto c = parse_catalog(read_text(std::filesystem::path(MD_SOURCE_DIR) / "data" / "catalog.json"), &error);
    REQUIRE_MESSAGE(c.has_value(), to_utf8(error));
    return *c;
}

const Op kAdvanced{ OpType::RegistryValue, L"HKCU", L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"HideFileExt" };

// Imports a .reg file into the fake system the way regedit does: keys (created, or removed with
// everything below), values (dword, strings, hex), deletions. The service keys become the service
// start type, as Windows reads them at the next start.
void import_reg(FakeBackend& b, const std::wstring& text)
{
    std::wistringstream in(text);
    std::wstring line, hive, key;
    const std::wstring services_key = L"SYSTEM\\CurrentControlSet\\Services\\";
    std::map<std::wstring, std::pair<uint32_t, uint32_t>> services;  // name -> Start, DelayedAutostart
    REQUIRE(std::getline(in, line));
    REQUIRE(line == L"Windows Registry Editor Version 5.00");
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == L';')
            continue;
        if (line[0] == L'[') {
            const bool remove = line[1] == L'-';
            const std::wstring path = line.substr(remove ? 2 : 1, line.size() - (remove ? 3 : 2));
            const size_t slash = path.find(L'\\');
            REQUIRE(slash != std::wstring::npos);
            const std::wstring h = path.substr(0, slash);
            REQUIRE((h == L"HKEY_CURRENT_USER" || h == L"HKEY_LOCAL_MACHINE" || h == L"HKEY_USERS"));
            hive = h == L"HKEY_LOCAL_MACHINE" ? L"HKLM" : h == L"HKEY_USERS" ? L"HKU" : L"HKCU";
            key = path.substr(slash + 1);
            if (remove) {
                const std::wstring k = FakeBackend::key_id(hive, key);
                std::erase_if(b.keys, [&](const std::wstring& x) { return x == k || x.rfind(k + L"\\", 0) == 0; });
                std::erase_if(b.values, [&](const auto& v) { return v.first.rfind(k + L"|", 0) == 0 || v.first.rfind(k + L"\\", 0) == 0; });
                key.clear();
            } else if (!key.starts_with(services_key)) {
                b.create_path(hive, key);
            }
            continue;
        }
        REQUIRE_FALSE(key.empty());
        std::wstring name;
        size_t i = 1;
        if (line[0] != L'@') {
            REQUIRE(line[0] == L'"');
            for (; line[i] != L'"'; ++i) {
                if (line[i] == L'\\')
                    ++i;
                name += line[i];
            }
            ++i;
        }
        REQUIRE(line[i] == L'=');
        const std::wstring rhs = line.substr(i + 1);
        Value v;
        if (rhs == L"-") {
            v = Value::absent();
        } else if (rhs.starts_with(L"dword:")) {
            REQUIRE(rhs.size() == 14);
            v = Value::dword(std::stoul(rhs.substr(6), nullptr, 16));
        } else if (rhs[0] == L'"') {
            std::wstring str;
            for (size_t j = 1; rhs[j] != L'"'; ++j) {
                if (rhs[j] == L'\\')
                    ++j;
                str += rhs[j];
            }
            v = Value::string(str);
        } else {
            uint32_t type = kRegBinary;
            if (rhs.starts_with(L"hex("))
                type = std::stoul(rhs.substr(4), nullptr, 16);
            else
                REQUIRE(rhs.starts_with(L"hex:"));
            std::vector<uint8_t> data;
            for (size_t j = rhs.find(L':') + 1; j + 1 < rhs.size(); j += 3)
                data.push_back(static_cast<uint8_t>(std::stoul(rhs.substr(j, 2), nullptr, 16)));
            if ((type == kRegSz || type == kRegExpandSz) && data.size() >= 2)
                data.resize(data.size() - 2);  // the app keeps strings without the final NUL
            v.present = true;
            v.reg_type = type;
            v.data = data;
        }
        if (key.starts_with(services_key)) {
            REQUIRE(v.reg_type == kRegDword);
            auto& sv = services[key.substr(services_key.size())];
            (name == L"Start" ? sv.first : sv.second) = v.data[0];
            continue;
        }
        const std::wstring id = FakeBackend::id(Op{ OpType::RegistryValue, hive, key, name });
        if (v.present)
            b.values[id] = v;
        else
            b.values.erase(id);
    }
    for (const auto& [name, sv] : services)
        b.others[L"service|" + name + L"|"] =
            Value::of_text(sv.first == 4 ? L"disabled" : sv.first == 3 ? L"manual" : sv.second ? L"delayed-auto" : L"auto");
}

bool in_reg_file(OpType t)
{
    return t == OpType::RegistryValue || t == OpType::RegistryKey || t == OpType::Service;
}

// Like the app: the restore file first, then the change. Then the file is imported and the
// commands it lists for the rest are "run": the system must be back as it was.
std::wstring check_round_trip(FakeBackend& b, const std::wstring& title, const std::vector<Step>& steps)
{
    const FakeBackend before = b;
    std::vector<SavedValue> saved;
    add_current_values(b, title, steps, saved);
    const std::wstring text = restore_file_text(saved, title, L"2026-12-06 19:11");
    const auto r = apply_steps(b, L"x", title, steps);
    REQUIRE(r.ok);
    CHECK(read_state(b, steps).active);
    import_reg(b, text);
    for (const auto& sv : saved)
        if (!in_reg_file(sv.op.type)) {
            CHECK(text.find(sv.item_title) != std::wstring::npos);
            b.others[FakeBackend::id(sv.op)] = sv.before;
        }
    CHECK(b.same_values_as(before));
    return text;
}

} // namespace

TEST_CASE("values and their description")
{
    CHECK(Value::dword(0x01020304).data == std::vector<uint8_t>{ 4, 3, 2, 1 });
    CHECK(describe_value(kAdvanced, Value::dword(0)) == L"0");
    CHECK(describe_value(kAdvanced, Value::absent()) == L"(assente)");
    CHECK(describe_value(kAdvanced, Value::string(L"506")) == L"«506»");
    CHECK(describe_target(kAdvanced) == L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced → HideFileExt");
    const Op sleep{ OpType::PowerSetting, L"", L"381b4222-f694-41f0-9685-ff5bb260df2e/238c9fa8-0aad-41ed-83f4-97be242c8f20/29f6c1db-86da-48c5-9fdb-f2b67b1f44da", L"dc" };
    CHECK(describe_value(sleep, Value::of_text(L"1800")) == L"30 min");
    CHECK(describe_value(sleep, Value::of_text(L"0")) == L"Mai");
    CHECK(describe_target(sleep) == L"Sospensione dopo (a batteria)");
    CHECK(describe_value(Op{ OpType::Service, L"", L"DiagTrack", L"" }, Value::of_text(L"disabled")) == L"Disabilitato");
    for (auto t : { OpType::RegistryValue, OpType::RegistryKey, OpType::Service, OpType::Hibernation, OpType::ReservedStorage, OpType::Trim,
                    OpType::PowerScheme, OpType::PowerSetting, OpType::DisplayRefresh, OpType::SystemProtection })
        CHECK(op_type_from_name(op_type_name(t)) == t);
}

TEST_CASE("a new value: the restore file deletes it and the key the app created for it")
{
    FakeBackend b = fresh_system();
    const Op op{ OpType::RegistryValue, L"HKCU", L"Software\\Policies\\Microsoft\\Windows\\Explorer", L"DisableSearchBoxSuggestions" };
    const std::wstring text = check_round_trip(b, L"Ricerca senza Bing", { { op, Value::dword(1) } });
    CHECK(text.find(L"[-HKEY_CURRENT_USER\\Software\\Policies\\Microsoft\\Windows\\Explorer]") != std::wstring::npos);
    CHECK_FALSE(b.key_exists(L"HKCU", L"Software\\Policies\\Microsoft\\Windows\\Explorer"));
}

TEST_CASE("an existing value: the restore file brings back type and bytes")
{
    FakeBackend b = fresh_system();
    b.set(kAdvanced.hive, kAdvanced.key, kAdvanced.name, Value::dword(1));
    const std::wstring text = check_round_trip(b, L"Estensioni", { { kAdvanced, Value::dword(0) } });
    CHECK(text.find(L"\"HideFileExt\"=dword:00000001") != std::wstring::npos);
    CHECK(text.find(L"[-") == std::wstring::npos);  // the key existed: nothing is removed
}

TEST_CASE("steps already in place are not touched and not saved")
{
    FakeBackend b = fresh_system();
    b.set(kAdvanced.hive, kAdvanced.key, kAdvanced.name, Value::dword(0));
    const int writes = b.writes;
    std::vector<SavedValue> saved;
    add_current_values(b, L"X", { { kAdvanced, Value::dword(0) } }, saved);
    CHECK(saved.empty());
    const auto r = apply_steps(b, L"x", L"X", { { kAdvanced, Value::dword(0) } });
    CHECK(r.ok);
    CHECK(r.changes.empty());
    CHECK(r.already == 1);
    CHECK(b.writes == writes);
}

TEST_CASE("a failing step puts back the steps done before it")
{
    FakeBackend b = fresh_system();
    const FakeBackend before = b;
    const Op a{ OpType::RegistryValue, L"HKCU", L"Software\\A", L"One" };
    const Op c{ OpType::RegistryValue, L"HKCU", L"Software\\A", L"Two" };
    b.fail_on.insert(FakeBackend::id(c));
    const auto r = apply_steps(b, L"x", L"X", { { a, Value::dword(1) }, { c, Value::dword(2) } });
    CHECK_FALSE(r.ok);
    CHECK(r.changes.empty());
    CHECK(r.rollback_ok);
    CHECK(r.error.find(L"Two") != std::wstring::npos);
    b.fail_on.clear();
    CHECK(b.same_as(before));
}

TEST_CASE("classic context menu: the restore file removes the key, and puts it back")
{
    const Catalog c = real_catalog();
    const Item* it = c.find(L"explorer.classic-menu");
    REQUIRE(it);
    const std::wstring clsid = L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}";
    // On: an empty InprocServer32 key is enough to keep the classic menu, so it must go.
    FakeBackend b = fresh_system();
    check_round_trip(b, it->title, it->steps);
    CHECK_FALSE(b.key_exists(L"HKCU", clsid + L"\\InprocServer32"));
    // Off ("come Windows") from the applied state: the file recreates key and empty default value.
    REQUIRE(apply_steps(b, it->id, it->title, it->steps).ok);
    const std::wstring text = check_round_trip(b, it->title, it->windows_default);
    CHECK(text.find(L"@=\"\"") != std::wstring::npos);
    CHECK(b.key_exists(L"HKCU", clsid + L"\\InprocServer32"));

    // A key that is not empty is not removed by the engine: the write fails and nothing stays changed.
    b.set(L"HKCU", clsid, L"Other", Value::dword(1));
    const auto r2 = apply_steps(b, L"x", L"X", { { Op{ OpType::RegistryKey, L"HKCU", clsid, L"" }, Value::absent() } });
    CHECK_FALSE(r2.ok);
    CHECK(b.key_exists(L"HKCU", clsid));
}

TEST_CASE("%DisplayVersion% is resolved from the registry")
{
    FakeBackend b = fresh_system();
    const Op op{ OpType::RegistryValue, L"HKLM", L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate", L"TargetReleaseVersionInfo" };
    const auto r = apply_steps(b, L"adv.lock-version", L"Blocca", { { op, Value::string(L"%DisplayVersion%") } });
    REQUIRE(r.ok);
    CHECK(r.changes[0].after == Value::string(L"25H2"));
    CHECK(read_state(b, { { op, Value::string(L"%DisplayVersion%") } }).active);
    b.values.erase(L"hklm\\software\\microsoft\\windows nt\\currentversion|displayversion");
    CHECK_FALSE(read_state(b, { { op, Value::string(L"%DisplayVersion%") } }).readable);
}

TEST_CASE("read_state: unreadable steps make the item not readable")
{
    FakeBackend b = fresh_system();
    b.others.erase(L"reserved-storage||");
    const auto st = read_state(b, { { Op{ OpType::ReservedStorage, L"", L"", L"" }, Value::of_text(L"off") } });
    CHECK_FALSE(st.readable);
    CHECK_FALSE(st.active);
    CHECK(st.steps[0] == StepState::Unreadable);
}

TEST_CASE("read_state: «in parte» when only some values are in place")
{
    FakeBackend b = fresh_system();
    const Op policy{ OpType::RegistryValue, L"HKLM", L"SOFTWARE\\Policies\\Test", L"Allow" };
    const Op settings{ OpType::RegistryValue, L"HKLM", L"SOFTWARE\\Test\\Settings", L"Allow" };
    const std::vector<Step> steps = { { policy, Value::dword(1) }, { settings, Value::dword(1) } };

    auto st = read_state(b, steps);
    CHECK_FALSE(st.active);
    CHECK_FALSE(st.partial);

    // Switched off in Settings, no policy: the item is half done.
    b.set(L"HKLM", L"SOFTWARE\\Test\\Settings", L"Allow", Value::dword(1));
    st = read_state(b, steps);
    CHECK_FALSE(st.active);
    CHECK(st.partial);
    CHECK(st.steps[0] == StepState::Differs);
    CHECK(st.steps[1] == StepState::Matches);

    // Applying completes it and touches only the missing value.
    const auto r = apply_steps(b, L"t", L"T", steps);
    REQUIRE(r.ok);
    CHECK(r.changes.size() == 1);
    CHECK(r.already == 1);
    st = read_state(b, steps);
    CHECK(st.active);
    CHECK_FALSE(st.partial);

    // Unreadable: neither.
    const std::vector<Step> mixed = { { policy, Value::dword(1) }, { Op{ OpType::ReservedStorage, L"", L"", L"" }, Value::of_text(L"off") } };
    b.others.erase(L"reserved-storage||");
    st = read_state(b, mixed);
    CHECK_FALSE(st.readable);
    CHECK_FALSE(st.partial);
}

TEST_CASE("restore file: the .reg syntax of every kind of value")
{
    const std::wstring k = L"Software\\Test";
    Value expand = Value::string(L"%SystemRoot%\\x", true);
    Value binary;
    binary.present = true;
    binary.reg_type = kRegBinary;
    binary.data = { 0x01, 0xab };
    std::vector<SavedValue> saved = {
        { L"Uno", Op{ OpType::RegistryValue, L"HKCU", k, L"D" }, Value::dword(0x1f) },
        { L"Due", Op{ OpType::RegistryValue, L"HKLM", k, L"S" }, Value::string(L"a\"b\\c") },
        { L"Tre", Op{ OpType::RegistryValue, L"HKCU", k, L"" }, Value::string(L"") },
        { L"Quattro", Op{ OpType::RegistryValue, L"HKCU", k, L"E" }, expand },
        { L"Cinque", Op{ OpType::RegistryValue, L"HKCU", k, L"B" }, binary },
        { L"Sei", Op{ OpType::RegistryValue, L"HKCU", k, L"Q" }, Value::qword(1) },
        { L"Sette", Op{ OpType::RegistryValue, L"HKCU", k, L"Gone" }, Value::absent() },
        { L"Otto", Op{ OpType::RegistryKey, L"HKCU", k + L"\\K", L"" }, Value::absent() },
        { L"DiagTrack", Op{ OpType::Service, L"", L"DiagTrack", L"" }, Value::of_text(L"delayed-auto") },
        { L"Ibernazione", Op{ OpType::Hibernation, L"", L"", L"" }, Value::of_text(L"on") },
        { L"Spazio riservato", Op{ OpType::ReservedStorage, L"", L"", L"" }, Value::of_text(L"on") },
        { L"TRIM", Op{ OpType::Trim, L"", L"", L"" }, Value::of_text(L"on") },
        { L"Schermo", Op{ OpType::PowerSetting, L"", L"s/g/x", L"dc" }, Value::of_text(L"600") },
        { L"Protezione", Op{ OpType::SystemProtection, L"", L"C:", L"" }, Value::of_text(L"off") },
        { L"Monitor", Op{ OpType::DisplayRefresh, L"", L"\\\\.\\DISPLAY1", L"" }, Value::of_text(L"60") },
    };
    const std::wstring t = restore_file_text(saved, L"Prova", L"2026-12-06 19:11");
    CHECK(t.starts_with(L"Windows Registry Editor Version 5.00\n\n"));
    CHECK(t.find(L"; Prova · 2026-12-06 19:11") != std::wstring::npos);
    for (const wchar_t* line : {
             L"[HKEY_CURRENT_USER\\Software\\Test]\n\"D\"=dword:0000001f\n",
             L"[HKEY_LOCAL_MACHINE\\Software\\Test]\n\"S\"=\"a\\\"b\\\\c\"\n",
             L"\n@=\"\"\n",
             L"\"E\"=hex(2):25,00,53,00,79,00,73,00,74,00,65,00,6d,00,52,00,6f,00,6f,00,74,00,25,00,5c,00,78,00,00,00\n",
             L"\"B\"=hex:01,ab\n",
             L"\"Q\"=hex(b):01,00,00,00,00,00,00,00\n",
             L"\"Gone\"=-\n",
             L"[-HKEY_CURRENT_USER\\Software\\Test\\K]\n",
             L"[HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\DiagTrack]\n\"Start\"=dword:00000002\n\"DelayedAutostart\"=dword:00000001\n",
             L";   powercfg /hibernate on",
             L";   dism /Online /Set-ReservedStorageState /State:Enabled",
             L";   fsutil behavior set DisableDeleteNotify NTFS 0",
             L";   powercfg /setdcvalueindex s g x 600",
             L";   powercfg /setactive scheme_current\n",
             L";   powershell -Command \"Disable-ComputerRestore -Drive 'C:\\'\"",
             L"cancella i punti di ripristino di C:",
             L"; Monitor: era 60 Hz.",
         })
        CHECK_MESSAGE(t.find(line) != std::wstring::npos, to_utf8(line));
    // Reverse order: the last value saved comes first.
    CHECK(t.find(L"\"Gone\"=-") < t.find(L"\"D\"=dword"));

    CHECK(restore_file_name(L"2026-12-06 19-11-44", L"Prova: a/b?") == L"2026-12-06 19-11-44 Prova- a-b-.reg");

    const auto dir = std::filesystem::temp_directory_path() / L"md_test_restore_file";
    std::filesystem::remove_all(dir);
    REQUIRE(write_restore_file(dir / L"sub" / L"x.reg", L"Windows Registry Editor Version 5.00\n\n; è\n", nullptr));
    const std::string bytes = read_text(dir / L"sub" / L"x.reg");
    REQUIRE(bytes.size() > 4);
    CHECK(bytes.substr(0, 4) == std::string("\xFF\xFEW\0", 4));
    CHECK(bytes.find(std::string("\r\0\n\0", 4)) != std::string::npos);
    std::filesystem::remove_all(dir);
}

TEST_CASE("the embedded catalog is valid")
{
    const Catalog c = real_catalog();
    CHECK(c.items.size() >= 30);
    std::set<std::wstring> ids;
    std::map<std::wstring, int> per_tab;
    int advanced = 0;
    for (const auto& it : c.items) {
        CHECK(ids.insert(it.id).second);
        CHECK(c.group(it.group) != nullptr);
        CHECK(it.impact >= 0);
        CHECK(it.impact <= kMaxImpact);
        ++per_tab[c.tab_of(it)];
        advanced += it.advanced ? 1 : 0;
        if (it.advanced)
            CHECK_FALSE(it.suggested);
    }
    // Every tab has something, and the risky items sit in the danger zone of their topic.
    for (const auto& t : c.tabs)
        CHECK_MESSAGE(per_tab[t.id] > 0, to_utf8(t.id));
    CHECK(advanced == 12);
    CHECK(c.tab_of(*c.find(L"adv.store")) == L"apps");
    CHECK(c.tab_of(*c.find(L"app.weather")) == L"apps");
    CHECK(c.find(L"start.recommendations") != nullptr);
    CHECK(c.find(L"adv.diagtrack")->steps[0].op.type == OpType::Service);
    CHECK(c.tab_of(*c.find(L"adv.diagtrack")) == L"privacy");
    CHECK(c.tab_of(*c.find(L"adv.hvci")) == L"gaming");
    CHECK(c.tab_of(*c.find(L"adv.hibernation")) == L"system");
}

TEST_CASE("read_state: «alsoMatches» counts the states Windows shows the same way")
{
    FakeBackend b = fresh_system();
    const Op op{ OpType::RegistryValue, L"HKCU", L"Software\\Test\\Privacy", L"Offers" };
    Step step{ op, Value::dword(0), { Value::dword(2), Value::absent() } };

    // Missing: off for Windows, so applied.
    auto st = read_state(b, { step });
    CHECK(st.active);
    // 2 (chosen at setup): also off.
    b.set(L"HKCU", L"Software\\Test\\Privacy", L"Offers", Value::dword(2));
    CHECK(read_state(b, { step }).active);
    // 1: on, not applied.
    b.set(L"HKCU", L"Software\\Test\\Privacy", L"Offers", Value::dword(1));
    st = read_state(b, { step });
    CHECK_FALSE(st.active);
    CHECK_FALSE(st.partial);
    // Applying writes the main value, and the restore file brings back the 1.
    const auto r = apply_steps(b, L"t", L"T", { step });
    REQUIRE(r.ok);
    REQUIRE(r.changes.size() == 1);
    CHECK(b.read(op, nullptr) == Value::dword(0));
    CHECK(r.changes[0].before == Value::dword(1));

    // Without alternatives a missing value is not applied.
    FakeBackend clean = fresh_system();
    CHECK_FALSE(read_state(clean, { Step{ op, Value::dword(0) } }).active);
}

TEST_CASE("catalog items write the same keys as Windows Settings, as well as the policy")
{
    const Catalog c = real_catalog();
    auto writes = [&](const wchar_t* id, const wchar_t* hive, const wchar_t* key, const wchar_t* name, uint32_t on, std::optional<uint32_t> off) {
        const Item* it = c.find(id);
        REQUIRE(it != nullptr);
        const Op op{ OpType::RegistryValue, hive, key, name };
        const auto step = std::find_if(it->steps.begin(), it->steps.end(), [&](const Step& s) { return s.op == op; });
        REQUIRE_MESSAGE(step != it->steps.end(), to_utf8(std::wstring(id) + L" " + name));
        CHECK(step->value == Value::dword(on));
        const auto back = std::find_if(it->windows_default.begin(), it->windows_default.end(), [&](const Step& s) { return s.op == op; });
        REQUIRE(back != it->windows_default.end());
        CHECK(back->value == (off ? Value::dword(*off) : Value::absent()));
    };
    // «Invia dati di diagnostica facoltativi» in Settings, and the policy.
    const wchar_t* settings_dc = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\DataCollection";
    writes(L"telemetry.minimum", L"HKLM", settings_dc, L"AllowTelemetry", 1, 3);
    writes(L"telemetry.minimum", L"HKLM", settings_dc, L"MaxTelemetryAllowed", 1, 3);
    writes(L"telemetry.minimum", L"HKLM", L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowTelemetry", 1, std::nullopt);
    // «Frequenza del feedback: Mai» in Settings, and the policy.
    writes(L"telemetry.feedback", L"HKCU", L"Software\\Microsoft\\Siuf\\Rules", L"NumberOfSIUFInPeriod", 0, std::nullopt);
    writes(L"telemetry.feedback", L"HKLM", L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"DoNotShowFeedbackNotifications", 1,
           std::nullopt);
    // «Widget» of the lock screen in Settings, and the policy.
    writes(L"lock.widgets", L"HKCU", L"Software\\Microsoft\\Windows\\CurrentVersion\\Lock Screen", L"LockScreenWidgetsEnabled", 0, 1);
    writes(L"lock.widgets", L"HKLM", L"SOFTWARE\\Policies\\Microsoft\\Dsh", L"DisableWidgetsOnLockScreen", 1, std::nullopt);
    // Privacy switches kept by Settings in its own store (CPSS\Store\<name>\Value), with the old key it
    // copies them to: both, or Settings keeps showing the old state.
    const wchar_t* store = L"Software\\Microsoft\\Windows\\CurrentVersion\\CPSS\\Store\\";
    writes(L"privacy.advertising-id", L"HKCU", (std::wstring(store) + L"AdvertisingInfo").c_str(), L"Value", 0, 1);
    writes(L"privacy.advertising-id", L"HKCU", L"Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", 0, 1);
    writes(L"privacy.personalized-offers", L"HKCU", (std::wstring(store) + L"PersonalizedOffersEnabled").c_str(), L"Value", 0, 1);
    writes(L"privacy.personalized-offers", L"HKCU", L"Software\\Microsoft\\Windows\\CurrentVersion\\Privacy", L"PersonalizedOffersEnabled", 0, 1);
    writes(L"telemetry.inking", L"HKCU", (std::wstring(store) + L"ImproveInkingAndTyping").c_str(), L"Value", 0, 1);
    writes(L"telemetry.inking", L"HKCU", L"Software\\Microsoft\\Input\\TIPC", L"Enabled", 0, 1);
    writes(L"telemetry.minimum", L"HKLM", L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\CPSS\\Store\\AllowTelemetry", L"Value", 1, 3);
    // «Offerte personalizzate» from 25H2, «Esperienze personalizzate» before: never both on one PC.
    const Item* offers = c.find(L"privacy.personalized-offers");
    const Item* tailored = c.find(L"privacy.tailored");
    REQUIRE(offers != nullptr);
    REQUIRE(tailored != nullptr);
    CHECK(offers->min_build == tailored->max_build + 1);
    // TaskbarDa is protected by Windows (UCPD): the item must not try to write it, or it would always fail.
    for (const auto& it : c.items)
        for (const auto& s : it.steps)
            CHECK_MESSAGE(_wcsicmp(s.op.name.c_str(), L"TaskbarDa") != 0, to_utf8(it.id));
}

TEST_CASE("every catalog item: switched on and off, the restore file brings back the state before")
{
    const Catalog c = real_catalog();
    for (const auto& it : c.items) {
        const std::string item_id = to_utf8(it.id);
        CAPTURE(item_id);
        // On, from a fresh system.
        {
            FakeBackend b = fresh_system();
            check_round_trip(b, it.title, it.steps);
        }
        // On, from Windows' own values; then off ("come Windows") from the applied state.
        {
            FakeBackend b = fresh_system();
            REQUIRE(apply_steps(b, it.id, it.title, it.windows_default).ok);
            check_round_trip(b, it.title, it.steps);
            REQUIRE(apply_steps(b, it.id, it.title, it.steps).ok);
            check_round_trip(b, it.title, it.windows_default);
            CHECK(read_state(b, it.steps).active);
        }
    }
}

TEST_CASE("catalog: Store apps and winget's msstore source")
{
    const Catalog c = real_catalog();
    const Item* weather = c.find(L"app.weather");
    REQUIRE(weather != nullptr);
    REQUIRE(weather->steps.size() == 1);
    CHECK(weather->steps[0].op.type == OpType::Appx);
    CHECK(weather->steps[0].op.key == L"Microsoft.BingWeather_8wekyb3d8bbwe");
    CHECK(weather->steps[0].value.text == L"absent");
    CHECK(weather->windows_default[0].value.text == L"present");
    CHECK_FALSE(weather->advanced);
    // The Game Bar also turns off game recording, or Win+G shows the «ms-gamingoverlay» warning.
    const Item* bar = c.find(L"app.game-bar");
    REQUIRE(bar != nullptr);
    CHECK(std::any_of(bar->steps.begin(), bar->steps.end(), [](const Step& s) { return s.op.name == L"AppCaptureEnabled"; }));
    // The Store: only Advanced, together with its winget source.
    const Item* store = c.find(L"adv.store");
    REQUIRE(store != nullptr);
    CHECK(store->advanced);
    CHECK(std::any_of(store->steps.begin(), store->steps.end(), [](const Step& s) { return s.op.type == OpType::WingetSource; }));
    const Item* msstore = c.find(L"store.winget-msstore");
    REQUIRE(msstore != nullptr);
    CHECK_FALSE(msstore->advanced);
    CHECK(msstore->steps[0].op.key == L"msstore");
    // Never in the catalog: App Installer (winget), Windows Security, codecs (plan, 5.7).
    for (const auto& it : c.items)
        for (const auto& s : it.steps)
            if (s.op.type == OpType::Appx) {
                CHECK_MESSAGE(s.op.key.rfind(L"Microsoft.DesktopAppInstaller_", 0) != 0, to_utf8(it.id));
                CHECK_MESSAGE(s.op.key.rfind(L"Microsoft.SecHealthUI_", 0) != 0, to_utf8(it.id));
                CHECK_MESSAGE(s.op.key.find(L"Extension") == std::wstring::npos, to_utf8(it.id));
            }

    // The restore file says how to put them back by hand.
    std::vector<SavedValue> saved = {
        { L"Niente Meteo", Op{ OpType::Appx, L"", L"Microsoft.BingWeather_8wekyb3d8bbwe", L"" }, Value::of_text(L"present") },
        { L"Togli il Microsoft Store", Op{ OpType::Appx, L"", L"Microsoft.WindowsStore_8wekyb3d8bbwe", L"" }, Value::of_text(L"present") },
        { L"winget senza il Microsoft Store", Op{ OpType::WingetSource, L"", L"msstore", L"" }, Value::of_text(L"present") },
    };
    const std::wstring text = restore_file_text(saved, L"Prova", L"2026-12-06 22:00");
    CHECK(text.find(L"ms-windows-store://pdp/?PFN=Microsoft.BingWeather_8wekyb3d8bbwe") != std::wstring::npos);
    CHECK(text.find(L"wsreset -i") != std::wstring::npos);
    CHECK(text.find(L"winget source add --name msstore") != std::wstring::npos);
}

TEST_CASE("catalog validation")
{
    // Every item gets an impact unless the test is about it.
    auto parse_raw = [](const std::string& items, const std::string& group_tab = "t") {
        return parse_catalog(R"({"tweaks":{"tabs":[{"id":"t","title":"T"}],"groups":[{"id":"g","tab":")" + group_tab +
                             R"(","title":"G"}],"items":[)" + items + "]}}");
    };
    auto parse = [&](std::string items) {
        for (size_t at = 0; (at = items.find(R"({"id":)", at)) != std::string::npos; at += 12)
            items.insert(at + 1, R"("impact":1,)");
        return parse_raw(items);
    };
    const std::string reg = R"({"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","kind":"DWord","value":1})";
    {
        auto item = [](const std::string& op) {
            return R"({"id":"a","title":"A","explanation":"E","group":"g","impact":0,"operations":[)" + op +
                   R"(],"windowsDefault":[{"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","deleteValue":true}]})";
        };
        const auto ok = parse_raw(item(R"({"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","kind":"DWord","value":0,"alsoMatches":[2,"absent"]})"));
        REQUIRE(ok);
        REQUIRE(ok->items[0].steps[0].also_matches.size() == 2);
        CHECK(ok->items[0].steps[0].also_matches[0] == Value::dword(2));
        CHECK(ok->items[0].steps[0].also_matches[1] == Value::absent());
        CHECK_FALSE(parse_raw(item(R"({"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","kind":"String","value":"x","alsoMatches":["absent"]})")));
        CHECK_FALSE(parse_raw(item(R"({"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","kind":"DWord","value":0,"alsoMatches":[]})")));
        CHECK_FALSE(parse_raw(item(R"({"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","kind":"DWord","value":0,"alsoMatches":["off"]})")));
        CHECK_FALSE(parse_raw(item(R"({"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","kind":"DWord","value":0,"alsoMatches":2})")));
    }
    {
        auto one = [&](const std::string& op, bool advanced = false) {
            std::string extra = advanced ? R"(,"advanced":true,"effect":"E","drawback":"D","undo":"U")" : "";
            return parse_raw(R"({"id":"a","title":"A","explanation":"E","group":"g","impact":0)" + extra + R"(,"operations":[)" + op +
                             R"(],"windowsDefault":[)" + op + "]}");
        };
        CHECK(one(R"({"type":"appx","package":"Microsoft.BingWeather_8wekyb3d8bbwe","state":"absent"})"));
        CHECK_FALSE(one(R"({"type":"appx","package":"Microsoft.BingWeather","state":"absent"})"));           // no publisher id
        CHECK_FALSE(one(R"({"type":"appx","package":"Microsoft.Bing Weather_x","state":"absent"})"));        // space
        CHECK_FALSE(one(R"({"type":"appx","package":"Microsoft.BingWeather_8wekyb3d8bbwe","state":"gone"})"));
        // Protected packages: never in a normal item; the Store only in the Advanced level.
        CHECK_FALSE(one(R"({"type":"appx","package":"Microsoft.WindowsStore_8wekyb3d8bbwe","state":"absent"})"));
        CHECK(one(R"({"type":"appx","package":"Microsoft.WindowsStore_8wekyb3d8bbwe","state":"absent"})", true));
        CHECK_FALSE(one(R"({"type":"appx","package":"Microsoft.DesktopAppInstaller_8wekyb3d8bbwe","state":"absent"})"));
        CHECK(one(R"({"type":"winget-source","name":"msstore","state":"absent"})"));
        CHECK_FALSE(one(R"({"type":"winget-source","name":"winget","state":"absent"})"));
    }
    const std::string del = R"({"type":"registry","hive":"HKCU","key":"Software\\A","name":"V","deleteValue":true})";
    const std::string ok_item = R"({"id":"a","title":"A","explanation":"E","group":"g","operations":[)" + reg + R"(],"windowsDefault":[)" + del + "]}";
    CHECK(parse(ok_item));
    // Impact: required, from 0 to 3.
    CHECK_FALSE(parse_raw(ok_item));
    CHECK(parse_raw(R"({"impact":0,"id":"a","title":"A","explanation":"E","group":"g","operations":[)" + reg + R"(],"windowsDefault":[)" + del + "]}"));
    CHECK_FALSE(parse_raw(R"({"impact":4,"id":"a","title":"A","explanation":"E","group":"g","operations":[)" + reg + R"(],"windowsDefault":[)" + del + "]}"));
    // A group in a tab that does not exist.
    CHECK_FALSE(parse_raw(R"({"impact":1,"id":"a","title":"A","explanation":"E","group":"g","operations":[)" + reg + R"(],"windowsDefault":[)" + del + "]}", "x"));
    // No windowsDefault.
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","operations":[)" + reg + "]}"));
    // Unknown group, repeated id, bad hive.
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"x","operations":[)" + reg + R"(],"windowsDefault":[)" + del + "]}"));
    CHECK_FALSE(parse(ok_item + "," + ok_item));
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","operations":[{"type":"registry","hive":"HKU","key":"S","name":"V","kind":"DWord","value":1}],"windowsDefault":[)" + del + "]}"));
    // A service, Windows Update or Defender outside the danger zone.
    const std::string svc = R"({"type":"service","name":"DiagTrack","startType":"disabled"})";
    const std::string svc_back = R"({"type":"service","name":"DiagTrack","startType":"auto"})";
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","operations":[)" + svc + R"(],"windowsDefault":[)" + svc_back + "]}"));
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","operations":[{"type":"registry","hive":"HKLM","key":"SOFTWARE\\Policies\\Microsoft\\Windows Defender","name":"X","kind":"DWord","value":1}],"windowsDefault":[{"type":"registry","hive":"HKLM","key":"SOFTWARE\\Policies\\Microsoft\\Windows Defender","name":"X","deleteValue":true}]})"));
    // Danger zone (advanced): needs the three texts and cannot be suggested.
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","advanced":true,"operations":[)" + svc + R"(],"windowsDefault":[)" + svc_back + "]}"));
    CHECK(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","advanced":true,"effect":"x","drawback":"y","undo":"z","operations":[)" + svc + R"(],"windowsDefault":[)" + svc_back + "]}"));
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","advanced":true,"suggested":true,"effect":"x","drawback":"y","undo":"z","operations":[)" + svc + R"(],"windowsDefault":[)" + svc_back + "]}"));
    // Display or power operations are not catalog operations.
    CHECK_FALSE(parse(R"({"id":"a","title":"A","explanation":"E","group":"g","operations":[{"type":"trim","state":"on"}],"windowsDefault":[)" + del + "]}"));
    // Links to Windows: only Settings, Windows Security or the known dialogs, always with the path.
    auto with_link = [&](const std::string& settings) {
        return parse(R"({"id":"a","title":"A","explanation":"E","group":"g","settings":)" + settings + R"(,"operations":[)" + reg +
                     R"(],"windowsDefault":[)" + del + "]}");
    };
    CHECK(with_link(R"({"link":"ms-settings:taskbar","path":"Impostazioni"})"));
    CHECK(with_link(R"({"link":"folder-options:view","path":"Esplora file"})"));
    CHECK_FALSE(with_link(R"({"link":"ms-settings:taskbar"})"));
    CHECK_FALSE(with_link(R"({"link":"cmd.exe","path":"x"})"));
    CHECK_FALSE(with_link(R"({"link":"https://example.com","path":"x"})"));
    CHECK_FALSE(with_link(R"({"link":"ms-settings:a b&calc","path":"x"})"));
}

TEST_CASE("links to the same switch in Windows")
{
    const Catalog c = real_catalog();
    int linked = 0;
    for (const auto& it : c.items) {
        CAPTURE(to_utf8(it.id));
        if (it.settings_link.empty())
            continue;
        ++linked;
        CHECK(md::valid_settings_link(it.settings_link));
        CHECK_FALSE(it.settings_path.empty());
    }
    CHECK(linked >= 25);
    CHECK(c.find(L"taskbar.end-task")->settings_link == L"ms-settings:developers");
    CHECK(c.find(L"telemetry.minimum")->settings_link == L"ms-settings:privacy-feedback");
    CHECK(c.find(L"explorer.classic-menu")->settings_link.empty());  // no switch in Windows

    // The classic dialogs are a closed list of commands.
    const auto* cmd = md::settings_command(L"folder-options:view");
    REQUIRE(cmd != nullptr);
    CHECK(std::wstring(cmd->exe) == L"rundll32.exe");
    CHECK(md::settings_command(L"ms-settings:taskbar") == nullptr);
    CHECK_FALSE(md::valid_settings_link(L"folder-options:other"));
    CHECK_FALSE(md::valid_settings_link(L"ms-settings:"));
    CHECK(md::valid_settings_link(L"windowsdefender://coreisolation"));

    // Checks of Sistema and Salute.
    CHECK(md::check_settings_link(L"game.mode") == L"ms-settings:gaming-gamemode");
    CHECK(md::check_settings_link(L"display:\\\\?\\DISPLAY#1.refresh") == L"ms-settings:advanceddisplay");
    CHECK(md::check_settings_link(L"display:\\\\?\\DISPLAY#1.mode") == L"ms-settings:display");
    CHECK(md::check_settings_link(L"win.restore") == L"system-protection");
    CHECK(md::check_settings_link(L"ram.speed").empty());  // in the BIOS
    CHECK(md::check_settings_link(L"disk.trim").empty());
}

TEST_CASE("programs at startup: the switch of Task Manager, and the restore file puts it back")
{
    using tweaks::StartupSource;
    CHECK(program_of_command(L"\"C:\\Program Files\\App\\app.exe\" --tray") == L"C:\\Program Files\\App\\app.exe");
    CHECK(program_of_command(L"C:\\Tools\\My App.exe -silent") == L"C:\\Tools\\My App.exe");
    CHECK(program_of_command(L"%windir%\\system32\\SecurityHealthSystray.exe") == L"%windir%\\system32\\SecurityHealthSystray.exe");
    CHECK(program_of_command(L"rundll32 x.dll,Start") == L"rundll32");

    // StartupApproved: absent or even first byte = on.
    CHECK(startup_enabled(StartupSource::RunUser, Value::absent()));
    CHECK(startup_enabled(StartupSource::RunUser, startup_value(StartupSource::RunUser, true)));
    CHECK_FALSE(startup_enabled(StartupSource::RunUser, startup_value(StartupSource::RunUser, false)));
    Value six = startup_value(StartupSource::RunUser, true);
    six.data[0] = 6;
    CHECK(startup_enabled(StartupSource::RunUser, six));
    six.data[0] = 7;
    CHECK_FALSE(startup_enabled(StartupSource::RunUser, six));
    CHECK(startup_value(StartupSource::RunUser, false).data.size() == 12);
    // Store app task: 2 and 4 on, 3 and 4 from a policy.
    bool policy = false;
    CHECK(startup_enabled(StartupSource::StoreApp, Value::dword(2), &policy));
    CHECK_FALSE(policy);
    CHECK_FALSE(startup_enabled(StartupSource::StoreApp, Value::dword(1), &policy));
    CHECK_FALSE(startup_enabled(StartupSource::StoreApp, Value::dword(3), &policy));
    CHECK(policy);

    StartupEntry e;
    e.id = L"run-user|Discord";
    e.source = StartupSource::RunUser;
    e.name = L"Discord";
    e.description = L"Discord";
    e.approval = startup_approval_op(StartupSource::RunUser, L"Discord");
    CHECK(e.approval.key == L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run");
    CHECK(startup_approval_op(StartupSource::RunMachine32, L"X").key.ends_with(L"\\Run32"));
    CHECK(startup_approval_op(StartupSource::FolderCommon, L"X.lnk").hive == L"HKLM");
    const Item off = startup_item(e, false);
    CHECK(off.id == L"startup:run-user|Discord");
    CHECK_FALSE(off.advanced);
    CHECK(describe_value(e.approval, off.steps[0].value) == L"non parte all'avvio");
    CHECK(describe_value(e.approval, Value::absent()) == L"(assente: parte all'avvio)");
    e.windows_component = true;
    CHECK(startup_item(e, false).advanced);  // a component of Windows: danger zone
    CHECK_FALSE(startup_item(e, true).advanced);

    // Off and back with the restore file: the approval key existed with another entry.
    FakeBackend b = fresh_system();
    b.set(L"HKCU", e.approval.key, L"Other", startup_value(StartupSource::RunUser, false));
    const std::wstring text = check_round_trip(b, off.title, off.steps);
    CHECK(text.find(L"\"Discord\"=-") != std::wstring::npos);
    CHECK(b.values.count(FakeBackend::id(Op{ OpType::RegistryValue, L"HKCU", e.approval.key, L"Other" })));
    // A Store app task.
    const Op store = startup_approval_op(StartupSource::StoreApp, L"Spotify", L"SpotifyAB.SpotifyMusic_zpdnekdrzrea0\\Spotify");
    b.set(L"HKCU", store.key, L"State", Value::dword(2));
    check_round_trip(b, L"Spotify", { { store, startup_value(StartupSource::StoreApp, false) } });
}

TEST_CASE("Sistema fixes come from the snapshot")
{
    SystemSnapshot s;
    s.power.scheme_guid = L"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c";
    s.power.scheme_kind = L"high";
    s.power.boost_ac = 0;
    s.power.boost_default_ac = 2;
    s.trim_enabled = false;
    s.game_mode = false;
    s.windows.system_protection = false;
    VolumeInfo c;
    c.letter = L"C:";
    c.system = true;
    s.volumes.push_back(c);
    DisplayInfo d;
    d.gdi_name = L"\\\\.\\DISPLAY1";
    d.device_path = L"\\\\?\\DISPLAY#X";
    d.refresh_hz = 59.94;
    d.max_refresh_hz = 165;
    s.displays.push_back(d);

    const auto actions = setup_actions(s);
    std::set<std::wstring> checks;
    for (const auto& a : actions)
        checks.insert(a.check_id);
    CHECK(checks == std::set<std::wstring>{ L"power.scheme", L"cpu.boost", L"display:\\\\?\\DISPLAY#X.refresh", L"disk.trim", L"game.mode",
                                            L"win.restore" });

    // Applied on the fake system and put back with the restore file, like the catalog.
    for (const auto& a : actions) {
        FakeBackend b = fresh_system();
        b.others[L"power-setting|8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c/54533251-82be-4824-96c1-47b60b740d00/be337238-0d82-4146-a960-4f3749d470c7|ac"] =
            Value::of_text(L"0");
        b.others[L"display-refresh|\\\\.\\DISPLAY1|"] = Value::of_text(L"59");
        check_round_trip(b, a.item.title, a.item.steps);
    }

    // Everything fine: nothing to fix.
    s.power.scheme_kind = L"balanced";
    s.power.boost_ac = 2;
    s.trim_enabled = true;
    s.game_mode = true;
    s.windows.system_protection = true;
    s.displays[0].refresh_hz = 164.9;
    CHECK(setup_actions(s).empty());

    const Item t = power_timeout_item(s, true, 600);
    REQUIRE(t.steps.size() == 1);
    CHECK(t.steps[0].op.name == L"ac");
    CHECK(t.steps[0].value.text == L"600");
    s.laptop = true;
    CHECK(power_timeout_item(s, false, 0).steps.size() == 2);
}

// Real registry, on a scratch key of the current user that the test creates and removes: checks the
// system backend (types, default value, created keys) and that reg.exe imports the restore file.
// Run by hand:
//   MegaDebloater_tests.exe -tc="system backend*" --no-skip
TEST_CASE("system backend and restore file on a scratch registry key" * doctest::skip())
{
    md::SystemBackend b;
    const std::wstring root = L"Software\\MegaDebloater_test_" + std::to_wstring(GetCurrentProcessId());
    REQUIRE_FALSE(b.key_exists(L"HKCU", root));
    b.write(Op{ OpType::RegistryKey, L"HKCU", root, L"" }, Value::key_present(), nullptr);
    const Op dword{ OpType::RegistryValue, L"HKCU", root + L"\\A\\B", L"V" };
    const Op def{ OpType::RegistryValue, L"HKCU", root + L"\\A\\InprocServer32", L"" };
    const Op text{ OpType::RegistryValue, L"HKCU", root + L"\\C", L"T" };
    b.write(text, Value::string(L"prima \"di\" C:\\x"), nullptr);
    const std::vector<Step> steps = { { dword, Value::dword(1) }, { def, Value::string(L"") }, { text, Value::string(L"506") } };
    std::vector<SavedValue> saved;
    add_current_values(b, L"Test", steps, saved);
    const auto r = apply_steps(b, L"test", L"Test", steps);
    REQUIRE(r.ok);
    CHECK(r.changes.size() == 3);
    CHECK(read_state(b, steps).active);
    std::wstring error;
    CHECK(b.read(def, &error)->reg_type == kRegSz);
    CHECK(b.read(text, &error)->data == Value::string(L"506").data);
    // Not empty: refused.
    CHECK_FALSE(b.write(Op{ OpType::RegistryKey, L"HKCU", root + L"\\A", L"" }, Value::absent(), &error));

    const auto file = std::filesystem::temp_directory_path() / L"md_test_restore.reg";
    REQUIRE(write_restore_file(file, restore_file_text(saved, L"Test", L"adesso"), &error));
    std::wstring cmd = L"reg.exe import \"" + file.wstring() + L"\"";
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    REQUIRE(CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::filesystem::remove(file);
    CHECK(code == 0);
    CHECK(b.read(dword, &error)->present == false);
    CHECK_FALSE(b.key_exists(L"HKCU", root + L"\\A\\InprocServer32"));
    CHECK_FALSE(b.key_exists(L"HKCU", root + L"\\A\\B"));
    CHECK(*b.read(text, &error) == Value::string(L"prima \"di\" C:\\x"));

    RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
    CHECK_FALSE(b.key_exists(L"HKCU", root));
}

TEST_CASE("system backend: changes outside the app wake the watcher (scratch key)" * doctest::skip())
{
    const std::wstring root = L"Software\\MegaDebloater_watch_test_" + std::to_wstring(GetCurrentProcessId());
    RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
    HKEY h = nullptr;
    REQUIRE(RegCreateKeyExW(HKEY_CURRENT_USER, root.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &h, nullptr) == ERROR_SUCCESS);
    RegCloseKey(h);
    auto set_value = [&](const std::wstring& key, DWORD v) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), L"V", REG_DWORD, &v, sizeof(v));
    };
    const Op existing{ OpType::RegistryValue, L"HKCU", root, L"V" };
    const Op missing{ OpType::RegistryValue, L"HKCU", root + L"\\Policies\\Deep", L"V" };
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    md::ChangeWatch w;
    CHECK(w.arm({ existing, missing }, false) == 2);
    // Nothing happens: timeout.
    CHECK(w.wait({ stop }, 200) == md::ChangeWatch::Wake::Timeout);

    // A value written by "someone else" (another thread).
    std::thread([&] { set_value(root, 1); }).join();
    CHECK(w.wait({ stop }, 2000) == md::ChangeWatch::Wake::Changed);

    // A missing key is watched through its nearest parent: its creation wakes the watcher.
    w.arm({ existing, missing }, false);
    std::thread([&] { set_value(root + L"\\Policies\\Deep", 1); }).join();
    CHECK(w.wait({ stop }, 2000) == md::ChangeWatch::Wake::Changed);

    // The caller's events come first.
    w.arm({ existing, missing }, false);
    SetEvent(stop);
    size_t which = 99;
    CHECK(w.wait({ stop }, 2000, &which) == md::ChangeWatch::Wake::Extra);
    CHECK(which == 0);

    CloseHandle(stop);
    RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
}
