#pragma once

// Scheduled tasks of Windows (Task Scheduler, COM): read and switch on or off. The calling thread
// must have initialised COM.

#include <optional>
#include <string>

namespace md {

// "enabled", "disabled", or "missing" when the task does not exist on this Windows (names change
// between versions). nullopt when the Task Scheduler cannot be asked.
std::optional<std::wstring> scheduled_task_state(const std::wstring& path, std::wstring* error);

// A missing task needs nothing: true.
bool set_scheduled_task_enabled(const std::wstring& path, bool enabled, std::wstring* error);

} // namespace md
