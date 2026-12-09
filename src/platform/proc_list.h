#pragma once

// Reads what the Monitor shows (read-only): every process with its times, memory and disk counters,
// the running services with their PID, the Exec actions of the scheduled tasks, the Store apps
// kept out of the background, and the description and signature of program files.

#include "core/monitor.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace md {

// Keeps the path and package of each process between readings (they never change while the
// process lives), and the start type of the services.
class ProcessReader {
public:
    monitor::Sample read();

private:
    struct Known {
        int64_t created = 0;
        std::wstring path, family;
    };
    std::map<uint32_t, Known> processes_;
    struct ServiceConfig {
        std::wstring start, binary;
    };
    std::map<std::wstring, ServiceConfig> service_config_;  // by name
    unsigned long long service_start_read_at_ = 0;
};

// Description and company (version resource) and, when `check_signature`, the signer of a valid
// embedded Authenticode signature (no network: revocation is not checked).
monitor::FileFacts read_file_facts(const std::wstring& path, bool check_signature);

// Every Exec action of every scheduled task, hidden ones too. Needs COM on the calling thread.
std::vector<monitor::TaskAction> read_task_actions();

// Package families (lowercase) whose «Autorizzazioni app in background» is «Mai».
std::set<std::wstring> background_off_families();

// One reading for --report (read-only): two samples one second apart, grouped and classified.
struct MonitorReport {
    std::string markdown, json;
    std::wstring error;
};
MonitorReport read_monitor_report();

// Windows folder and profile folder, lowercase, for monitor::Context.
std::wstring windows_dir_lower();
std::wstring profile_dir_lower();

} // namespace md
