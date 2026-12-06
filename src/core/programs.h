#pragma once

// Installed programs (plan, 5.4): the Uninstall keys of the registry and the Store packages of the
// user. Pure decisions here (what is shown, how it is removed), for tests; the reading and the
// uninstallers are in platform/programs.h.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace md {

enum class ProgramKind { Desktop, Store };

// Where an Uninstall key lives.
enum class UninstallView { Machine64, Machine32, User };

// Raw values of one Uninstall key.
struct UninstallEntry {
    UninstallView view = UninstallView::Machine64;
    std::wstring key_name;  // subkey under ...\Uninstall: a product code for Windows Installer
    std::wstring display_name, display_version, publisher, install_date, install_location;
    std::wstring uninstall_string, quiet_uninstall_string, parent_key_name, release_type;
    std::optional<uint32_t> estimated_size_kb, system_component, windows_installer, no_remove;
};

// Raw facts of one Store (AppX/MSIX) package of the user.
struct PackageEntry {
    std::wstring full_name, family_name, display_name, publisher, version, location;
    int64_t installed_utc_ticks = 0;  // FILETIME ticks, 0 unknown
    bool framework = false, resource = false, system = false, store_signed = false, non_removable = false;
};

struct Program {
    std::wstring id;  // "HKLM64\<key>", "HKLM32\<key>", "HKCU\<key>", "appx\<family name>"
    ProgramKind kind = ProgramKind::Desktop;
    std::wstring name, publisher, version;
    std::wstring install_date;  // "2026-12-06"; empty when unknown
    uint64_t size = 0;          // bytes; 0 with size_known false when unknown
    bool size_known = false;
    std::wstring location;           // install folder, when known
    std::wstring uninstall_command;  // Desktop: the command line that runs
    std::wstring package_full_name;  // Store
    bool store_app = false;          // label «App dello Store»
    bool can_uninstall = true;
    std::wstring cannot_reason;  // why not, when !can_uninstall
    std::wstring warning;        // shown in the confirmation
};

// The shown program for an Uninstall key, or nullopt for the hidden ones (Windows components,
// updates, entries without a name or a way to remove them).
std::optional<Program> program_from_uninstall(const UninstallEntry& e);

// The shown program for a package, or nullopt for frameworks, resources and Windows' own parts.
std::optional<Program> program_from_package(const PackageEntry& p);

// Windows Installer: "MsiExec.exe /I{GUID}" opens the repair page; "/X{GUID}" removes. Built from
// the product code when the key is a GUID, otherwise the uninstall string as it is.
std::wstring desktop_uninstall_command(const UninstallEntry& e);

// "20261206" -> "2026-12-06"; empty if it is not a valid date.
std::wstring install_date_from_registry(const std::wstring& yyyymmdd);

// Store packages that must never be removed (plan, 5.7 «Mai rimovibili»): App Installer (winget),
// Sicurezza di Windows, codecs, runtimes, shell parts. By family name prefix, case-insensitive.
bool is_protected_package(const std::wstring& family_name);

// Same program seen in more places (64- and 32-bit keys, the same name and version): one row,
// keeping the entry with the most facts. Sorted by name, case-insensitive.
std::vector<Program> merge_programs(std::vector<Program> programs);

// Lowercase, for searching and sorting.
std::wstring fold_case(const std::wstring& s);

// What an uninstaller left behind, found after it ended (plan, 5.4): removed only after the
// user's confirmation.
struct Leftover {
    enum class Kind { Folder, RegistryKey };
    Kind kind = Kind::Folder;
    std::wstring path;   // folder, or a key: "HKLM\SOFTWARE\Editore\Programma", "HKU\<SID>\Software\..."
    std::wstring label;  // as shown: the folder, or "HKCU\Software\..." / "Utente <nome> › Software\..."
    uint64_t bytes = 0;  // folders
};

// Folder and key names a program's leftovers may have: the last folder of its install location
// and its name without version and brackets ("Miniforge3 26.9.4-2 (Python 3.14 64-bit)" ->
// "Miniforge3"). Generic names (Microsoft, Common Files, Temp...) and very short ones are never
// returned, so nothing shared can match.
std::vector<std::wstring> leftover_names(const Program& p);

// The publisher as folders usually spell it: as it is and without the company suffix
// ("Valve Corporation" -> "Valve Corporation", "Valve"). Empty for generic publishers.
std::vector<std::wstring> publisher_folder_names(const std::wstring& publisher);

} // namespace md
