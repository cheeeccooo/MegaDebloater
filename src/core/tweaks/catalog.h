#pragma once

// The catalog of Windows settings (plan, 5.7): "tweaks" in data/catalog.json, embedded in the exe.
// Unlike the mail guide there is no override file: what the app may change is fixed at build time.
// Tabs of the Debloat section hold groups (cards); the Advanced items of a tab go in its danger zone.

#include "core/tweaks/model.h"

#include <optional>
#include <string>
#include <vector>

namespace md::tweaks {

enum class Risk { Low, Medium, High };

struct Tab {
    std::wstring id, title;
};

struct Group {
    std::wstring id, tab, title, note;
};

inline constexpr int kMaxImpact = 3;

struct Item {
    std::wstring id, title, explanation, group;
    Risk risk = Risk::Low;
    int impact = 0;      // how much the effect is noticed: 0 superfluous ... 3 a lot
    bool suggested = false;
    bool advanced = false;  // danger zone of its tab: second confirmation and verified restore point
    bool requires_admin = false;
    unsigned long min_build = 0, max_build = 0;  // 0 = no limit
    std::wstring restart;                        // "", "explorer", "logoff", "reboot"
    std::wstring warning;                        // shown in the confirmation
    // Advanced level: the second confirmation shows effect, drawback and how to go back.
    std::wstring effect, drawback, undo_text;
    // Where Windows shows the same switch, for doing it by hand: link (core/settings_link.h) and
    // path in words ("Impostazioni › Personalizzazione › Start › …"). Empty when there is none.
    std::wstring settings_link, settings_path;
    std::vector<Step> steps;            // to apply
    std::vector<Step> windows_default;  // Windows' own values, for items the app did not apply

    bool valid_for(unsigned long build) const
    {
        return (min_build == 0 || build >= min_build) && (max_build == 0 || build <= max_build);
    }
};

struct Catalog {
    std::vector<Tab> tabs;
    std::vector<Group> groups;
    std::vector<Item> items;
    const Item* find(const std::wstring& id) const;
    const Group* group(const std::wstring& id) const;
    // Tab of an item ("" if unknown).
    std::wstring tab_of(const Item& item) const;
};

// Accepts the whole catalog file ({"tweaks": {...}}).
std::optional<Catalog> parse_catalog(const std::string& json_text, std::wstring* error = nullptr);

// The embedded catalog; nullopt (with the reason) if it is missing or invalid.
std::optional<Catalog> load_catalog(std::wstring* error = nullptr);

// "Riavvia Esplora file", "Esci e rientra in Windows", "Riavvia il PC"; empty for "".
std::wstring restart_text(const std::wstring& restart);

} // namespace md::tweaks
