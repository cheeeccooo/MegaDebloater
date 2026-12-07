#pragma once

// Primo avvio (plan, 5.6) and the Dischi / Sicurezza tabs of Salute (5.5): every value read
// is compared with what this hardware can do. Pure functions of a SystemSnapshot, for tests.

#include "core/snapshot.h"
#include "core/status.h"

#include <string>
#include <vector>

namespace md {

struct CheckItem {
    std::wstring id;           // stable across runs, used by the reference: "ram.speed", "gpu:<pnp id>.link"
    std::wstring title;        // "Velocità della RAM"
    std::wstring current;      // "6400 MT/s"
    std::wstring expected;     // "6400 MT/s"; empty when there is nothing to compare with
    Status status = Status::Info;
    std::wstring explanation;  // what the value means
    std::wstring action;       // what to do, with the path (BIOS, Settings)
    std::wstring source;       // where the value comes from: WMI class, registry key, command
    std::wstring reference;    // value saved by "Salva come riferimento"; empty = not compared
};

struct CheckGroup {
    std::wstring id;     // "ram", "cpu", ...
    std::wstring title;  // "RAM"
    std::vector<CheckItem> items;
};

struct CheckCounts {
    int attention = 0, warning = 0, ok = 0, info = 0, unknown = 0;
    int total() const { return attention + warning + ok + info + unknown; }
};

// Primo avvio → Controllo del PC: RAM, CPU, Scheda video, Dischi, Monitor, Rete, Firmware e sicurezza,
// Dispositivi, Driver, Energia, Windows, Gioco.
std::vector<CheckGroup> setup_checks(const SystemSnapshot& s);

// Salute → Dischi.
std::vector<CheckGroup> disk_health_checks(const SystemSnapshot& s);

// Salute → Sicurezza e aggiornamenti.
std::vector<CheckGroup> security_checks(const SystemSnapshot& s);

CheckCounts count_checks(const std::vector<CheckGroup>& groups);

// Explanation of a Device Manager error code (ConfigManagerErrorCode).
std::wstring device_error_text(int code);

// Explanation of an activation error (LicenseStatusReason or slmgr codes).
std::wstring activation_error_text(uint32_t hresult);

// "Patriot Viper..." friendly PC name: model, or board when the model is a placeholder.
std::wstring pc_display_name(const SystemSnapshot& s);

// "AMD Ryzen 7 7800X3D 8-Core Processor" -> without trailing core count and extra spaces.
std::wstring short_cpu_name(const std::wstring& name);

} // namespace md
