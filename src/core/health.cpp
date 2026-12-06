#include "core/health.h"

#include "core/format.h"
#include "core/snapshot.h"

#include <algorithm>
#include <cwctype>
#include <format>
#include <map>

namespace md {
namespace {

constexpr int64_t kTicksPerDay = 10'000'000LL * 86400;
constexpr int64_t kTicksPerMinute = 10'000'000LL * 60;

std::wstring lower(std::wstring_view s)
{
    std::wstring out(s);
    for (auto& c : out)
        c = static_cast<wchar_t>(std::towlower(c));
    return out;
}

bool starts_with(const std::wstring& s, std::wstring_view prefix)
{
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

// First data value, named or not (disk, Application Error...).
std::wstring first_data(const RawEvent& e)
{
    return e.data.empty() ? std::wstring() : e.data.front().second;
}

struct GroupText {
    const wchar_t* title;
    Status status;
    const wchar_t* meaning;
    const wchar_t* action;
};

// Texts of each group. Second person, plain words (plan, 3).
const std::map<std::wstring, GroupText>& texts()
{
    static const std::map<std::wstring, GroupText> t = {
        { L"bugcheck",
          { L"Schermate blu", Status::Attention,
            L"Windows si è fermato per un errore grave e si è riavviato. Il codice indica la causa probabile: spesso un driver, a volte la RAM o l'alimentazione.",
            L"Guarda il codice qui sotto. Se è recente, aggiorna il driver indicato o il BIOS; se la RAM ha EXPO/XMP attivo e le schermate blu sono frequenti, prova a spegnerlo per qualche giorno. Se capita di nuovo, chiedi a Claude con il rapporto." } },
        { L"power-loss",
          { L"Spegnimenti improvvisi", Status::Ok,
            L"Il PC si è spento senza passare dallo spegnimento di Windows, ma senza schermata blu: interruttore dell'alimentatore, presa staccata o mancanza di corrente.",
            L"Se ricordi di aver spento così il PC, non devi fare niente. Se succede da solo mentre lo usi, controlla alimentatore, cavi e ciabatta." } },
        { L"whea",
          { L"Errori hardware", Status::Attention,
            L"Il processore, la RAM o un dispositivo PCIe hanno segnalato un errore hardware (WHEA). Anche se il PC funziona, non è normale.",
            L"Se hai fatto overclock o attivato EXPO/XMP, prova a tornare ai valori di fabbrica. Aggiorna il BIOS. Se l'errore indica un dispositivo PCIe, controlla che la scheda sia ben inserita." } },
        { L"gpu-driver",
          { L"Blocchi del driver video", Status::Attention,
            L"Il driver della scheda video ha smesso di rispondere e Windows l'ha riavviato: lo schermo diventa nero per un attimo o un gioco si chiude.",
            L"Aggiorna il driver video (installazione pulita). Se capita solo in un gioco, prova senza overclock della GPU. Se continua, controlla l'alimentazione della scheda video." } },
        { L"disk",
          { L"Errori di un disco interno", Status::Attention,
            L"Windows ha avuto problemi a leggere o scrivere su un disco interno. Può essere un cavo, il controller o il disco che si sta rovinando.",
            L"Guarda la scheda Dischi: salute, usura ed errori. Fai subito un backup dei file importanti. Per gli NVMe aggiorna il firmware del disco e il BIOS." } },
        { L"usb-removed",
          { L"Chiavetta tolta senza espellerla", Status::Ok,
            L"Il disco interessato non è un disco interno di questo PC: di solito è una chiavetta o un disco USB tolto mentre Windows lo stava usando.",
            L"Niente da fare. Per sicurezza, prima di togliere una chiavetta usa «Rimozione sicura»." } },
        { L"disk-fs",
          { L"File system", Status::Info,
            L"Windows ha trovato o corretto qualcosa nella struttura di un volume (NTFS). Di solito si sistema da solo.",
            L"Se il messaggio si ripete, controlla il disco con «chkdsk» dalle proprietà del disco → Strumenti → Controlla." } },
        { L"service",
          { L"Servizi che non partono", Status::Info,
            L"Uno o più servizi non sono partiti o si sono chiusi da soli.",
            L"Se capita ogni giorno allo stesso servizio, guarda il nome qui sotto: spesso è un programma disinstallato male o un driver vecchio." } },
        { L"disabled-service",
          { L"Servizi disattivati cercati da Windows", Status::Ok,
            L"Windows ha provato ad avviare servizi che sono disattivati. È l'effetto normale del debloat o di una tua scelta.",
            L"Niente da fare." } },
        { L"bluetooth",
          { L"Bluetooth", Status::Attention,
            L"Il Bluetooth ha avuto errori: dispositivi che si scollegano o la scheda che non risponde.",
            L"Aggiorna il driver Bluetooth del produttore della scheda madre o della scheda Wi-Fi. Se usi un adattatore USB, provalo su un'altra porta." } },
        { L"restore",
          { L"Punti di ripristino e copie", Status::Attention,
            L"Windows non è riuscito a creare un punto di ripristino o una copia shadow del volume.",
            L"Controlla che la Protezione sistema sia attiva e che ci sia spazio libero sul disco di Windows. Servono per annullare le modifiche al sistema." } },
        { L"app-crash",
          { L"Programmi che si chiudono", Status::Info,
            L"Alcuni programmi si sono chiusi da soli o si sono bloccati.",
            L"Se è sempre lo stesso programma, aggiornalo o reinstallalo." } },
        { L"update-failed",
          { L"Aggiornamenti non riusciti", Status::Info,
            L"L'installazione di un aggiornamento di Windows o di un'app dello Store non è riuscita.",
            L"Di solito Windows riprova da solo. Se lo stesso aggiornamento fallisce più volte, apri Windows Update e usa «Riprova»." } },
        { L"activation",
          { L"Licenza di Windows", Status::Info,
            L"Il servizio che gestisce la licenza di Windows ha registrato degli errori. Se Windows è attivato, sono di solito controlli non riusciti senza conseguenze.",
            L"Guarda lo stato dell'attivazione nella scheda Sicurezza e aggiornamenti." } },
        { L"other",
          { L"Altri errori di Windows", Status::Ok,
            L"Errori di componenti di Windows che compaiono su quasi tutti i PC (per esempio DistributedCOM 10016) e non hanno effetti visibili.",
            L"Niente da fare, a meno che tu non stia cercando la causa di un problema preciso." } },
    };
    return t;
}

struct Classified {
    std::wstring group;
    std::wstring detail;  // key for the details list (stop code, service, application, disk)
};

Classified classify(const RawEvent& e, const HealthContext& ctx)
{
    const std::wstring p = lower(e.provider);
    const uint32_t id = e.id;

    if ((p == L"microsoft-windows-wer-systemerrorreporting" || lower(e.source) == L"bugcheck") && id == 1001) {
        const uint32_t code = parse_bugcheck_code(e.value(L"param1").empty() ? first_data(e) : e.value(L"param1"));
        return { L"bugcheck", std::format(L"0x{:X}", code) };
    }
    if (p == L"microsoft-windows-kernel-power" && id == 41) {
        const uint32_t code = parse_bugcheck_code(e.value(L"BugcheckCode"));
        if (code != 0)
            return { L"bugcheck", std::format(L"0x{:X}", code) };
        const bool button = !e.value(L"PowerButtonTimestamp").empty() && e.value(L"PowerButtonTimestamp") != L"0";
        return { L"power-loss", button ? L"pulsante di accensione tenuto premuto" : L"interruttore o mancanza di corrente" };
    }
    if (p == L"microsoft-windows-whea-logger")
        return { L"whea", std::format(L"evento {}", id) };
    if ((p == L"display" && id == 4101) || p == L"nvlddmkm" || p == L"amdkmdag" || p == L"amdwddmg" || starts_with(p, L"igfx"))
        return { L"gpu-driver", e.provider };
    if (p == L"disk" && (id == 7 || id == 51 || id == 153 || id == 157)) {
        const int n = harddisk_number(first_data(e));
        const std::wstring where = n >= 0 ? std::format(L"Disco {}", n) : std::wstring(L"disco");
        if (n >= 0 && !ctx.internal_disks.count(n))
            return { L"usb-removed", where };
        return { L"disk", where };
    }
    if (p == L"stornvme" || p == L"storahci")
        return { L"disk", e.provider };
    if (p == L"ntfs" || p == L"microsoft-windows-ntfs")
        return { L"disk-fs", std::format(L"Ntfs {}", id) };
    if (p == L"service control manager" &&
        (id == 7000 || id == 7001 || id == 7009 || id == 7023 || id == 7031 || id == 7034)) {
        // 7009: "A timeout was reached (%1 milliseconds) while waiting for the %2 service": the
        // service is the second value.
        std::wstring name = e.value(id == 7009 ? L"param2" : L"param1");
        if (name.empty())
            name = first_data(e);
        const std::wstring reason = e.value(L"param2");
        if (id == 7000 && (reason.find(L"1058") != std::wstring::npos || ctx.disabled_services.count(lower(name))))
            return { L"disabled-service", name };
        return { L"service", name };
    }
    if (p == L"bthusb" || p == L"bthport" || starts_with(p, L"microsoft-windows-bluetooth"))
        return { L"bluetooth", e.provider };
    if (p == L"vss" || p == L"spp" || p == L"microsoft-windows-systemrestore" || p == L"systemrestore") {
        // 0x8007045B = ERROR_SHUTDOWN_IN_PROGRESS: VSS asked for a service while Windows was shutting down.
        for (const auto& [name, value] : e.data)
            if (lower(value).find(L"0x8007045b") != std::wstring::npos)
                return { L"other", L"VSS durante lo spegnimento" };
        return { L"restore", std::format(L"{} {}", e.provider, id) };
    }
    if ((p == L"application error" && id == 1000) || (p == L"application hang" && id == 1002)) {
        std::wstring app = e.value(L"AppName");
        if (app.empty())
            app = first_data(e);
        return { L"app-crash", app.empty() ? std::wstring(L"programma") : app };
    }
    if (starts_with(p, L"microsoft-windows-appxdeployment") || (p == L"microsoft-windows-windowsupdateclient" && id == 20))
        return { L"update-failed", e.provider == L"Microsoft-Windows-WindowsUpdateClient" ? L"Windows Update" : L"App dello Store" };
    if (p == L"microsoft-windows-security-spp")
        return { L"activation", std::format(L"evento {}", id) };
    if (e.level <= 2) // unknown errors and critical events; unknown warnings are too noisy to show
        return { L"other", std::format(L"{} {}", e.provider, id) };
    return {};
}

} // namespace

uint32_t parse_bugcheck_code(const std::wstring& text)
{
    size_t i = 0;
    while (i < text.size() && std::iswspace(text[i]))
        ++i;
    if (i >= text.size())
        return 0;
    try {
        if (text.compare(i, 2, L"0x") == 0 || text.compare(i, 2, L"0X") == 0)
            return static_cast<uint32_t>(std::stoull(text.substr(i + 2), nullptr, 16));
        if (std::iswdigit(text[i]))
            return static_cast<uint32_t>(std::stoull(text.substr(i), nullptr, 10));
    } catch (...) {
    }
    return 0;
}

int harddisk_number(const std::wstring& text)
{
    const std::wstring l = lower(text);
    const size_t p = l.find(L"\\device\\harddisk");
    if (p == std::wstring::npos)
        return -1;
    size_t i = p + 16;
    if (i >= l.size() || !std::iswdigit(l[i]))
        return -1;
    int n = 0;
    while (i < l.size() && std::iswdigit(l[i]))
        n = n * 10 + (l[i++] - L'0');
    return n;
}

std::wstring bugcheck_name(uint32_t code)
{
    static const std::map<uint32_t, const wchar_t*> names = {
        { 0x0A, L"IRQL_NOT_LESS_OR_EQUAL" },
        { 0x19, L"BAD_POOL_HEADER" },
        { 0x1A, L"MEMORY_MANAGEMENT" },
        { 0x1E, L"KMODE_EXCEPTION_NOT_HANDLED" },
        { 0x24, L"NTFS_FILE_SYSTEM" },
        { 0x3B, L"SYSTEM_SERVICE_EXCEPTION" },
        { 0x50, L"PAGE_FAULT_IN_NONPAGED_AREA" },
        { 0x7A, L"KERNEL_DATA_INPAGE_ERROR" },
        { 0x7E, L"SYSTEM_THREAD_EXCEPTION_NOT_HANDLED" },
        { 0x9F, L"DRIVER_POWER_STATE_FAILURE" },
        { 0xC2, L"BAD_POOL_CALLER" },
        { 0xD1, L"DRIVER_IRQL_NOT_LESS_OR_EQUAL" },
        { 0xEF, L"CRITICAL_PROCESS_DIED" },
        { 0x101, L"CLOCK_WATCHDOG_TIMEOUT" },
        { 0x116, L"VIDEO_TDR_FAILURE" },
        { 0x117, L"VIDEO_TDR_TIMEOUT_DETECTED" },
        { 0x124, L"WHEA_UNCORRECTABLE_ERROR" },
        { 0x133, L"DPC_WATCHDOG_VIOLATION" },
        { 0x139, L"KERNEL_SECURITY_CHECK_FAILURE" },
        { 0x141, L"VIDEO_ENGINE_TIMEOUT_DETECTED" },
        { 0x154, L"UNEXPECTED_STORE_EXCEPTION" },
        { 0x1A8, L"BUGCODE_ID_DRIVER" },
    };
    const auto it = names.find(code);
    return it == names.end() ? std::wstring() : std::wstring(it->second);
}

std::vector<HealthGroup> classify_events(const std::vector<RawEvent>& events, const HealthContext& ctx)
{
    // Times of BugCheck 1001: a Kernel-Power 41 with a stop code near one of them is the same crash.
    std::vector<int64_t> bugcheck_times;
    for (const auto& e : events)
        if (e.id == 1001 && classify(e, ctx).group == L"bugcheck")
            bugcheck_times.push_back(e.time);

    std::map<std::wstring, HealthGroup> groups;
    std::map<std::wstring, std::map<std::wstring, int>> detail_counts;
    std::map<std::wstring, int64_t> future_last;  // groups with events dated after now
    const int64_t today = (ctx.now_utc + ctx.local_offset) / kTicksPerDay;

    for (const auto& e : events) {
        const Classified c = classify(e, ctx);
        if (c.group.empty())
            continue;
        if (c.group == L"bugcheck" && e.id == 41) {
            const bool duplicate = std::any_of(bugcheck_times.begin(), bugcheck_times.end(), [&](int64_t t) {
                return std::llabs(t - e.time) < 30 * kTicksPerMinute;
            });
            if (duplicate)
                continue;
        }
        HealthGroup& g = groups[c.group];
        if (g.id.empty()) {
            const GroupText& t = texts().at(c.group);
            g.id = c.group;
            g.title = t.title;
            g.status = t.status;
            g.meaning = t.meaning;
            g.action = t.action;
        }
        ++g.count;
        // An event dated after now was written while the clock was ahead: it counts, but it does
        // not say when the problem last happened (that would keep it «not fixed» for days).
        if (ctx.now_utc == 0 || e.time <= ctx.now_utc + 5 * kTicksPerMinute)
            g.last = std::max(g.last, e.time);
        else
            future_last[c.group] = std::max(future_last[c.group], e.time);
        const int64_t days_ago = today - (e.time + ctx.local_offset) / kTicksPerDay;
        if (days_ago >= 0 && days_ago < kTimelineDays)
            ++g.per_day[static_cast<size_t>(kTimelineDays - 1 - days_ago)];
        if (!c.detail.empty())
            ++detail_counts[c.group][c.detail];
        g.samples.push_back(e);
    }

    std::vector<HealthGroup> out;
    for (auto& [id, g] : groups) {
        if (g.last == 0)
            g.last = future_last[id];  // only events from a clock that was ahead: the best there is
        // Newest samples only.
        std::sort(g.samples.begin(), g.samples.end(), [](const RawEvent& a, const RawEvent& b) { return a.time > b.time; });
        if (g.samples.size() > kMaxSamples)
            g.samples.resize(kMaxSamples);

        // Details, most frequent first.
        std::vector<std::pair<std::wstring, int>> d(detail_counts[id].begin(), detail_counts[id].end());
        std::sort(d.begin(), d.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
        int max_same = 0;
        for (const auto& [key, n] : d) {
            max_same = std::max(max_same, n);
            std::wstring label = key;
            if (id == L"bugcheck") {
                const std::wstring name = bugcheck_name(parse_bugcheck_code(key));
                if (!name.empty())
                    label += L" " + name;
            }
            g.details.push_back(n == 1 ? label : std::format(L"{} · {} volte", label, n));
            if (g.details.size() >= 12)
                break;
        }

        // Rules that depend on how often it happens.
        if (id == L"power-loss" && g.count > 3) {
            g.status = Status::Attention;
            g.meaning = L"Il PC si è spento più volte senza passare dallo spegnimento di Windows e senza schermata blu. Se non sei stato tu, può essere l'alimentatore o la corrente.";
        }
        if (id == L"service" && max_same >= 3)
            g.status = Status::Warning; // the same service fails again and again

        // Fixed? Marked by the user (until a newer event), or, for warnings only, nothing since
        // Windows started at least half an hour ago. «Da guardare» (blue screens, disk, WHEA)
        // can come back after days: a restart is no proof, only the user's mark turns them green.
        g.original = g.status;
        if (g.status == Status::Attention || g.status == Status::Warning) {
            const auto mark = ctx.resolved_until.find(id);
            if (mark != ctx.resolved_until.end() && g.last <= mark->second) {
                g.resolved = HealthGroup::Resolved::ByUser;
                g.status = Status::Ok;
            } else if (g.status == Status::Warning && ctx.boot_utc > 0 && g.last < ctx.boot_utc &&
                       ctx.now_utc - ctx.boot_utc >= 30 * kTicksPerMinute) {
                g.resolved = HealthGroup::Resolved::SinceBoot;
                g.status = Status::Ok;
            }
        }

        switch (g.resolved != HealthGroup::Resolved::No ? Status::Unknown : g.status) {
        case Status::Unknown: g.verdict = L"Risolto"; break;
        case Status::Attention: g.verdict = L"Da guardare"; break;
        case Status::Warning: g.verdict = L"Avviso"; break;
        case Status::Ok: g.verdict = L"Innocuo"; break;
        default: g.verdict = L"Informativo"; break;
        }
        out.push_back(std::move(g));
    }
    std::sort(out.begin(), out.end(), [&](const HealthGroup& a, const HealthGroup& b) {
        if (status_rank(a.status) != status_rank(b.status))
            return status_rank(a.status) < status_rank(b.status);
        return a.count > b.count;
    });
    return out;
}

HealthContext health_context(const SystemSnapshot& s, const std::map<std::wstring, int64_t>& resolved_until)
{
    HealthContext c;
    c.boot_utc = s.boot_time;
    c.resolved_until = resolved_until;
    for (const auto& d : s.disks)
        if (!d.usb && d.number >= 0)
            c.internal_disks.insert(d.number);
    c.disabled_services = s.disabled_services;
    c.now_utc = fmt::now_utc_ticks();
    c.local_offset = fmt::local_offset_ticks();
    return c;
}

} // namespace md
