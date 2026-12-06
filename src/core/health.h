#pragma once

// Salute → Errori: events of the last 30 days grouped by cause (plan, 5.5 and 6.1).
// Events are recognized by provider and ID, never by their text (Windows may be in any language).

#include "core/status.h"
#include "platform/eventlog.h"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace md {

struct SystemSnapshot;

inline constexpr int kTimelineDays = 30;

struct HealthGroup {
    std::wstring id;        // stable: "bugcheck", "power-loss", "whea", "gpu-driver", "disk", "usb-removed", ...
    std::wstring title;     // "Schermate blu"
    Status status = Status::Info;
    std::wstring verdict;   // "Da guardare", "Innocuo", "Informativo"
    std::wstring meaning;   // "Cosa significa"
    std::wstring action;    // "Cosa fare"
    int count = 0;
    int64_t last = 0;       // UTC ticks of the newest event
    std::array<int, kTimelineDays> per_day{};  // [29] = today, [0] = 29 days ago (local days)
    std::vector<std::wstring> details;         // e.g. "0x9F DRIVER_POWER_STATE_FAILURE · 2 volte"
    std::vector<RawEvent> samples;             // newest raw events, at most kMaxSamples
    // Fixed: no new event since Windows started (warnings only), or marked by the user (until a
    // newer event). Then the status is Ok and the verdict «Risolto»; `original` keeps the color it had.
    enum class Resolved { No, SinceBoot, ByUser };
    Resolved resolved = Resolved::No;
    Status original = Status::Info;
};

inline constexpr size_t kMaxSamples = 10;

struct HealthContext {
    std::set<int> internal_disks;              // \Device\HarddiskN numbers of non-USB disks present now
    std::set<std::wstring> disabled_services;  // lower case service and display names
    int64_t now_utc = 0;                       // FILETIME ticks
    int64_t local_offset = 0;                  // ticks to add to UTC for local time (day buckets)
    int64_t boot_utc = 0;                      // when Windows started; 0 unknown
    std::map<std::wstring, int64_t> resolved_until;  // group id -> last event the user marked as fixed
};

// Groups events; groups are sorted "Da guardare" first, then by count. Pure, for tests.
std::vector<HealthGroup> classify_events(const std::vector<RawEvent>& events, const HealthContext& context);

// Context from a snapshot and the current clock.
HealthContext health_context(const SystemSnapshot& snapshot, const std::map<std::wstring, int64_t>& resolved_until = {});

// Name of a stop code: 0x9F -> "DRIVER_POWER_STATE_FAILURE"; empty if not in the table.
std::wstring bugcheck_name(uint32_t code);

// "0x0000009f (0x...)" or "159" -> 0x9F; 0 if not a number.
uint32_t parse_bugcheck_code(const std::wstring& text);

// "\Device\Harddisk1\DR1" -> 1; -1 if absent.
int harddisk_number(const std::wstring& text);

} // namespace md
