#pragma once

// «Cosa mi sta bloatando» (plan, 5.11): what weighed most on the PC. Two sources:
//  - since each process started (the counters Windows keeps): available at once;
//  - the app's own history, by hour, kept while the app is open (MegaDebloater_data\monitor\
//    storico.json, 14 days). Nothing leaves the PC.

#include "core/monitor.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace md::monitor {

struct HourStats {
    double cpu_seconds = 0;   // core-seconds
    double mem_mb_sum = 0;    // sum over the samples
    double mem_mb_peak = 0;
    double io_mb = 0;
    int samples = 0;
    int window_samples = 0;   // samples with a visible window
};

struct Hour {
    int64_t start = 0;        // Unix seconds, multiple of 3600
    int samples = 0;
    double seconds = 0;       // time observed in this hour
    std::map<std::wstring, HourStats> groups;
};

class History {
public:
    // One observation of `seconds` seconds ending at `now_unix`: the groups with their CPU % of the
    // interval. Essential groups are not kept (they are not «bloat»).
    void add(const std::vector<Group>& groups, double seconds, unsigned cpus, int64_t now_unix);
    void prune(int64_t now_unix, int days = 14);

    const std::vector<Hour>& hours() const { return hours_; }
    unsigned cpus() const { return cpus_; }
    // Last title and kind seen for a key (the program may not be running now).
    std::map<std::wstring, std::wstring> titles;
    std::map<std::wstring, Kind> kinds;
    std::map<std::wstring, std::wstring> known_ids;

    // Time observed in the last `hours_back` hours.
    double observed_seconds(int64_t now_unix, int hours_back) const;

    std::string to_json() const;
    static std::optional<History> from_json(const std::string& text, std::wstring* error);

private:
    std::vector<Hour> hours_;  // oldest first
    unsigned cpus_ = 1;
};

struct Contributor {
    std::wstring key, title, known_id;
    Kind kind = Kind::Unknown;
    double cpu_avg = 0;       // % of the whole PC, on average over the time observed
    double mem_avg_mb = 0, mem_peak_mb = 0;
    double io_mb = 0;         // read + written
    double presence = 0;      // share of the time observed it was running (0..1)
    double background = 1;    // share of that time without a visible window (0..1)
    double score = 0;
    bool running_now = false;
};

// Weight of a contributor: CPU, memory and disk, counted fully when in the background and half
// when it has a window (something you are using).
double contributor_score(double cpu_avg, double mem_avg_mb, double io_mb_per_hour, double background);

// From the counters of the processes now: CPU on average since each group's oldest process
// started, memory now, disk since start. `now` in FILETIME ticks.
std::vector<Contributor> rank_since_start(const std::vector<Group>& groups, int64_t now, unsigned cpus);

// From the history of the last `hours_back` hours. `current`: the groups now (for title, kind and
// «running now»). Essential groups never appear.
std::vector<Contributor> rank_history(const History& h, int64_t now_unix, int hours_back, const std::vector<Group>& current);

// storico.md for Claude: the top of each period.
std::string history_markdown(const std::vector<Contributor>& since_start, const std::vector<Contributor>& day,
                             const std::vector<Contributor>& week, double day_hours, double week_hours);

} // namespace md::monitor
