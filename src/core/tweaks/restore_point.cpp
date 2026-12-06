#include "core/tweaks/restore_point.h"

#include "core/format.h"
#include "core/log.h"
#include "core/tweaks/restore_file.h"
#include "platform/restore.h"

#include <format>

namespace md::tweaks {

RestorePointStep make_verified_restore_point(Backend& backend, const std::wstring& title, const std::filesystem::path& restore_dir,
                                             const std::function<void(const std::wstring&)>& progress)
{
    RestorePointStep r;
    const std::wstring drive = windows_drive();
    const auto protection = system_protection_on(drive);
    if (protection && !*protection) {
        r.error = L"la Protezione sistema su " + drive + L" è spenta";
        log::warning(L"Punto di ripristino non creato: " + r.error);
        return r;
    }

    const Step frequency{ Op{ OpType::RegistryValue, L"HKLM", L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore",
                              L"SystemRestorePointCreationFrequency" },
                          Value::dword(0) };
    const std::wstring frequency_title = L"Punti di ripristino senza attesa di 24 ore";
    std::vector<SavedValue> saved;
    add_current_values(backend, frequency_title, { frequency }, saved);
    if (!saved.empty()) {
        progress(L"Salvo il valore di adesso nel file di ripristino…");
        const int64_t now = fmt::now_utc_ticks();
        const SYSTEMTIME t = fmt::local_time_of(now);
        const std::wstring stamp = std::format(L"{:04}-{:02}-{:02} {:02}-{:02}-{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        const auto file = restore_dir / restore_file_name(stamp, title);
        std::wstring error;
        if (write_restore_file(file, restore_file_text(saved, title, fmt::timestamp_utc_ticks(now)), &error)) {
            r.restore_file = file;
            const auto f = apply_steps(backend, L"restore.frequency", frequency_title, { frequency });
            for (const auto& c : f.changes)
                log::info(std::format(L"Modificato: {} · {}: {} → {}", c.item_title, describe_target(c.op), describe_value(c.op, c.before),
                                      describe_value(c.op, c.after)));
            if (!f.ok)
                log::warning(L"Frequenza dei punti di ripristino non cambiata: " + f.error);
        } else {
            // Without the file the value is not changed; the point may still be created.
            log::warning(L"File di ripristino non scritto, frequenza dei punti non cambiata: " + error);
        }
    }

    progress(L"Creo il punto di ripristino (può volerci un minuto)…");
    const RestorePointResult rp = create_restore_point(title);
    log::info(L"Punto di ripristino: " + (rp.details.empty() ? std::wstring(L"nessun dettaglio") : rp.details));
    r.verified = rp.verified;
    r.error = rp.error;
    if (r.verified)
        log::info(L"Punto di ripristino creato e verificato");
    else
        log::warning(L"Punto di ripristino non riuscito: " + r.error);
    return r;
}

} // namespace md::tweaks
