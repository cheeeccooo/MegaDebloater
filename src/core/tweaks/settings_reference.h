#pragma once

// Riferimento delle impostazioni (plan, 5.7): the state of everything MegaDebloater manages
// (every Debloat item with the values of its steps, the programs at startup), saved in
// MegaDebloater_data\riferimento-impostazioni.json and compared with the state now, so after an
// update of Windows the user sees what Windows put back. Read-only: putting things back goes
// through the normal switches, preview and confirmation.

#include "core/tweaks/catalog.h"
#include "core/tweaks/engine.h"
#include "core/tweaks/startup.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace md::tweaks {

inline constexpr const wchar_t* kSettingsReferenceFileName = L"riferimento-impostazioni.json";

struct RefValue {
    std::wstring target;  // describe_target: "HKCU\...\Advanced → TaskbarDa"
    std::wstring value;   // describe_value: "0", "(assente)", "disattivato"
    bool operator==(const RefValue&) const = default;
};

struct RefItem {
    std::wstring id, title, group;
    bool readable = false, active = false, partial = false;
    std::vector<RefValue> values;  // one per step, in order
};

struct RefStartup {
    std::wstring id, name;
    bool enabled = false;
};

struct SettingsReference {
    int64_t saved_at = 0;  // UTC ticks
    std::wstring app_version;
    std::wstring windows;  // "Windows 11 Pro 25H2 (build 26200.1234)"
    unsigned long build = 0, revision = 0;
    std::vector<RefItem> items;
    std::vector<RefStartup> startup;
};

// What the state of the Debloat items is now: every catalog item valid for `build` that has a state.
SettingsReference make_settings_reference(const Catalog& catalog, const std::map<std::wstring, ItemState>& states,
                                          const std::vector<StartupEntry>& startup, unsigned long build, unsigned long revision,
                                          const std::wstring& windows, const std::wstring& app_version, int64_t now);

enum class DiffKind {
    ItemLost,     // active in the reference, not now (often: an update put Windows' value back)
    ItemGained,   // not active in the reference, active now
    ItemValues,   // same on/off, but some values changed
    StartupOn,    // was off, starts now
    StartupOff,   // started, is off now
    StartupNew,   // a program that was not in the list
    StartupGone,  // no longer in the list (uninstalled)
};

struct ValueChange {
    std::wstring target, before, after;
};

struct SettingsDifference {
    DiffKind kind = DiffKind::ItemLost;
    std::wstring id, title, group;
    bool enabled_now = false;           // startup entries
    std::vector<ValueChange> values;    // items: the steps whose value changed
};

struct SettingsComparison {
    std::vector<SettingsDifference> differences;  // lost first, then the rest
    int compared = 0;                             // items and startup entries compared
    bool windows_changed = false;                 // another build or revision since the reference
    std::wstring windows_before;
};

// Items that cannot be read now or could not be read then are not compared; items new in the
// catalog since the reference are not differences.
SettingsComparison compare_settings(const SettingsReference& ref, const SettingsReference& now);

// "Rimettere come nel riferimento": the switch each difference asks for (item id or startup id ->
// wanted on), only for the kinds that can be put back with a switch.
std::map<std::wstring, bool> items_to_restore(const SettingsComparison& c);
std::map<std::wstring, bool> startup_to_restore(const SettingsComparison& c);

std::string settings_reference_to_json(const SettingsReference& r);
std::optional<SettingsReference> settings_reference_from_json(const std::string& text, std::wstring* error);
std::optional<SettingsReference> load_settings_reference(const std::filesystem::path& file, std::wstring* error);
bool save_settings_reference(const std::filesystem::path& file, const SettingsReference& r, std::wstring* error);

} // namespace md::tweaks
