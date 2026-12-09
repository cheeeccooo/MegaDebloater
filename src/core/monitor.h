#pragma once

// Monitor (plan, 5.11): what runs on the PC now, grouped by what it belongs to (a service, a Store
// app, a program), how heavy it is, what starts it again and how to stop it by hand. Information
// only: the app never stops, kills or disables anything from here; it says where and how, and
// opens the place in Windows. Pure, for tests: platform/proc_list reads the system; the knowledge
// base is "monitor" in data/catalog.json.

#include "core/tweaks/startup.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace md::monitor {

// Essential: never to be stopped (a fixed list in the code, which neither the catalog nor Claude
// can change). Windows: a component of Windows or of a driver: leave it unless you know why.
// Optional: stop it if you do not use what it does. Bloat: advised to stop. Unknown: not in the
// knowledge base: Claude can say.
enum class Kind { Essential, Windows, Optional, Bloat, Unknown };
inline constexpr int kKindCount = 5;
const wchar_t* kind_text(Kind k);  // "Essenziale", "Di Windows o di un driver", "Facoltativo", "Consigliato fermarlo", "Da valutare"
const char* kind_slug(Kind k);     // "essential", "windows", "optional", "bloat", "unknown"
std::optional<Kind> kind_from_slug(const std::string& slug);

// An entry of the knowledge base. Names are kept lowercase; a final '*' matches a prefix
// ("cdpusersvc_*" for the per-user copies of a service).
struct Known {
    std::wstring id, title, explanation, advice, manual;
    Kind kind = Kind::Unknown;
    std::vector<std::wstring> exes, services, packages, paths, tasks;
    std::wstring catalog_item;   // Debloat item that switches the feature off properly
    std::wstring service_start;  // "disabled" or "manual": what to choose in Servizi
    bool helper = false;         // msedgewebview2: counted with the program that opened it
};

struct Knowledge {
    std::vector<Known> entries;
    const Known* find(const std::wstring& id) const;
    const Known* by_exe(const std::wstring& exe_name) const;
    const Known* by_service(const std::wstring& service) const;
    const Known* by_package(const std::wstring& family) const;
    const Known* by_path(const std::wstring& path) const;
};

// Accepts the whole catalog file ({"monitor": {...}, "tweaks": {...}}). `catalog_items`: ids of
// the Debloat items, to check the references (empty: not checked).
std::optional<Knowledge> parse_knowledge(const std::string& catalog_json, const std::set<std::wstring>& catalog_items, std::wstring* error);

// The knowledge base embedded in the exe, checked against the Debloat catalog.
std::optional<Knowledge> load_knowledge(std::wstring* error);

// Matches a lowercase name against a pattern of the knowledge base ('*' at the end: prefix).
bool name_matches(const std::wstring& pattern, const std::wstring& name);

// ---------------------------------------------------------------- what the system says

struct Process {
    uint32_t pid = 0, parent = 0, session = 0, threads = 0;
    std::wstring name;            // "svchost.exe", "System", "Memory Compression"
    std::wstring path;            // full path; empty when Windows does not say (protected processes)
    std::wstring package_family;  // Store apps
    uint64_t cpu_100ns = 0;       // kernel + user time
    uint64_t private_bytes = 0;
    uint64_t io_bytes = 0;        // read + write
    int64_t created = 0;          // FILETIME ticks
    bool has_window = false;      // a visible top-level window
};

struct Service {
    std::wstring name, display_name;
    std::wstring start;   // "auto", "delayed-auto", "manual", "disabled", "boot", "system"
    uint32_t pid = 0;
    std::wstring binary;  // program of the service (its configuration), when the process does not say
};

// A package installed inside the Windows folder (SystemApps): one package holds unrelated programs
// (the touch keyboard and «Riprendi» share MicrosoftWindows.Client.CBS), so they are grouped by file.
bool system_app_path(const std::wstring& path, const std::wstring& windir_lower);

// Description, company and signer of a program file (cached by path).
struct FileFacts {
    std::wstring description, company;
    std::wstring signer;        // subject of the Authenticode signature, if valid
    bool signature_checked = false;
};

// An Exec action of a scheduled task.
struct TaskAction {
    std::wstring task;     // "\Microsoft\Windows\Application Experience\Microsoft Compatibility Appraiser"
    std::wstring program;  // expanded, lowercase
    bool enabled = true;
};

struct Sample {
    int64_t at = 0;  // FILETIME ticks
    unsigned cpus = 1;
    uint64_t ram_total = 0, ram_available = 0;
    std::vector<Process> processes;
    std::vector<Service> services;  // running ones, with their PID
};

// ---------------------------------------------------------------- what the app shows

enum class LauncherType { Service, Startup, Task, Background, Parent };

// Something that starts the group again.
struct Launcher {
    LauncherType type = LauncherType::Service;
    std::wstring id;    // service name, startup entry id, task path, package family, parent PID
    std::wstring text;  // what the user sees: display name, entry name, task path, app or program
    std::wstring state; // service start type; "acceso"/"spento" for startup and tasks
};

struct Group {
    std::wstring key;      // "svc:diagtrack", "pkg:<family>", "exe:%userprofile%\appdata\...\x.exe", "name:system"
    std::wstring title;    // what the user reads
    std::wstring detail;   // description or company
    std::wstring exe;      // image name
    std::wstring path;     // with %USERPROFILE% instead of the profile folder
    std::wstring package_family;
    std::wstring company, signer;
    Kind kind = Kind::Unknown;
    std::wstring known_id;  // knowledge base entry, if any
    std::wstring reason;    // why that kind, when not from the knowledge base
    bool suspicious = false;  // the name of a Windows process, outside the Windows folder
    bool self = false;        // MegaDebloater
    bool has_window = false;
    std::vector<uint32_t> pids;
    std::vector<Service> services;
    std::vector<Launcher> launchers;
    double cpu = 0;           // % of the whole PC in the last interval
    uint64_t private_bytes = 0;
    double io_per_second = 0;
    // Since each process started (the counters Windows keeps): for «da quando hai acceso il PC».
    uint64_t cpu_total_100ns = 0, io_total = 0;
    int64_t oldest_created = 0;
};

// What build_groups needs besides the samples.
struct Context {
    const Knowledge* kb = nullptr;
    std::wstring windir;   // "c:\windows" (lowercase)
    std::wstring profile;  // "c:\users\name" (lowercase): replaced by %USERPROFILE%
    uint32_t self_pid = 0;
    std::map<std::wstring, FileFacts> facts;            // by lowercase full path
    std::vector<tweaks::StartupEntry> startup;
    std::vector<TaskAction> tasks;
    std::set<std::wstring> background_off;              // package families with «in background: Mai» (lowercase)
};

// Groups the processes of `now`; `before` (the previous sample) gives CPU and disk per second.
// Sorted by weight: CPU first, then memory.
std::vector<Group> build_groups(const Sample& now, const Sample* before, const Context& ctx);

// The path as shown and as key: %USERPROFILE% instead of the profile folder.
std::wstring display_path(const std::wstring& path, const std::wstring& profile_lower);

// ---------------------------------------------------------------- how to stop it by hand

// One step the user does in Windows; `link` opens the place (core/settings_link.h ids and URIs),
// `catalog_item` points to a Debloat item. Both may be empty.
struct ManualStep {
    std::wstring text;
    std::wstring link, link_label;
    std::wstring catalog_item;
    bool warning = false;  // a component of Windows: restore point first
};

// The steps that stop the group and keep it from starting again, in the order to follow.
// Empty for essential processes.
std::vector<ManualStep> manual_steps(const Group& g, const Knowledge& kb, const std::map<std::wstring, std::wstring>& catalog_titles);

// ---------------------------------------------------------------- Claude

struct Advice {
    std::wstring key;
    std::wstring verdict;  // "ferma", "facoltativo", "lascia"
    std::wstring reason;   // why, in plain Italian
    std::wstring how;      // what to do by hand, when Claude adds something
};

struct ClaudeAnswer {
    std::wstring summary;
    std::vector<Advice> advice;
};

// The output of «claude -p --output-format json» (or the bare answer): the JSON object described
// in CLAUDE.md, also inside a ```json block. Unknown verdicts are dropped.
std::optional<ClaudeAnswer> parse_claude_answer(const std::string& output, std::wstring* error);

// processi.md: the groups as Claude reads them (no user name: %USERPROFILE%).
std::string processes_markdown(const std::vector<Group>& groups, const Knowledge& kb, const Sample& now);
// The same for --report --format json (a JSON object, UTF-8).
std::string processes_json(const std::vector<Group>& groups, const Knowledge& kb, const Sample& now);
// CLAUDE.md of the folder: the rules and the format of the answer.
std::string claude_md_for_monitor(const std::wstring& exe_path);
std::wstring prompt_monitor_analysis();
std::wstring prompt_monitor_chat();
std::wstring prompt_monitor_group(const std::wstring& title, const std::wstring& key);

} // namespace md::monitor
