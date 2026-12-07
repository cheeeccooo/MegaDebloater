#pragma once

// Stopping and starting a Windows service, only for the time of an operation (plan, 5.2: the
// Windows Update cache). Services are never disabled nor reconfigured here (plan, 7.2).

#include <string>

namespace md {

enum class ServiceState { Unknown, Stopped, Running, Pending };

ServiceState query_service(const wchar_t* name, unsigned long* error = nullptr);

// Ask the service to stop and wait until it has (or the timeout passes). True when stopped.
bool stop_service(const wchar_t* name, unsigned long timeout_ms, unsigned long* error = nullptr);

// Ask the service to start and wait until it runs (or the timeout passes). True when running.
bool start_service(const wchar_t* name, unsigned long timeout_ms, unsigned long* error = nullptr);

} // namespace md
