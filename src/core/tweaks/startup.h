#pragma once

// Programs that start with Windows (plan, 5.7, Debloat → Avvio): the same places Task Manager shows
// and the same switch it uses (StartupApproved; the State of a Store app task). Turning one off
// never touches the program or its Run entry, and the engine saves the value of before in the
// restore file like every other change. Plain data: platform/startup reads the system.

#include "core/tweaks/catalog.h"
#include "core/tweaks/model.h"

#include <optional>
#include <string>
#include <vector>

namespace md::tweaks {

enum class StartupSource { RunUser, RunMachine, RunMachine32, FolderUser, FolderCommon, StoreApp };

struct StartupEntry {
    std::wstring id;           // "run-user|Discord": the same between readings
    StartupSource source = StartupSource::RunUser;
    std::wstring name;         // value name, file name without .lnk, or app name
    std::wstring description;  // of the program (FileDescription), if any
    std::wstring publisher;    // CompanyName, if any
    std::wstring command;      // command line, or the target of the link with its arguments
    std::wstring program;      // path of the program, when found
    bool enabled = true;
    bool policy = false;             // a Store app forced on or off by a policy: not changeable here
    bool windows_component = false;  // the program is in the Windows folder: danger zone
    Op approval;                     // where the on/off state is kept

    std::wstring display_name() const { return description.empty() ? name : description; }
};

// "Registro, solo per te", "Cartella Esecuzione automatica, per tutti", "App di Microsoft Store"...
const wchar_t* startup_source_text(StartupSource s);

// Where the switch of an entry is kept (StartupApproved or the State of the Store app task).
Op startup_approval_op(StartupSource s, const std::wstring& name, const std::wstring& store_task_key = {});

// On/off from the switch value: StartupApproved absent or with an even first byte is on; a Store
// app task is on with State 2 or 4 (3 and 4 come from a policy).
bool startup_enabled(StartupSource s, const Value& approval, bool* policy = nullptr);

// The value that turns it on or off.
Value startup_value(StartupSource s, bool on);

// The change as an engine item: id "startup:<id>". Turning off a component of Windows is Advanced
// (second confirmation and verified restore point); turning anything back on is not.
Item startup_item(const StartupEntry& e, bool on);

// The program of a command line: the quoted part, or the text up to ".exe". Environment variables
// are left as they are.
std::wstring program_of_command(const std::wstring& command);

} // namespace md::tweaks
