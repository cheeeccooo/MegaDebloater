#pragma once

// Report for Claude Code (plan, 6.2): MegaDebloater.exe --report [--section <name>] [--format md|json].
// Read-only: built from a snapshot already collected.

#include "core/checks.h"
#include "core/cleanup.h"
#include "core/health.h"
#include "core/history.h"
#include "core/reference.h"

#include <optional>
#include <string>
#include <vector>

namespace md {

struct Analysis {
    SystemSnapshot snapshot;
    std::vector<HealthGroup> health;
    std::vector<CheckGroup> setup;
    std::vector<CheckGroup> disk_health;
    std::vector<CheckGroup> security;
};

// Builds the derived parts (health groups, checks) from a snapshot.
Analysis analyze(SystemSnapshot snapshot);

struct ReportInput {
    const Analysis& analysis;
    std::optional<Reference> reference;  // reference.json, if present
    std::wstring reference_error;        // why it could not be read
    std::optional<CleanupScan> cleanup;  // sections "pulizia" and whole report
    std::vector<std::filesystem::path> excluded_paths;  // from settings.json
    std::wstring settings_error;         // settings.json present but unreadable
    std::optional<std::vector<HistoryEntry>> history;  // section "cronologia" and whole report
    std::wstring history_error;
};

// Section names accepted by --section; empty = whole report.
inline constexpr const wchar_t* kReportSections[] = { L"hardware", L"salute",      L"primo-avvio", L"spazio",
                                                      L"pulizia",  L"cronologia", L"riferimento" };
bool is_report_section(const std::wstring& name);
std::wstring report_sections_list();  // "hardware, salute, primo-avvio, spazio, pulizia, cronologia, riferimento"

// UTF-8 text.
std::string report_markdown(const ReportInput& in, const std::wstring& section);
std::string report_json(const ReportInput& in, const std::wstring& section);

} // namespace md
