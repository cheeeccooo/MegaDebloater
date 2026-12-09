#include "core/report.h"

#include "core/format.h"
#include "platform/strings.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <format>

namespace md {
namespace {

using nlohmann::json;

constexpr size_t kReportSamples = 5;
constexpr size_t kMessageMax = 400;

std::string u8(const std::wstring& s)
{
    return to_utf8(s);
}

const wchar_t* state_text(ReadState s)
{
    switch (s) {
    case ReadState::Ok: return L"letto";
    case ReadState::NeedsAdmin: return L"non letto: serve amministratore";
    default: return L"non letto";
    }
}

std::wstring one_line(std::wstring s, size_t max)
{
    for (auto& c : s)
        if (c == L'\r' || c == L'\n' || c == L'\t')
            c = L' ';
    std::wstring out;
    for (wchar_t c : s)
        if (!(c == L' ' && !out.empty() && out.back() == L' '))
            out += c;
    if (out.size() > max)
        out = out.substr(0, max) + L"…";
    return out;
}

// Markdown table cells cannot hold "|".
std::wstring cell(std::wstring s)
{
    for (size_t p = 0; (p = s.find(L'|', p)) != std::wstring::npos; p += 2)
        s.replace(p, 1, L"\\|");
    return s;
}

std::wstring status_tag(Status s)
{
    switch (s) {
    case Status::Ok: return L"a posto";
    case Status::Attention: return L"DA SISTEMARE";
    case Status::Warning: return L"AVVISO";
    case Status::Info: return L"info";
    default: return L"non letto";
    }
}

const char* status_key(Status s)
{
    switch (s) {
    case Status::Ok: return "ok";
    case Status::Attention: return "attention";
    case Status::Warning: return "warning";
    case Status::Info: return "info";
    default: return "unknown";
    }
}

std::wstring level_name(uint8_t level)
{
    switch (level) {
    case 1: return L"critico";
    case 2: return L"errore";
    case 3: return L"avviso";
    default: return L"informazione";
    }
}

bool wants(const std::wstring& section, const wchar_t* name)
{
    return section.empty() || section == name;
}

std::wstring link_text(const std::optional<PcieLink>& l)
{
    if (!l || !l->known())
        return L"";
    return std::format(L"{} x{} (massimo {} x{})", pcie_gen_name(l->current_gen), l->current_width, pcie_gen_name(l->max_gen), l->max_width);
}

// ------------------------------------------------------------------ markdown
void md_hardware(std::wstring& o, const SystemSnapshot& s)
{
    o += L"## Hardware e Windows\n\n| Voce | Valore |\n|---|---|\n";
    auto row = [&](const std::wstring& k, const std::wstring& v) { o += L"| " + cell(k) + L" | " + cell(v) + L" |\n"; };
    row(L"PC", pc_display_name(s) + (s.laptop ? L" (portatile)" : L" (fisso)"));
    row(L"Produttore e modello (SMBIOS)", s.manufacturer + L" / " + s.model);
    row(L"Scheda madre", s.board_manufacturer + L" " + s.board_model);
    row(L"BIOS", s.firmware.bios_vendor + L" " + s.firmware.bios_version + L" del " + fmt::date_ymd(s.firmware.bios_date));
    row(L"Processore", std::format(L"{} ({} core, {} thread)", s.cpu.name, s.cpu.cores, s.cpu.threads));
    row(L"RAM", fmt::bytes(s.ram_installed()) + L" installati, " + fmt::bytes(s.ram_total) + L" disponibili per Windows");
    for (const auto& m : s.memory)
        row(L"Modulo " + SystemSnapshot::module_label(m),
            std::format(L"{} {} · {} · configurata {} MT/s · SMBIOS {} MT/s · dal codice {} · {} mV (canale {})", m.manufacturer,
                        m.part_number, fmt::bytes(m.capacity), m.configured_mts, m.rated_mts,
                        m.part_mts ? std::to_wstring(m.part_mts) + L" MT/s" : L"non riconosciuta", m.voltage_mv,
                        memory_channel(m.bank, m.slot) ? std::wstring(1, memory_channel(m.bank, m.slot)) : L"?"));
    for (const auto& g : s.gpus) {
        std::wstring v = std::format(L"{} · {} · driver {} del {}", g.name, fmt::bytes(g.vram), g.driver_version, fmt::date_ymd(g.driver_date));
        if (g.link && g.link->current_width)
            v += std::format(L" · PCIe ora {} x{}, massimo {} x{}", pcie_gen_name(g.link->current_gen), g.link->current_width,
                             pcie_gen_name(g.link->max_gen), g.link->max_width);
        if (g.host_max_gen)
            v += L" · slot fino a " + pcie_gen_name(g.host_max_gen);
        if (g.rebar)
            v += std::wstring(L" · Resizable BAR ") + (*g.rebar ? L"attivo" : L"spento") + L" (" + g.rebar_source + L")";
        row(L"Scheda video", v);
    }
    for (const auto& d : s.disks) {
        std::wstring v = std::format(L"{} · {} {} · {} · {} · salute {}", d.model, d.bus, d.media, fmt::bytes(d.size), d.partition_style, d.health);
        if (const auto l = link_text(d.link); !l.empty())
            v += L" · " + l;
        for (const auto& letter : d.letters)
            v += L" · " + letter;
        if (d.reliability == ReadState::Ok) {
            if (d.wear)
                v += std::format(L" · usura {}%", *d.wear);
            if (d.power_on_hours)
                v += L" · " + fmt::number(*d.power_on_hours) + L" ore";
            v += std::format(L" · errori lettura {} scrittura {}", d.read_errors.value_or(0), d.write_errors.value_or(0));
        } else {
            v += std::wstring(L" · usura ed errori: ") + state_text(d.reliability);
        }
        row(std::format(L"Disco {}", d.number), v);
    }
    for (const auto& d : s.displays)
        row(L"Monitor",
            std::format(L"{} · {} × {} a {} Hz (massimo {} Hz, EDID {} Hz) · nativa {} × {} · {} · HDR {}", d.name, d.width, d.height,
                        fmt::decimal(d.refresh_hz, 2), d.max_refresh_hz, d.edid_max_hz, d.native_width, d.native_height, d.connection,
                        !d.hdr_supported ? L"non supportato" : (d.hdr_enabled ? L"attivo" : L"spento")));
    for (const auto& n : s.nets) {
        std::wstring v = n.description + (n.wifi ? L" (Wi-Fi)" : L" (Ethernet)");
        v += n.connected ? L" · collegata a " + fmt::bits_per_second(n.link_bps) : L" · non collegata";
        if (n.max_bps)
            v += L" · massimo " + fmt::bits_per_second(n.max_bps);
        if (!n.wifi_standard.empty())
            v += L" · " + n.wifi_standard + L" " + n.wifi_band;
        row(L"Rete", v);
    }
    row(L"Windows", s.windows.version.to_string());
    row(L"Nome del PC", s.windows.computer_name);
    o += L"\n";
}

void md_checks(std::wstring& o, const std::vector<CheckGroup>& groups, const wchar_t* heading_prefix)
{
    for (const auto& g : groups) {
        o += heading_prefix + g.title + L"\n\n";
        for (const auto& i : g.items) {
            o += L"- **[" + status_tag(i.status) + L"] " + i.title + L"**: " + i.current;
            if (!i.expected.empty())
                o += L" (atteso: " + i.expected + L")";
            o += L"\n";
            if (!i.explanation.empty())
                o += L"  - " + i.explanation + L"\n";
            if (!i.action.empty())
                o += L"  - Cosa fare: " + i.action + L"\n";
            if (!i.source.empty())
                o += L"  - Fonte: " + i.source + L"\n";
        }
        o += L"\n";
    }
}

void md_health(std::wstring& o, const Analysis& a)
{
    const auto& s = a.snapshot;
    int attention = 0, warnings = 0;
    for (const auto& g : a.health) {
        if (g.status == Status::Attention)
            ++attention;
        if (g.status == Status::Warning)
            ++warnings;
    }
    o += L"## Salute\n\n### Errori degli ultimi 30 giorni\n\n";
    if (s.events_state != ReadState::Ok)
        o += std::wstring(L"Registro eventi: ") + state_text(s.events_state) + L".\n\n";
    o += std::format(L"{} gruppi, {} da guardare, avvisi: {}. Eventi letti: {} (critici, errori e avvisi di System e Application).\n\n",
                     a.health.size(), attention, warnings, s.events.size());
    for (const auto& g : a.health) {
        o += std::format(L"#### {} — {} · {} volte · l'ultima {}\n\n", g.title, g.verdict, g.count, fmt::when_utc_ticks(g.last));
        std::wstring timeline;
        for (int n : g.per_day)
            timeline += n == 0 ? L"." : (n < 10 ? std::to_wstring(n) : L"+");
        o += L"- Timeline (30 giorni, oggi a destra): `" + timeline + L"`\n";
        o += L"- Cosa significa: " + g.meaning + L"\n";
        o += L"- Cosa fare: " + g.action + L"\n";
        if (!g.details.empty()) {
            o += L"- Dettagli:";
            for (const auto& d : g.details)
                o += L" " + d + L";";
            o += L"\n";
        }
        o += L"- Eventi recenti:\n";
        for (size_t i = 0; i < g.samples.size() && i < kReportSamples; ++i) {
            const RawEvent& e = g.samples[i];
            o += std::format(L"  - {} · {} · {} {} · {}", fmt::timestamp_utc_ticks(e.time), e.channel, e.provider, e.id, level_name(e.level));
            std::wstring data;
            for (const auto& [k, v] : e.data)
                if (!v.empty())
                    data += (data.empty() ? L"" : L", ") + (k.empty() ? v : k + L"=" + v);
            if (!data.empty())
                o += L" · dati: " + one_line(data, 200);
            if (!e.message.empty())
                o += L" · «" + one_line(e.message, kMessageMax) + L"»";
            o += L"\n";
        }
        o += L"\n";
    }
    o += L"### Dischi\n\n";
    md_checks(o, a.disk_health, L"#### ");
    o += L"### Sicurezza e aggiornamenti\n\n";
    md_checks(o, a.security, L"#### ");
}

void md_space(std::wstring& o, const SystemSnapshot& s)
{
    o += L"## Spazio\n\n| Volume | Dimensione | Libero | File personali | Windows e programmi | Dati dei programmi | Riservato a Windows | Altre cartelle | Non leggibili |\n|---|---|---|---|---|---|---|---|---|\n";
    for (const auto& v : s.volumes) {
        const auto& b = v.space;
        std::wstring name = v.letter + (v.label.empty() ? L"" : L" " + v.label) + (v.system ? L" (Windows)" : L"");
        if (!b.scanned) {
            o += std::format(L"| {} | {} | {} | non misurato | | | | | |\n", cell(name), fmt::bytes(v.size), fmt::bytes(v.free));
            continue;
        }
        o += std::format(L"| {} | {} | {} | {} | {} | {} | {} | {} | {} |\n", cell(name), fmt::bytes(v.size), fmt::bytes(v.free),
                         fmt::bytes(b.personal), fmt::bytes(b.windows_programs), fmt::bytes(b.program_data), fmt::bytes(b.reserved),
                         fmt::bytes(b.other), fmt::number(b.skipped_files));
    }
    o += L"\nLo spazio che si può togliere è nella sezione «pulizia».\n\n";
}

void md_monitor(std::wstring& o, const ReportInput& in)
{
    if (!in.monitor_markdown) {
        o += L"## Monitor\n\nNon letto" + (in.monitor_error.empty() ? std::wstring() : L": " + in.monitor_error) + L".\n\n";
        return;
    }
    std::wstring text = to_wide(*in.monitor_markdown);
    if (text.rfind(L"# ", 0) == 0)
        text = L"#" + text;  // a section of the report
    o += text + L"\n";
}

void md_reference(std::wstring& o, const ReportInput& in)
{
    o += L"## Confronto col riferimento\n\n";
    if (!in.reference) {
        o += in.reference_error.empty() ? L"Nessun riferimento salvato (si salva da Sistema → «Salva come riferimento»).\n\n"
                                        : in.reference_error + L"\n\n";
        return;
    }
    const Reference& r = *in.reference;
    const ReferenceComparison c = compare_reference(r, in.analysis.snapshot, in.analysis.setup);
    o += L"Riferimento salvato " + fmt::when_utc_ticks(r.saved_at) + L" (versione " + r.app_version + L").\n\n";
    if (!c.same_pc) {
        o += L"**Il riferimento è di un altro PC** (" + r.board + L"): il confronto non ha senso.\n\n";
        return;
    }
    if (c.differences.empty()) {
        o += std::format(L"Tutto come previsto ({} valori confrontati).\n\n", c.compared);
        return;
    }
    o += L"| Gruppo | Voce | Prima | Ora |\n|---|---|---|---|\n";
    for (const auto& d : c.differences)
        o += L"| " + cell(d.group) + L" | " + cell(d.title) + L" | " + cell(d.before.empty() ? L"(non c'era)" : d.before) + L" | " +
             cell(d.after.empty() ? L"(non trovato)" : d.after) + L" |\n";
    o += L"\n";
}

// ------------------------------------------------------------------ json
json j_checks(const std::vector<CheckGroup>& groups)
{
    json arr = json::array();
    for (const auto& g : groups) {
        json items = json::array();
        for (const auto& i : g.items)
            items.push_back({ { "id", u8(i.id) },
                              { "title", u8(i.title) },
                              { "status", status_key(i.status) },
                              { "current", u8(i.current) },
                              { "expected", u8(i.expected) },
                              { "explanation", u8(i.explanation) },
                              { "action", u8(i.action) },
                              { "source", u8(i.source) } });
        arr.push_back({ { "id", u8(g.id) }, { "title", u8(g.title) }, { "items", std::move(items) } });
    }
    return arr;
}

json j_link(const std::optional<PcieLink>& l)
{
    if (!l)
        return nullptr;
    return { { "current_gen", l->current_gen }, { "current_width", l->current_width }, { "max_gen", l->max_gen }, { "max_width", l->max_width } };
}

template <class T>
json j_opt(const std::optional<T>& v)
{
    return v ? json(*v) : json(nullptr);
}

json j_hardware(const SystemSnapshot& s)
{
    json j;
    j["pc"] = { { "name", u8(pc_display_name(s)) },   { "manufacturer", u8(s.manufacturer) }, { "model", u8(s.model) },
                { "board", u8(s.board_manufacturer + L" " + s.board_model) }, { "laptop", s.laptop } };
    j["bios"] = { { "vendor", u8(s.firmware.bios_vendor) }, { "version", u8(s.firmware.bios_version) }, { "date", u8(s.firmware.bios_date) },
                  { "uefi", s.firmware.uefi }, { "secure_boot", j_opt(s.firmware.secure_boot) },
                  { "tpm", s.firmware.tpm_present ? json(u8(s.firmware.tpm_version)) : json(nullptr) } };
    j["cpu"] = { { "name", u8(s.cpu.name) }, { "cores", s.cpu.cores }, { "threads", s.cpu.threads }, { "base_mhz", s.cpu.base_mhz } };
    json mem = json::array();
    for (const auto& m : s.memory)
        mem.push_back({ { "slot", u8(m.slot) },         { "bank", u8(m.bank) },         { "manufacturer", u8(m.manufacturer) },
                        { "part_number", u8(m.part_number) }, { "capacity", m.capacity },  { "configured_mts", m.configured_mts },
                        { "smbios_mts", m.rated_mts },  { "part_number_mts", m.part_mts }, { "voltage_mv", m.voltage_mv } });
    j["ram"] = { { "total", s.ram_total }, { "modules", std::move(mem) } };
    json gpus = json::array();
    for (const auto& g : s.gpus)
        gpus.push_back({ { "name", u8(g.name) },        { "vram", g.vram },          { "driver_version", u8(g.driver_version) },
                         { "driver_date", u8(g.driver_date) }, { "pcie", j_link(g.link) }, { "slot_max_gen", g.host_max_gen },
                         { "resizable_bar", j_opt(g.rebar) } });
    j["gpus"] = std::move(gpus);
    json disks = json::array();
    for (const auto& d : s.disks) {
        json letters = json::array();
        for (const auto& l : d.letters)
            letters.push_back(u8(l));
        disks.push_back({ { "number", d.number },           { "model", u8(d.model) },        { "bus", u8(d.bus) },
                          { "media", u8(d.media) },         { "size", d.size },              { "health", u8(d.health) },
                          { "partition_style", u8(d.partition_style) }, { "letters", letters }, { "pcie", j_link(d.link) },
                          { "reliability", u8(state_text(d.reliability)) }, { "wear_percent", j_opt(d.wear) },
                          { "power_on_hours", j_opt(d.power_on_hours) }, { "read_errors", j_opt(d.read_errors) },
                          { "write_errors", j_opt(d.write_errors) } });
    }
    j["disks"] = std::move(disks);
    json displays = json::array();
    for (const auto& d : s.displays)
        displays.push_back({ { "name", u8(d.name) },       { "connection", u8(d.connection) }, { "width", d.width },
                             { "height", d.height },        { "refresh_hz", d.refresh_hz },     { "max_refresh_hz", d.max_refresh_hz },
                             { "edid_max_hz", d.edid_max_hz }, { "native_width", d.native_width }, { "native_height", d.native_height },
                             { "hdr_supported", d.hdr_supported }, { "hdr_enabled", d.hdr_enabled } });
    j["displays"] = std::move(displays);
    json nets = json::array();
    for (const auto& n : s.nets)
        nets.push_back({ { "description", u8(n.description) }, { "wifi", n.wifi }, { "connected", n.connected },
                         { "link_bps", n.link_bps }, { "max_bps", n.max_bps }, { "wifi_standard", u8(n.wifi_standard) },
                         { "wifi_band", u8(n.wifi_band) } });
    j["network"] = std::move(nets);
    json drivers = json::array();
    for (const auto& d : s.drivers)
        drivers.push_back({ { "category", u8(d.category) }, { "device", u8(d.device) }, { "provider", u8(d.provider) },
                            { "version", u8(d.version) }, { "date", u8(d.date) } });
    j["drivers"] = std::move(drivers);
    j["windows"] = { { "version", u8(s.windows.version.to_string()) }, { "build", s.windows.version.build },
                     { "revision", s.windows.version.revision }, { "computer_name", u8(s.windows.computer_name) } };
    return j;
}

json j_health(const Analysis& a)
{
    json groups = json::array();
    for (const auto& g : a.health) {
        json samples = json::array();
        for (size_t i = 0; i < g.samples.size() && i < kReportSamples; ++i) {
            const RawEvent& e = g.samples[i];
            json data = json::object();
            int unnamed = 0;
            for (const auto& [k, v] : e.data)
                data[k.empty() ? "data" + std::to_string(unnamed++) : u8(k)] = u8(v);
            samples.push_back({ { "time", u8(fmt::timestamp_utc_ticks(e.time)) }, { "channel", u8(e.channel) },
                                { "provider", u8(e.provider) }, { "id", e.id }, { "level", u8(level_name(e.level)) },
                                { "data", std::move(data) }, { "message", u8(one_line(e.message, kMessageMax)) } });
        }
        json details = json::array();
        for (const auto& d : g.details)
            details.push_back(u8(d));
        groups.push_back({ { "id", u8(g.id) },          { "title", u8(g.title) },          { "status", status_key(g.status) },
                           { "verdict", u8(g.verdict) }, { "count", g.count },             { "last", u8(fmt::timestamp_utc_ticks(g.last)) },
                           { "per_day", g.per_day },     { "meaning", u8(g.meaning) },      { "action", u8(g.action) },
                           { "details", std::move(details) }, { "recent_events", std::move(samples) } });
    }
    return { { "events_read", u8(state_text(a.snapshot.events_state)) },
             { "error_groups", std::move(groups) },
             { "disks", j_checks(a.disk_health) },
             { "security", j_checks(a.security) } };
}

const wchar_t* category_size(const CleanupCategory& c, std::wstring& buffer)
{
    if (c.kind == CleanupKind::ComponentStore)
        return L"si vede alla fine";
    if (!c.measured)
        return L"non calcolata";
    buffer = fmt::bytes(c.bytes);
    return buffer.c_str();
}

uint64_t default_bytes(const CleanupScan& scan)
{
    uint64_t total = 0;
    for (const auto& c : scan.categories)
        if (c.selected_by_default() && c.selectable())
            total += c.bytes;
    return total;
}

void md_cleanup(std::wstring& o, const ReportInput& in)
{
    o += L"## Pulizia\n\n";
    if (!in.cleanup) {
        o += L"Non calcolata.\n\n";
        return;
    }
    const CleanupScan& scan = *in.cleanup;
    o += std::format(L"Si possono liberare {} ({} con le sole voci scelte di default). Cestino: {} elementi, {}.\n\n",
                     fmt::bytes(scan.total_bytes()), fmt::bytes(default_bytes(scan)), fmt::number(scan.recycle_bin.items),
                     fmt::bytes(scan.recycle_bin.bytes));
    if (!in.settings_error.empty())
        o += L"**Impostazioni illeggibili, pulizia bloccata:** " + in.settings_error + L"\n\n";
    if (in.excluded_paths.empty()) {
        o += L"Percorsi esclusi: nessuno.\n\n";
    } else {
        o += L"Percorsi esclusi:\n\n";
        for (const auto& p : in.excluded_paths)
            o += L"- " + p.wstring() + L"\n";
        o += L"\n";
    }
    o += L"| Voce | Dimensione | Di default | Volume | Dove | Note |\n|---|---|---|---|---|---|\n";
    for (const auto& c : scan.categories) {
        std::wstring buffer, where, notes = c.note;
        for (const auto& l : c.locations())
            where += (where.empty() ? L"" : L"; ") + l;
        if (!c.blocked.empty())
            notes = c.blocked + (notes.empty() ? L"" : L" · " + notes);
        o += L"| " + cell(c.title) + L" | " + category_size(c, buffer) + L" | " + (c.review ? L"da rivedere" : L"scelta") + L" | " +
             c.volume + L" | " + cell(where) + L" | " + cell(notes) + L" |\n";
    }
    o += L"\n";
}

void md_catalog(std::wstring& o, const ReportInput& in)
{
    o += L"## Catalogo delle impostazioni\n\n";
    if (!in.catalog) {
        o += (in.catalog_error.empty() ? std::wstring(L"Non letto.") : L"Non letto: " + in.catalog_error) + L"\n\n";
        return;
    }
    int active = 0, to_fix = 0;
    for (const auto& r : *in.catalog) {
        active += r.active ? 1 : 0;
        to_fix += r.suggested && r.readable && !r.active ? 1 : 0;
    }
    o += std::format(L"{} voci · già attive: {} · consigliate da applicare: {}. Si cambiano solo dall'app, con anteprima e conferma.\n\n",
                     in.catalog->size(), active, to_fix);
    o += L"| Gruppo | Voce | Id | Stato | Tipo | Impatto |\n|---|---|---|---|---|---|\n";
    for (const auto& r : *in.catalog) {
        const std::wstring state = !r.readable ? L"non letta: " + r.error : r.active ? L"attiva" : r.partial ? L"in parte" : L"non attiva";
        o += L"| " + cell(r.group) + L" | " + cell(r.title) + L" | " + r.id + L" | " + cell(state) + L" | " +
             (r.advanced ? L"zona pericolosa" : r.suggested ? L"consigliata" : L"a scelta") + std::format(L" | {}/3 |\n", r.impact);
    }
    o += L"\n";
}

void md_startup(std::wstring& o, const ReportInput& in)
{
    o += L"## Programmi all'avvio\n\n";
    if (!in.startup) {
        o += L"Non letti.\n\n";
        return;
    }
    int on = 0;
    for (const auto& e : *in.startup)
        on += e.enabled ? 1 : 0;
    o += std::format(L"{} voci · partono all'avvio: {}. Si cambiano solo dall'app (Debloat → Avvio), con anteprima e conferma.\n\n",
                     in.startup->size(), on);
    if (in.startup->empty())
        return;
    o += L"| Programma | Editore | Dove | Stato | Comando |\n|---|---|---|---|---|\n";
    for (const auto& e : *in.startup) {
        std::wstring state = e.enabled ? L"parte" : L"non parte";
        if (e.policy)
            state += L" (criterio)";
        if (e.windows_component)
            state += L" · componente di Windows";
        o += L"| " + cell(e.display_name()) + L" | " + cell(e.publisher) + L" | " + cell(tweaks::startup_source_text(e.source)) + L" | " +
             cell(state) + L" | " + cell(e.command) + L" |\n";
    }
    o += L"\n";
}

void md_programs(std::wstring& o, const ReportInput& in)
{
    o += L"## Programmi installati\n\n";
    if (!in.programs) {
        o += L"Non letti.\n\n";
        return;
    }
    if (!in.programs_error.empty())
        o += L"Attenzione: " + in.programs_error + L"\n\n";
    uint64_t total = 0;
    int store = 0;
    for (const auto& p : *in.programs) {
        total += p.size_known ? p.size : 0;
        store += p.kind == ProgramKind::Store ? 1 : 0;
    }
    o += std::format(L"{} programmi (di cui {} app dello Store) · occupano almeno {}. Si disinstallano solo dall'app, con conferma.\n\n",
                     in.programs->size(), store, fmt::bytes(total));
    o += L"| Programma | Editore | Versione | Installato | Dimensione | Tipo | Si toglie | Id |\n|---|---|---|---|---|---|---|---|\n";
    for (const auto& p : *in.programs) {
        const std::wstring kind = p.kind == ProgramKind::Store ? (p.store_app ? L"App dello Store" : L"Pacchetto") : L"Programma";
        const std::wstring can = p.can_uninstall ? (p.warning.empty() ? L"sì" : L"sì, con avviso") : L"no";
        o += L"| " + cell(p.name) + L" | " + cell(p.publisher) + L" | " + cell(p.version) + L" | " + cell(p.install_date) + L" | " +
             (p.size_known ? fmt::bytes(p.size) : L"") + L" | " + kind + L" | " + can + L" | " + cell(p.id) + L" |\n";
    }
    o += L"\n";
}

json j_programs(const ReportInput& in)
{
    json items = json::array();
    if (in.programs)
        for (const auto& p : *in.programs)
            items.push_back({ { "id", u8(p.id) },
                              { "name", u8(p.name) },
                              { "publisher", u8(p.publisher) },
                              { "version", u8(p.version) },
                              { "installed", u8(p.install_date) },
                              { "size", p.size_known ? json(p.size) : json(nullptr) },
                              { "store", p.kind == ProgramKind::Store },
                              { "store_app", p.store_app },
                              { "can_uninstall", p.can_uninstall },
                              { "warning", u8(p.warning) },
                              { "location", u8(p.location) } });
    return { { "read", in.programs.has_value() }, { "error", u8(in.programs_error) }, { "items", std::move(items) } };
}

json j_catalog(const ReportInput& in)
{
    json items = json::array();
    if (in.catalog)
        for (const auto& r : *in.catalog)
            items.push_back({ { "id", u8(r.id) },           { "group", u8(r.group) },   { "title", u8(r.title) },
                              { "suggested", r.suggested }, { "advanced", r.advanced }, { "readable", r.readable },
                              { "active", r.active },       { "partial", r.partial },   { "error", u8(r.error) },
                              { "impact", r.impact } });
    return { { "read", in.catalog.has_value() }, { "error", u8(in.catalog_error) }, { "items", std::move(items) } };
}

json j_startup(const ReportInput& in)
{
    json items = json::array();
    if (in.startup)
        for (const auto& e : *in.startup)
            items.push_back({ { "id", u8(e.id) },
                              { "name", u8(e.display_name()) },
                              { "publisher", u8(e.publisher) },
                              { "where", u8(tweaks::startup_source_text(e.source)) },
                              { "enabled", e.enabled },
                              { "policy", e.policy },
                              { "windows_component", e.windows_component },
                              { "command", u8(e.command) } });
    return { { "read", in.startup.has_value() }, { "items", std::move(items) } };
}

json j_cleanup(const ReportInput& in)
{
    if (!in.cleanup)
        return nullptr;
    const CleanupScan& scan = *in.cleanup;
    json cats = json::array();
    for (const auto& c : scan.categories) {
        json where = json::array();
        for (const auto& l : c.locations())
            where.push_back(u8(l));
        cats.push_back({ { "id", u8(c.id) },
                         { "title", u8(c.title) },
                         { "measured", c.measured },
                         { "bytes", c.bytes },
                         { "files", c.files },
                         { "selected_by_default", c.selected_by_default() },
                         { "review", c.review },
                         { "selectable", c.selectable() },
                         { "volume", u8(c.volume) },
                         { "blocked", u8(c.blocked) },
                         { "note", u8(c.note) },
                         { "locations", std::move(where) } });
    }
    json excluded = json::array();
    for (const auto& p : in.excluded_paths)
        excluded.push_back(u8(p.wstring()));
    return { { "total_bytes", scan.total_bytes() },
             { "default_bytes", default_bytes(scan) },
             { "recycle_bin", { { "items", scan.recycle_bin.items }, { "bytes", scan.recycle_bin.bytes } } },
             { "excluded_paths", std::move(excluded) },
             { "settings_error", u8(in.settings_error) },
             { "categories", std::move(cats) } };
}

json j_space(const SystemSnapshot& s)
{
    json arr = json::array();
    for (const auto& v : s.volumes) {
        const auto& b = v.space;
        json space = b.scanned ? json{ { "personal", b.personal },       { "windows_programs", b.windows_programs },
                                       { "program_data", b.program_data }, { "reserved", b.reserved },
                                       { "other", b.other },             { "unreadable_entries", b.skipped_files } }
                               : json(nullptr);
        arr.push_back({ { "letter", u8(v.letter) }, { "label", u8(v.label) }, { "file_system", u8(v.fs) }, { "size", v.size },
                        { "free", v.free }, { "disk_number", v.disk_number }, { "windows", v.system }, { "breakdown", std::move(space) } });
    }
    return arr;
}

json j_reference(const ReportInput& in)
{
    if (!in.reference)
        return { { "saved", false }, { "error", u8(in.reference_error) } };
    const ReferenceComparison c = compare_reference(*in.reference, in.analysis.snapshot, in.analysis.setup);
    json diffs = json::array();
    for (const auto& d : c.differences)
        diffs.push_back({ { "group", u8(d.group) }, { "title", u8(d.title) }, { "before", u8(d.before) }, { "after", u8(d.after) } });
    return { { "saved", true },
             { "saved_at", u8(fmt::timestamp_utc_ticks(in.reference->saved_at)) },
             { "same_pc", c.same_pc },
             { "compared", c.compared },
             { "all_as_expected", c.same_pc && c.differences.empty() },
             { "differences", std::move(diffs) } };
}

} // namespace

Analysis analyze(SystemSnapshot snapshot, const std::map<std::wstring, int64_t>& resolved_until)
{
    Analysis a;
    a.snapshot = std::move(snapshot);
    a.health = classify_events(a.snapshot.events, health_context(a.snapshot, resolved_until));
    a.setup = setup_checks(a.snapshot);
    a.disk_health = disk_health_checks(a.snapshot);
    a.security = security_checks(a.snapshot);
    return a;
}

bool is_report_section(const std::wstring& name)
{
    for (const wchar_t* s : kReportSections)
        if (name == s)
            return true;
    return false;
}

std::wstring report_sections_list()
{
    std::wstring out;
    for (const wchar_t* s : kReportSections)
        out += (out.empty() ? L"" : L", ") + std::wstring(s);
    return out;
}

std::string report_markdown(const ReportInput& in, const std::wstring& section)
{
    const Analysis& a = in.analysis;
    const SystemSnapshot& s = a.snapshot;
    std::wstring o;
    o += L"# Rapporto di MegaDebloater\n\n";
    o += L"- Versione dell'app: " + s.app_version + L"\n";
    o += L"- Letto: " + fmt::timestamp_utc_ticks(s.taken_at) + L" (ora locale)\n";
    o += std::wstring(L"- Diritti: ") + (s.elevated ? L"amministratore" : L"utente normale: i dati che richiedono l'amministratore sono marcati «non letto: serve amministratore»") + L"\n";
    o += L"- Modalità: sola lettura, niente è stato modificato\n";
    if (!section.empty())
        o += L"- Sezione: " + section + L"\n";
    o += L"\n";

    if (wants(section, L"hardware")) {
        md_hardware(o, s);
        o += L"### Driver\n\n| Tipo | Dispositivo | Versione | Data | Produttore |\n|---|---|---|---|---|\n";
        for (const auto& d : s.drivers)
            o += L"| " + cell(d.category) + L" | " + cell(d.device) + L" | " + d.version + L" | " + d.date + L" | " + cell(d.provider) + L" |\n";
        o += L"\n";
    }
    if (wants(section, L"salute"))
        md_health(o, a);
    if (wants(section, L"sistema")) {
        const CheckCounts c = count_checks(a.setup);
        o += std::format(L"## Sistema: controllo del PC\n\nda sistemare: {} · avvisi: {} · a posto: {} · informative: {} · non lette: {} · totale: {}.\n\n",
                         c.attention, c.warning, c.ok, c.info, c.unknown, c.total());
        md_checks(o, a.setup, L"### ");
    }
    if (wants(section, L"catalogo"))
        md_catalog(o, in);
    if (wants(section, L"avvio"))
        md_startup(o, in);
    if (wants(section, L"programmi"))
        md_programs(o, in);
    if (wants(section, L"spazio"))
        md_space(o, s);
    if (wants(section, L"pulizia"))
        md_cleanup(o, in);
    if (wants(section, L"riferimento"))
        md_reference(o, in);
    if (wants(section, L"monitor"))
        md_monitor(o, in);
    if (section.empty()) {
        if (!s.notes.empty()) {
            o += L"## Note di lettura\n\n";
            for (const auto& n : s.notes)
                o += L"- " + n + L"\n";
            o += L"\n";
        }
    }
    return to_utf8(o);
}

std::string report_json(const ReportInput& in, const std::wstring& section)
{
    const Analysis& a = in.analysis;
    const SystemSnapshot& s = a.snapshot;
    json j;
    j["app"] = "MegaDebloater";
    j["app_version"] = u8(s.app_version);
    j["taken_at"] = u8(fmt::timestamp_utc_ticks(s.taken_at));
    j["elevated"] = s.elevated;
    j["read_only"] = true;
    if (!section.empty())
        j["section"] = u8(section);
    if (wants(section, L"hardware"))
        j["hardware"] = j_hardware(s);
    if (wants(section, L"salute"))
        j["health"] = j_health(a);
    if (wants(section, L"sistema")) {
        const CheckCounts c = count_checks(a.setup);
        j["setup"] = { { "attention", c.attention }, { "warning", c.warning }, { "ok", c.ok }, { "info", c.info }, { "unknown", c.unknown },
                       { "groups", j_checks(a.setup) } };
    }
    if (wants(section, L"catalogo"))
        j["catalog"] = j_catalog(in);
    if (wants(section, L"avvio"))
        j["startup"] = j_startup(in);
    if (wants(section, L"programmi"))
        j["programs"] = j_programs(in);
    if (wants(section, L"spazio"))
        j["space"] = j_space(s);
    if (wants(section, L"pulizia"))
        j["cleanup"] = j_cleanup(in);
    if (wants(section, L"riferimento"))
        j["reference"] = j_reference(in);
    if (wants(section, L"monitor")) {
        if (in.monitor_json)
            j["monitor"] = json::parse(*in.monitor_json, nullptr, false);
        else
            j["monitor"] = { { "error", u8(in.monitor_error) } };
    }
    if (section.empty()) {
        json notes = json::array();
        for (const auto& n : s.notes)
            notes.push_back(u8(n));
        j["notes"] = std::move(notes);
    }
    json timings = json::object();
    for (const auto& [step, ms] : s.timings_ms)
        timings[u8(step)] = ms;
    j["timings_ms"] = std::move(timings);
    return j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

} // namespace md
