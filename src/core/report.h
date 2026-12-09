#pragma once

// Report for Claude Code (plan, 6.2): MegaDebloater.exe --report [--section <name>] [--format md|json].
// Read-only: built from a snapshot already collected.

#include "core/checks.h"
#include "core/cleanup.h"
#include "core/health.h"
#include "core/programs.h"
#include "core/reference.h"
#include "core/tweaks/startup.h"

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
// `resolved_until`: health groups the user marked as fixed (settings.json).
Analysis analyze(SystemSnapshot snapshot, const std::map<std::wstring, int64_t>& resolved_until = {});

// State of a catalog item, read without changing anything.
struct CatalogReportRow {
    std::wstring id, group, title;
    int impact = 0;
    bool suggested = false, advanced = false;
    bool readable = false, active = false, partial = false;
    std::wstring error;
};

struct ReportInput {
    const Analysis& analysis;
    std::optional<Reference> reference;  // reference.json, if present
    std::wstring reference_error;        // why it could not be read
    std::optional<CleanupScan> cleanup;  // sections "pulizia" and whole report
    std::vector<std::filesystem::path> excluded_paths;  // from settings.json
    std::wstring settings_error;         // settings.json present but unreadable
    std::optional<std::vector<CatalogReportRow>> catalog;  // section "catalogo" and whole report
    std::wstring catalog_error;
    std::optional<std::vector<tweaks::StartupEntry>> startup;  // section "avvio" and whole report
    std::optional<std::vector<Program>> programs;              // section "programmi" and whole report
    std::wstring programs_error;
    // Section "monitor" and whole report: already written by core/monitor (processes_markdown / processes_json).
    std::optional<std::string> monitor_markdown, monitor_json;
    std::wstring monitor_error;
};

// Section names accepted by --section; empty = whole report.
inline constexpr const wchar_t* kReportSections[] = { L"hardware", L"salute",  L"sistema",   L"catalogo",  L"avvio",
                                                      L"programmi", L"spazio", L"pulizia",  L"riferimento", L"monitor" };
bool is_report_section(const std::wstring& name);
std::wstring report_sections_list();  // "hardware, salute, ..., riferimento, monitor"

// UTF-8 text.
std::string report_markdown(const ReportInput& in, const std::wstring& section);
std::string report_json(const ReportInput& in, const std::wstring& section);

} // namespace md
