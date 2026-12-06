#pragma once

// Reads and applies changes through a Backend (plan, 7.3; the snapshot is the restore file,
// core/tweaks/restore_file.h). The real backend touches the system (platform/system_ops); the tests use a fake registry.

#include "core/tweaks/model.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace md::tweaks {

class Backend {
public:
    virtual ~Backend() = default;
    // Current state. nullopt when it cannot be read (`error` says why, in Italian).
    virtual std::optional<Value> read(const Op& op, std::wstring* error) = 0;
    // Sets the state. Registry values: present = false deletes the value; the key path is created
    // as needed. Registry keys: present = false deletes the key only if it is empty.
    virtual bool write(const Op& op, const Value& value, std::wstring* error) = 0;
    virtual bool key_exists(const std::wstring& hive, const std::wstring& key) = 0;
};

// Placeholders in string values, resolved when applying and checking:
//   %DisplayVersion%  → HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\DisplayVersion ("25H2")
// Returns nullopt when a placeholder cannot be resolved.
std::optional<Value> resolve_value(Backend& b, const Value& v, std::wstring* error);

enum class StepState { Matches, Differs, Unreadable };

struct ItemState {
    bool readable = true;   // every step could be read
    bool active = false;    // every step is already in the desired state
    // Some steps are in the desired state and others are not (e.g. the Settings switch is off but the
    // policy is missing): applying completes it.
    bool partial = false;
    std::vector<StepState> steps;
    std::vector<std::optional<Value>> current;  // per step
    std::wstring error;     // first read error
};

// Read-only.
ItemState read_state(Backend& b, const std::vector<Step>& steps);

struct ApplyResult {
    bool ok = true;
    std::vector<Change> changes;  // what was changed (empty if everything was already in place)
    int already = 0;              // steps already in the desired state
    std::wstring error;           // when !ok: what failed; the changes made so far were undone
    bool rollback_ok = true;      // false if the automatic undo after a failure also failed
};

// Applies the steps in order. Each step is read first (snapshot), skipped if already in place,
// written and read again to verify. On failure, the steps done so far are put back in reverse order.
ApplyResult apply_steps(Backend& b, const std::wstring& item_id, const std::wstring& item_title, const std::vector<Step>& steps);

} // namespace md::tweaks
