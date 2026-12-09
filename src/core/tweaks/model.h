#pragma once

// The pieces of a reversible change (plan, 4 "Debloat: catalogo interno reversibile", 5.7, 5.9).
// Every change is a list of operations; each operation targets one value of the system that the
// engine can read, set and put back exactly as it was. Plain data: no Windows types.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace md::tweaks {

enum class OpType {
    RegistryValue,     // hive + key + name; value = present/type/bytes
    RegistryKey,       // hive + key; value = present (a key is removed only when empty)
    Service,           // key = service name; text = "auto", "delayed-auto", "manual", "disabled"
    Hibernation,       // text = "on", "off" (powercfg /h)
    ReservedStorage,   // text = "on", "off" (DISM /Set-ReservedStorageState)
    Trim,              // text = "on", "off" (fsutil behavior DisableDeleteNotify, NTFS)
    PowerScheme,       // text = active scheme GUID
    PowerSetting,      // key = "<scheme>/<subgroup>/<setting>" GUIDs, name = "ac" or "dc"; text = index
    DisplayRefresh,    // key = "\\.\DISPLAY1"; text = refresh rate in Hz at the current resolution
    SystemProtection,  // key = "C:"; text = "on", "off" (System Restore on that drive)
    Appx,              // key = package family name; text = "present", "absent" (absent: removed for every
                       // user and deprovisioned; present again: from the Microsoft Store page)
    WingetSource,      // key = source name ("msstore"); text = "present", "absent"
    AppSetting,        // key = package family, name = "LocalState\Value" in the app's settings.dat; text =
                       // "true", "false"; absent = the app's own default
    ScheduledTask,     // key = task path ("\Microsoft\Windows\..."); text = "enabled", "disabled", "missing"
    DesktopApp,        // key = "edge" or "onedrive"; text = "present", "absent" (complete removal; back from
                       // the official download page)
};

const wchar_t* op_type_name(OpType t);  // "registry", "registry-key", "service", ...
std::optional<OpType> op_type_from_name(const std::wstring& name);

// What an operation targets.
struct Op {
    OpType type = OpType::RegistryValue;
    std::wstring hive;  // "HKCU" or "HKLM"
    std::wstring key;
    std::wstring name;
    bool operator==(const Op&) const = default;
};

// State of an operation's target.
struct Value {
    bool present = false;       // registry: the value or key exists; other kinds: always true when read
    uint32_t reg_type = 0;      // REG_SZ = 1, REG_EXPAND_SZ = 2, REG_BINARY = 3, REG_DWORD = 4, REG_MULTI_SZ = 7, REG_QWORD = 11
    std::vector<uint8_t> data;  // registry bytes (strings without the final NUL)
    std::wstring text;          // other kinds
    bool operator==(const Value&) const = default;

    static Value absent() { return {}; }
    static Value dword(uint32_t v);
    static Value qword(uint64_t v);
    static Value string(const std::wstring& s, bool expand = false);
    static Value of_text(const std::wstring& t);
    static Value key_present();
};

inline constexpr uint32_t kRegSz = 1, kRegExpandSz = 2, kRegBinary = 3, kRegDword = 4, kRegMultiSz = 7, kRegQword = 11;

// Desired state of one operation.
struct Step {
    Op op;
    Value value;
    // Other states Windows shows the same way (catalog "alsoMatches"): e.g. a privacy switch that is
    // off when the value is 0, 2 (chosen at setup) or missing. They count as applied when reading the
    // state; applying always writes `value`.
    std::vector<Value> also_matches;
};

// Readable target and value: "HKCU\Software\...\Advanced → Start_IrisRecommendations", "0", "(assente)".
std::wstring describe_target(const Op& op);
std::wstring describe_value(const Op& op, const Value& v);

// One operation as it was applied: logged, and put back if a later step of the same item fails.
struct Change {
    std::wstring item_id, item_title;
    Op op;
    Value before, after;
    // Registry keys created to write the value, outermost first: removed on rollback when empty.
    std::vector<std::wstring> created_keys;
};

} // namespace md::tweaks
