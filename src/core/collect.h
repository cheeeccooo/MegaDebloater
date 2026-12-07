#pragma once

#include "core/snapshot.h"

#include <atomic>
#include <functional>
#include <string>

namespace md {

struct CollectOptions {
    bool measure_space = true;                          // scan folders for the disk bars (slowest step)
    std::function<void(const std::wstring&)> on_step;   // progress text, Italian ("Lettura della memoria…")
    const std::atomic<bool>* cancel = nullptr;
};

// Reads the whole system. Read-only: changes nothing (plan, 7.8).
// The calling thread must have initialized COM (MTA recommended); data that needs
// administrator rights is marked ReadState::NeedsAdmin when the process is not elevated.
SystemSnapshot collect_snapshot(const CollectOptions& options);

// Fills VolumeInfo::space of every volume (the slow folder scan). collect_snapshot calls it when
// options.measure_space is true; the GUI calls it separately to show the rest of the data sooner.
void measure_space(SystemSnapshot& snapshot, const CollectOptions& options);

} // namespace md
