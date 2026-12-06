#pragma once

// Notices changes made outside the app (Windows Settings, Task Manager, regedit, another tool) to the
// values behind the Debloat and Sistema switches. Event based (registry and folder notifications):
// waiting costs no CPU. It only says "something may have changed": the caller reads the values again
// and compares, because Windows also rewrites keys without changing what the app shows.

#include "core/tweaks/model.h"

#include <windows.h>

#include <memory>
#include <vector>

namespace md {

class ChangeWatch {
public:
    ChangeWatch();
    ~ChangeWatch();
    ChangeWatch(const ChangeWatch&) = delete;
    ChangeWatch& operator=(const ChangeWatch&) = delete;

    // Starts watching the keys behind `ops` and, with `startup`, the places of the programs at
    // startup (Run keys, StartupApproved, Store tasks, Startup folders). A missing key is watched
    // through its nearest existing parent, so its creation is noticed too.
    // Returns how many places are watched.
    size_t arm(const std::vector<tweaks::Op>& ops, bool startup);

    enum class Wake { Changed, Extra, Timeout, Failed };
    // Waits for a change, for one of the `extra` events (stop, check request...) or for the timeout.
    // `extra_index` receives the index of the extra event that fired.
    Wake wait(const std::vector<HANDLE>& extra, DWORD timeout_ms, size_t* extra_index = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace md
