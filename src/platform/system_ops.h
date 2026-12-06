#pragma once

// The real backend of the tweak engine: registry (64-bit view), services, powercfg, DISM, fsutil,
// power settings, display modes and System Restore. Reading never changes anything, so the
// --report mode can use it too.

#include "core/tweaks/engine.h"

namespace md {

class SystemBackend : public tweaks::Backend {
public:
    std::optional<tweaks::Value> read(const tweaks::Op& op, std::wstring* error) override;
    bool write(const tweaks::Op& op, const tweaks::Value& value, std::wstring* error) override;
    bool key_exists(const std::wstring& hive, const std::wstring& key) override;
};

// Restarts File Explorer in this session with the user's normal rights. From an elevated process it
// first finds a non-elevated token of the same user and does not close anything without one; then
// closes explorer.exe, waits for Windows to start it again and otherwise starts it itself.
// True when explorer.exe is running again. `details` says what happened, for the log.
bool restart_explorer(std::wstring* details = nullptr);

} // namespace md
