#include "core/cleanup.h"

#include "core/format.h"
#include "core/log.h"
#include "platform/process.h"
#include "platform/services.h"
#include "platform/strings.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <map>
#include <sstream>
#include <tuple>

#pragma comment(lib, "shell32.lib")

namespace md {
namespace {

constexpr int64_t kDay = 24 * 3600;
constexpr unsigned long kQueryTimeout = 60'000;          // dry runs and "where is your cache"
constexpr unsigned long kToolTimeout = 30 * 60'000;      // conda, pip, npm, PowerShell
constexpr unsigned long kDismTimeout = 3 * 60 * 60'000;  // DISM can take very long: never killed early
constexpr unsigned long kServiceTimeout = 60'000;
constexpr const wchar_t* kWindowsUpdateService = L"wuauserv";

namespace fs = std::filesystem;

bool is_dir(const fs::path& p)
{
    std::error_code ec;
    return fs::symlink_status(p, ec).type() == fs::file_type::directory; // junctions are not directories here
}

bool is_file(const fs::path& p)
{
    std::error_code ec;
    return fs::symlink_status(p, ec).type() == fs::file_type::regular;
}

fs::path system_program(const wchar_t* relative)
{
    wchar_t dir[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return {};
    return fs::path(dir) / relative;
}

std::wstring first_line(const std::string& output)
{
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t'))
            ++start;
        if (start < line.size())
            return to_wide(line.substr(start));
    }
    return {};
}

// Last lines of a tool's output, for the message when it fails.
std::wstring output_tail(const std::string& output)
{
    std::wstring w = to_wide(output);
    std::replace(w.begin(), w.end(), L'\r', L' ');
    std::replace(w.begin(), w.end(), L'\n', L' ');
    while (!w.empty() && w.back() == L' ')
        w.pop_back();
    constexpr size_t kMax = 240;
    if (w.size() > kMax)
        w = L"…" + w.substr(w.size() - kMax);
    return w;
}

CleanupCategory make(const wchar_t* id, const wchar_t* title, const wchar_t* description, CleanupKind kind, bool review)
{
    CleanupCategory c;
    c.id = id;
    c.title = title;
    c.description = description;
    c.kind = kind;
    c.review = review;
    return c;
}

void add_if_dir(CleanupCategory& c, const fs::path& p, TargetKind kind, int64_t min_age = 0)
{
    if (is_dir(p))
        c.targets.push_back({ p, kind, {}, min_age });
}

struct Browser {
    const wchar_t* id;
    const wchar_t* name;
    const wchar_t* exe;
    std::vector<fs::path> roots;  // Chromium "User Data" folders (or Opera's profile folders)
};

fs::path find_conda_root(const CleanupPaths& p)
{
    auto valid = [](const fs::path& root) { return is_file(root / L"python.exe") && is_dir(root / L"conda-meta"); };
    wchar_t buffer[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"CONDA_EXE", buffer, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        const fs::path root = fs::path(buffer).parent_path().parent_path(); // <root>\Scripts\conda.exe
        if (valid(root))
            return root;
    }
    for (const fs::path& base : { p.user_profile, p.local_appdata, p.program_data, p.system_drive })
        for (const wchar_t* name : { L"miniforge3", L"mambaforge", L"miniconda3", L"anaconda3" })
            if (!base.empty() && valid(base / name))
                return base / name;
    return {};
}

ProcessResult run_tool(const CleanupCategory& c, const std::wstring& command, unsigned long timeout_ms)
{
    if (c.kind == CleanupKind::Npm) {
        // npm is a batch file: through cmd.exe, with the outer quotes removed by /s.
        return run_hidden(system_program(L"cmd.exe"), L"/d /s /c \"\"" + c.tool.wstring() + L"\" " + command +
                              L" --no-update-notifier --logs-max=0\"", // never online, no log files
                          timeout_ms);
    }
    return run_hidden(c.tool, c.tool_args.empty() ? command : c.tool_args + L" " + command, timeout_ms);
}

void add_tools(std::vector<CleanupCategory>& out, const CleanupPaths& p)
{
    // conda
    const fs::path conda = find_conda_root(p);
    if (!conda.empty()) {
        CleanupCategory c = make(L"conda", L"Cache di conda",
                                 L"Pacchetti scaricati e non più usati da nessun ambiente, con «conda clean --all». "
                                 L"Gli ambienti restano come sono; se un pacchetto serve di nuovo, conda lo riscarica.",
                                 CleanupKind::Conda, true);
        c.tool = conda / L"python.exe";
        c.tool_args = L"-I -B -X utf8 -m conda"; // -B: no .pyc written, even by the read-only queries
        c.tool_cache = conda / L"pkgs";
        out.push_back(std::move(c));
    }

    // pip: the Python of conda if there is one, otherwise the first python.exe on the PATH
    // (not the Microsoft Store shortcut in WindowsApps, which opens the Store).
    fs::path python = conda.empty() ? fs::path() : conda / L"python.exe";
    if (python.empty()) {
        const fs::path found = find_program(L"python.exe");
        if (!found.empty() && found.wstring().find(L"\\WindowsApps\\") == std::wstring::npos)
            python = found;
    }
    if (!python.empty()) {
        CleanupCategory c = make(L"pip", L"Cache di pip",
                                 L"Pacchetti Python scaricati da pip, con «pip cache purge». Se servono di nuovo, pip li riscarica.",
                                 CleanupKind::Pip, true);
        c.tool = python;
        c.tool_args = L"-I -B -X utf8 -m pip --disable-pip-version-check --no-input"; // never online
        const ProcessResult r = run_tool(c, L"cache dir", kQueryTimeout);
        const fs::path dir = first_line(r.output);
        if (r.started && !r.timed_out && r.exit_code == 0 && dir.is_absolute()) {
            c.tool_cache = dir;
            out.push_back(std::move(c));
        }
    }

    // npm
    const fs::path npm = find_program(L"npm.cmd");
    if (!npm.empty()) {
        CleanupCategory c = make(L"npm", L"Cache di npm",
                                 L"Pacchetti Node.js scaricati da npm, con «npm cache clean --force». Se servono di nuovo, npm li riscarica.",
                                 CleanupKind::Npm, true);
        c.tool = npm;
        const ProcessResult r = run_tool(c, L"config get cache", kQueryTimeout);
        const fs::path dir = first_line(r.output);
        if (r.started && !r.timed_out && r.exit_code == 0 && dir.is_absolute()) {
            c.tool_cache = dir / L"_cacache";
            out.push_back(std::move(c));
        }
    }
}

std::optional<uint64_t> conda_size(const CleanupCategory& c)
{
    const ProcessResult r = run_tool(c, L"clean --all --dry-run --json", kQueryTimeout);
    if (!r.started || r.timed_out || r.exit_code != 0)
        return std::nullopt;
    return parse_conda_dry_run(r.output);
}

// Size of what a tool cleans: its cache folder, or conda's own dry run.
std::optional<uint64_t> tool_size(const CleanupCategory& c, const std::vector<fs::path>& excluded)
{
    if (c.kind == CleanupKind::Conda)
        return conda_size(c);
    DeleteContext ctx;
    ctx.excluded = excluded;
    const DeleteStats s = measure_target({ c.tool_cache, TargetKind::Contents }, ctx);
    if (!s.refused.empty() || (s.bytes == 0 && s.denied > 0))
        return std::nullopt;
    return s.bytes;
}

// The tools clean their whole cache: an excluded path that overlaps it blocks the category.
std::wstring exclusion_conflict(const CleanupCategory& c, const std::vector<fs::path>& excluded)
{
    if (c.tool_cache.empty())
        return {};
    for (const auto& e : excluded)
        if (path_within(c.tool_cache, e) || path_within(e, c.tool_cache))
            return L"Esclusa nelle Impostazioni (" + e.wstring() + L")";
    return {};
}

std::wstring processes_running(const CleanupCategory& c)
{
    if (c.processes.empty() || running_processes(c.processes).empty())
        return {};
    return c.program_name + L" è aperto: chiudilo (anche dall'area di notifica) per pulirne la cache.";
}

std::wstring plural(uint64_t n, const wchar_t* one, const wchar_t* many)
{
    return fmt::number(n) + L" " + (n == 1 ? one : many);
}

} // namespace

std::vector<std::wstring> CleanupCategory::locations() const
{
    std::vector<std::wstring> out;
    for (const auto& t : targets)
        out.push_back(t.kind == TargetKind::Matching ? (t.path / t.pattern).wstring() : t.path.wstring());
    if (!tool_cache.empty())
        out.push_back(tool_cache.wstring());
    return out;
}

uint64_t CleanupScan::total_bytes() const
{
    uint64_t total = 0;
    for (const auto& c : categories)
        total += c.bytes;
    return total;
}

uint64_t CleanupScan::removable_on(const std::wstring& volume) const
{
    uint64_t total = 0;
    for (const auto& c : categories)
        if (CompareStringOrdinal(c.volume.c_str(), -1, volume.c_str(), -1, TRUE) == CSTR_EQUAL)
            total += c.bytes;
    for (const auto& [v, bytes] : recycle_bin.per_volume)
        if (CompareStringOrdinal(v.c_str(), -1, volume.c_str(), -1, TRUE) == CSTR_EQUAL)
            total += bytes;
    return total;
}

int CleanupScan::removable_count() const
{
    int n = recycle_bin.bytes > 0 ? 1 : 0;
    for (const auto& c : categories)
        if (c.bytes > 0)
            ++n;
    return n;
}

const CleanupCategory* CleanupScan::find(const std::wstring& id) const
{
    for (const auto& c : categories)
        if (c.id == id)
            return &c;
    return nullptr;
}

CleanupPaths CleanupPaths::from_system()
{
    auto known = [](REFKNOWNFOLDERID id) {
        PWSTR raw = nullptr;
        fs::path out;
        if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw)) && raw)
            out = raw;
        CoTaskMemFree(raw);
        return out;
    };
    CleanupPaths p;
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    if (n > 0 && n <= MAX_PATH) {
        std::wstring t = temp;
        while (t.size() > 3 && t.back() == L'\\')
            t.pop_back();
        p.user_temp = t;
    }
    p.windows = known(FOLDERID_Windows);
    if (p.windows.has_root_name())
        p.system_drive = p.windows.root_name().wstring() + L"\\";
    p.local_appdata = known(FOLDERID_LocalAppData);
    p.roaming_appdata = known(FOLDERID_RoamingAppData);
    p.local_low = known(FOLDERID_LocalAppDataLow);
    p.user_profile = known(FOLDERID_Profile);
    p.program_data = known(FOLDERID_ProgramData);
    return p;
}

std::vector<CleanupCategory> discover_categories(const CleanupPaths& p, bool find_tools)
{
    std::vector<CleanupCategory> out;

    {
        CleanupCategory c = make(L"temp", L"File temporanei",
                                 L"File lasciati da programmi e installazioni nella cartella temporanea del tuo account e in "
                                 L"quella di Windows. Si tolgono solo quelli più vecchi di un giorno; quelli in uso restano.",
                                 CleanupKind::Files, false);
        if (!p.user_temp.empty())
            add_if_dir(c, p.user_temp, TargetKind::Contents, kDay);
        if (!p.windows.empty())
            add_if_dir(c, p.windows / L"Temp", TargetKind::Contents, kDay);
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }
    if (!p.windows.empty()) {
        CleanupCategory c = make(L"wu-cache", L"Cache di Windows Update",
                                 L"Aggiornamenti già scaricati. Il servizio Windows Update viene fermato per il tempo della "
                                 L"pulizia e poi riavviato, se era attivo; se gli manca qualcosa, lo riscarica.",
                                 CleanupKind::WindowsUpdate, false);
        add_if_dir(c, p.windows / L"SoftwareDistribution" / L"Download", TargetKind::Contents);
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }
    if (!p.windows.empty() && find_tools) {
        CleanupCategory c = make(L"delivery-optimization", L"Cache di Ottimizzazione recapito",
                                 L"Copie di aggiornamenti e app che Windows tiene per passarle ad altri PC. Si toglie con il "
                                 L"comando di Windows «Delete-DeliveryOptimizationCache».",
                                 CleanupKind::DeliveryOptimization, false);
        c.tool = system_program(L"WindowsPowerShell\\v1.0\\powershell.exe");
        c.tool_args = L"-NoProfile -NonInteractive -Command";
        c.tool_cache = p.windows / L"ServiceProfiles" / L"NetworkService" / L"AppData" / L"Local" / L"Microsoft" / L"Windows" /
                       L"DeliveryOptimization" / L"Cache";
        if (is_file(c.tool))
            out.push_back(std::move(c));
    }
    if (!p.local_appdata.empty()) {
        CleanupCategory c = make(L"thumbnails", L"Miniature",
                                 L"Le anteprime delle immagini e dei video in Esplora file. Si ricreano da sole quando apri le "
                                 L"cartelle. Quelle che Esplora file sta usando restano.",
                                 CleanupKind::Files, false);
        const fs::path explorer = p.local_appdata / L"Microsoft" / L"Windows" / L"Explorer";
        if (is_dir(explorer))
            c.targets.push_back({ explorer, TargetKind::Matching, L"thumbcache_*.db" });
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }
    {
        CleanupCategory c = make(L"crash-dumps", L"Dump di arresti anomali",
                                 L"Copie della memoria salvate quando Windows o un programma si blocca. Servono a capire le "
                                 L"schermate blu: tienili se stai indagando un problema.",
                                 CleanupKind::Files, true);
        if (!p.windows.empty()) {
            add_if_dir(c, p.windows / L"Minidump", TargetKind::Contents);
            if (is_file(p.windows / L"MEMORY.DMP"))
                c.targets.push_back({ p.windows / L"MEMORY.DMP", TargetKind::File });
            add_if_dir(c, p.windows / L"LiveKernelReports", TargetKind::Contents);
        }
        if (!p.local_appdata.empty())
            add_if_dir(c, p.local_appdata / L"CrashDumps", TargetKind::Contents);
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }
    if (!p.system_drive.empty()) {
        CleanupCategory c = make(L"driver-leftovers", L"Resti degli installer dei driver",
                                 L"Le cartelle dove gli installer di AMD, NVIDIA e Intel estraggono i file. Dopo l'installazione "
                                 L"non servono più: i driver installati restano.",
                                 CleanupKind::Files, false);
        for (const wchar_t* name : { L"AMD", L"NVIDIA", L"Intel" })
            add_if_dir(c, p.system_drive / name, TargetKind::Folder);
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }
    {
        CleanupCategory c = make(L"shader-cache", L"Cache degli shader",
                                 L"Shader dei giochi già preparati da DirectX e dai driver della scheda video. Si ricreano da soli: "
                                 L"la prima volta i giochi possono scattare un po'.",
                                 CleanupKind::Files, true);
        if (!p.local_appdata.empty()) {
            add_if_dir(c, p.local_appdata / L"D3DSCache", TargetKind::Contents);
            add_if_dir(c, p.local_appdata / L"NVIDIA" / L"DXCache", TargetKind::Contents);
            add_if_dir(c, p.local_appdata / L"NVIDIA" / L"GLCache", TargetKind::Contents);
            add_if_dir(c, p.local_appdata / L"AMD" / L"DxCache", TargetKind::Contents);
            add_if_dir(c, p.local_appdata / L"AMD" / L"DxcCache", TargetKind::Contents);
            add_if_dir(c, p.local_appdata / L"AMD" / L"VkCache", TargetKind::Contents);
            add_if_dir(c, p.local_appdata / L"AMD" / L"GLCache", TargetKind::Contents);
        }
        if (!p.local_low.empty()) {
            add_if_dir(c, p.local_low / L"NVIDIA" / L"PerDriverVersion" / L"DXCache", TargetKind::Contents);
            add_if_dir(c, p.local_low / L"NVIDIA" / L"PerDriverVersion" / L"GLCache", TargetKind::Contents);
        }
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }

    // Browsers: only the ones present, only their caches (never cookies, passwords or history).
    std::vector<Browser> browsers;
    if (!p.local_appdata.empty()) {
        const fs::path l = p.local_appdata;
        browsers.push_back({ L"edge", L"Edge", L"msedge.exe", { l / L"Microsoft" / L"Edge" / L"User Data" } });
        browsers.push_back({ L"chrome", L"Chrome", L"chrome.exe", { l / L"Google" / L"Chrome" / L"User Data" } });
        browsers.push_back({ L"brave", L"Brave", L"brave.exe", { l / L"BraveSoftware" / L"Brave-Browser" / L"User Data" } });
        browsers.push_back({ L"vivaldi", L"Vivaldi", L"vivaldi.exe", { l / L"Vivaldi" / L"User Data" } });
        for (const auto& [id, name, folder] : { std::tuple{ L"opera", L"Opera", L"Opera Stable" },
                                                std::tuple{ L"opera-gx", L"Opera GX", L"Opera GX Stable" } }) {
            Browser b{ id, name, L"opera.exe", { l / L"Opera Software" / folder } };
            if (!p.roaming_appdata.empty())
                b.roots.push_back(p.roaming_appdata / L"Opera Software" / folder);
            browsers.push_back(std::move(b));
        }
    }
    for (const Browser& b : browsers) {
        CleanupCategory c = make((std::wstring(L"browser:") + b.id).c_str(), (std::wstring(L"Cache di ") + b.name).c_str(),
                                 L"Copie di pagine, immagini e script dei siti già visitati. Restano cookie, password, cronologia "
                                 L"e schede aperte; i siti si ricaricano un po' più lentamente la prima volta. Il browser va chiuso prima.",
                                 CleanupKind::Files, true);
        c.processes = { b.exe };
        c.program_name = b.name;
        for (const auto& root : b.roots)
            for (const auto& folder : chromium_cache_folders(root))
                c.targets.push_back({ folder, TargetKind::Contents });
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }
    if (!p.roaming_appdata.empty() && !p.local_appdata.empty()) {
        std::string ini;
        if (read_file_bytes(p.roaming_appdata / L"Mozilla" / L"Firefox" / L"profiles.ini", ini)) {
            CleanupCategory c = make(L"browser:firefox", L"Cache di Firefox",
                                     L"Copie di pagine, immagini e script dei siti già visitati. Restano cookie, password, cronologia "
                                     L"e schede aperte; i siti si ricaricano un po' più lentamente la prima volta. Il browser va chiuso prima.",
                                     CleanupKind::Files, true);
            c.processes = { L"firefox.exe" };
            c.program_name = L"Firefox";
            for (const auto& profile : parse_profiles_ini(ini)) {
                // Relative profiles keep their cache under %LOCALAPPDATA%, with the same relative path.
                const fs::path cache = profile.relative ? p.local_appdata / L"Mozilla" / L"Firefox" / profile.path / L"cache2"
                                                        : fs::path(profile.path) / L"cache2";
                add_if_dir(c, cache, TargetKind::Contents);
            }
            if (!c.targets.empty())
                out.push_back(std::move(c));
        }
    }

    if (find_tools)
        add_tools(out, p);

    if (!p.system_drive.empty()) {
        CleanupCategory c = make(L"windows-old", L"Installazione precedente di Windows",
                                 L"La cartella Windows.old con la versione di Windows di prima dell'ultimo aggiornamento. "
                                 L"Senza, non puoi più tornare a quella versione da Impostazioni → Ripristino.",
                                 CleanupKind::Files, true);
        add_if_dir(c, p.system_drive / L"Windows.old", TargetKind::Folder);
        c.backup = true;
        if (!c.targets.empty())
            out.push_back(std::move(c));
    }
    if (find_tools) {
        CleanupCategory c = make(L"component-store", L"Archivio componenti di Windows",
                                 L"Toglie le versioni vecchie dei componenti di Windows già sostituite dagli aggiornamenti "
                                 L"(DISM /StartComponentCleanup), subito invece che dopo i 30 giorni che Windows aspetta di "
                                 L"solito. È lento: può durare molti minuti e una volta partito non si interrompe.",
                                 CleanupKind::ComponentStore, true);
        c.tool = system_program(L"dism.exe");
        c.tool_args = L"/Online /Cleanup-Image /StartComponentCleanup";
        if (is_file(c.tool))
            out.push_back(std::move(c));
    }
    return out;
}

void measure_category(CleanupCategory& c, const std::vector<fs::path>& excluded, const std::atomic<bool>* cancel)
{
    c.measured = false;
    c.bytes = c.files = 0;
    c.blocked.clear();
    c.note.clear();
    const fs::path where = !c.targets.empty() ? c.targets.front().path : (!c.tool_cache.empty() ? c.tool_cache : c.tool);
    c.volume = drive_of(where);

    c.blocked = exclusion_conflict(c, excluded);
    if (!c.blocked.empty())
        return;
    c.blocked = processes_running(c);

    switch (c.kind) {
    case CleanupKind::Files:
    case CleanupKind::WindowsUpdate: {
        std::optional<BackupPrivileges> privileges;
        DeleteContext ctx;
        ctx.excluded = excluded;
        ctx.cancel = cancel;
        if (c.backup) {
            privileges.emplace(); // read-only here: backup privilege only lets the listing through
            ctx.backup_semantics = ctx.remove_link_entries = true;
        }
        DeleteStats total;
        for (const auto& t : c.targets)
            total.add(measure_target(t, ctx));
        c.bytes = total.bytes;
        c.files = total.files;
        // Nothing readable at all: the size is unknown, not zero.
        c.measured = !total.cancelled && !(total.bytes == 0 && (total.denied > 0 || total.errors > 0));
        if (!total.refused.empty())
            c.blocked = L"Percorso protetto: " + total.refused;
        std::vector<std::wstring> notes;
        if (total.errors)
            notes.push_back(plural(total.errors, L"elemento non letto per un errore", L"elementi non letti per un errore") +
                            (total.error_samples.empty() ? L"" : L" (" + total.error_samples.front() + L")"));
        if (total.denied)
            notes.push_back(plural(total.denied, L"elemento non leggibile", L"elementi non leggibili") +
                            L" (servono i diritti di amministratore o sono protetti da Windows)");
        if (total.recent)
            notes.push_back(plural(total.recent, L"file più recente di un giorno resta", L"file più recenti di un giorno restano") +
                            L" (" + fmt::bytes(total.recent_bytes) + L")");
        if (total.excluded)
            notes.push_back(plural(total.excluded, L"elemento escluso", L"elementi esclusi") + L" nelle Impostazioni");
        if (total.links && !c.backup)
            notes.push_back(plural(total.links, L"collegamento non seguito", L"collegamenti non seguiti"));
        for (const auto& n : notes)
            c.note += (c.note.empty() ? L"" : L" · ") + n;
        break;
    }
    case CleanupKind::DeliveryOptimization:
    case CleanupKind::Pip:
    case CleanupKind::Npm:
    case CleanupKind::Conda: {
        const auto size = tool_size(c, excluded);
        if (size) {
            c.bytes = *size;
            c.measured = true;
        } else {
            c.note = c.kind == CleanupKind::DeliveryOptimization ? L"Non leggibile senza i diritti di amministratore."
                                                                 : L"Lo strumento non ha risposto: dimensione non calcolata.";
        }
        break;
    }
    case CleanupKind::ComponentStore:
        c.note = L"Lo spazio che libera si vede solo alla fine.";
        break;
    }
}

CleanupScan scan_cleanup(const CleanupPaths& paths, const std::vector<fs::path>& excluded, const std::atomic<bool>* cancel,
                         const std::function<void(const std::wstring&)>& on_step)
{
    auto step = [&](const std::wstring& s) {
        if (on_step)
            on_step(s);
    };
    CleanupScan s;
    s.taken_at = fmt::now_utc_ticks();
    step(L"Cerco cosa si può pulire…");
    s.categories = discover_categories(paths, true);
    for (auto& c : s.categories) {
        if (cancel && cancel->load())
            break;
        step(L"Calcolo: " + c.title + L"…");
        measure_category(c, excluded, cancel);
    }
    step(L"Calcolo: Cestino…");
    s.recycle_bin = query_recycle_bin();
    return s;
}

RecycleBinInfo query_recycle_bin()
{
    RecycleBinInfo info;
    wchar_t drives[512] = {};
    const DWORD n = GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives) - 1), drives);
    if (n == 0 || n >= std::size(drives))
        return info;
    for (const wchar_t* d = drives; *d; d += wcslen(d) + 1) {
        const UINT type = GetDriveTypeW(d);
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
            continue;
        SHQUERYRBINFO q{ sizeof(q) };
        if (FAILED(SHQueryRecycleBinW(d, &q)))
            continue;
        info.known = true;
        const uint64_t bytes = static_cast<uint64_t>(q.i64Size);
        info.bytes += bytes;
        info.items += static_cast<uint64_t>(q.i64NumItems);
        if (bytes)
            info.per_volume.emplace_back(drive_of(d), bytes);
    }
    return info;
}

CategoryResult run_category(const CleanupCategory& c, const std::vector<fs::path>& excluded, const std::atomic<bool>* cancel,
                            const std::function<void(const std::wstring&)>& progress)
{
    CategoryResult r;
    r.id = c.id;
    r.title = c.title;
    auto say = [&](const std::wstring& s) {
        if (progress)
            progress(s);
    };

    // Checked again now: the scan may be minutes old.
    std::wstring blocked = exclusion_conflict(c, excluded);
    if (blocked.empty())
        blocked = processes_running(c);
    if (blocked.empty() && c.blocked.starts_with(L"Percorso protetto"))
        blocked = c.blocked;
    if (!blocked.empty()) {
        r.message = blocked;
        log::warning(L"Pulizia · " + c.title + L": saltata. " + blocked);
        return r;
    }
    log::info(L"Pulizia · " + c.title + L": inizio");

    DeleteContext ctx;
    ctx.excluded = excluded;
    ctx.cancel = cancel;
    ctx.on_progress = [&](uint64_t files, uint64_t bytes) { say(fmt::number(files) + L" file · " + fmt::bytes(bytes)); };
    auto delete_all = [&] {
        DeleteStats s;
        for (const auto& t : c.targets) {
            if (cancel && cancel->load()) {
                s.cancelled = true;
                break;
            }
            log::info(L"Pulizia · " + c.title + L": " + t.path.wstring());
            s.add(delete_target(t, ctx));
        }
        return s;
    };
    auto run_command = [&](const std::wstring& command, unsigned long timeout) {
        log::info(L"Pulizia · " + c.title + L": eseguo " + c.tool.wstring() + L" " + c.tool_args + L" " + command);
        const ProcessResult p = run_tool(c, command, timeout);
        r.ran = p.started;
        if (!p.started) {
            r.ok = false;
            r.message = L"Non riesco ad avviare " + c.tool.filename().wstring() + L".";
        } else if (p.timed_out) {
            r.ok = false;
            r.message = L"Il comando non ha finito in tempo ed è stato fermato.";
        } else if (p.exit_code != 0 && !(c.kind == CleanupKind::ComponentStore && p.exit_code == ERROR_SUCCESS_REBOOT_REQUIRED)) {
            r.ok = false;
            r.message = std::format(L"Il comando è finito con il codice {}: {}", p.exit_code, output_tail(p.output));
        }
        return p;
    };

    switch (c.kind) {
    case CleanupKind::Files: {
        std::optional<BackupPrivileges> privileges;
        if (c.backup) {
            privileges.emplace();
            if (!privileges->ok()) {
                r.message = L"Servono i diritti di amministratore.";
                log::warning(L"Pulizia · " + c.title + L": privilegi di backup non ottenuti, saltata");
                return r;
            }
            ctx.backup_semantics = ctx.remove_link_entries = true;
        }
        r.stats = delete_all();
        r.ran = true;
        r.freed = r.stats.bytes;
        break;
    }
    case CleanupKind::WindowsUpdate: {
        unsigned long error = 0;
        const ServiceState before = query_service(kWindowsUpdateService, &error);
        const bool was_running = before == ServiceState::Running || before == ServiceState::Pending;
        if (was_running) {
            say(L"Fermo Windows Update…");
            if (!stop_service(kWindowsUpdateService, kServiceTimeout, &error)) {
                r.ok = false;
                r.message = L"Windows Update non si è fermato (" + win32_error_text(error) + L"): la cache non è stata toccata.";
                log::warning(L"Pulizia · " + c.title + L": " + r.message);
                if (query_service(kWindowsUpdateService) == ServiceState::Stopped)
                    start_service(kWindowsUpdateService, kServiceTimeout);
                return r;
            }
            log::info(L"Pulizia · servizio Windows Update fermato");
        }
        r.stats = delete_all();
        r.ran = true;
        r.freed = r.stats.bytes;
        if (was_running) {
            say(L"Riavvio Windows Update…");
            if (start_service(kWindowsUpdateService, kServiceTimeout, &error)) {
                log::info(L"Pulizia · servizio Windows Update riavviato");
            } else {
                r.message = L"Windows Update non è ripartito subito: Windows lo avvia da solo quando serve.";
                log::warning(L"Pulizia · servizio Windows Update non riavviato: " + win32_error_text(error));
            }
        }
        break;
    }
    case CleanupKind::DeliveryOptimization:
    case CleanupKind::Conda:
    case CleanupKind::Pip:
    case CleanupKind::Npm: {
        say(L"Calcolo prima…");
        const auto before = tool_size(c, excluded);
        say(L"Pulisco…");
        static const std::map<CleanupKind, const wchar_t*> commands = {
            { CleanupKind::DeliveryOptimization, L"\"Delete-DeliveryOptimizationCache -Force\"" },
            { CleanupKind::Conda, L"clean --all --yes --quiet" },
            { CleanupKind::Pip, L"cache purge" },
            { CleanupKind::Npm, L"cache clean --force" },
        };
        run_command(commands.at(c.kind), kToolTimeout);
        say(L"Calcolo dopo…");
        const auto after = tool_size(c, excluded);
        if (before && after && *before > *after)
            r.freed = *before - *after;
        break;
    }
    case CleanupKind::ComponentStore: {
        const fs::path drive = c.volume.empty() ? fs::path(L"C:\\") : fs::path(c.volume + L"\\");
        const uint64_t free_before = volume_free_bytes(drive);
        say(L"DISM al lavoro: può durare molti minuti…");
        run_command(L"", kDismTimeout);
        const uint64_t free_after = volume_free_bytes(drive);
        if (free_after > free_before)
            r.freed = free_after - free_before;
        break;
    }
    }

    log::info(L"Pulizia · " + c.title + L": " + result_detail(r));
    for (const auto& e : r.stats.error_samples)
        log::warning(L"Pulizia · " + c.title + L": " + e);
    return r;
}

CategoryResult empty_recycle_bin()
{
    CategoryResult r;
    r.id = L"recycle-bin";
    r.title = L"Cestino";
    const RecycleBinInfo before = query_recycle_bin();
    log::info(std::format(L"Cestino: svuoto {} elementi, {}", fmt::number(before.items), fmt::bytes(before.bytes)));
    const HRESULT hr = SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
    const RecycleBinInfo after = query_recycle_bin();
    r.ran = true;
    r.freed = before.bytes > after.bytes ? before.bytes - after.bytes : 0;
    r.stats.files = before.items > after.items ? before.items - after.items : 0;
    if (FAILED(hr) && before.items > 0) {
        r.ok = false;
        r.message = std::format(L"Windows ha risposto con l'errore 0x{:08X}.", static_cast<unsigned>(hr));
    }
    if (after.items > 0) {
        r.ok = false;
        r.message += (r.message.empty() ? L"" : L" ") + plural(after.items, L"elemento è rimasto", L"elementi sono rimasti") + L" nel Cestino.";
    }
    log::info(L"Cestino: " + result_detail(r));
    return r;
}

uint64_t CleanupRun::freed() const
{
    uint64_t total = 0;
    for (const auto& r : results)
        total += r.freed;
    return total;
}

uint64_t CleanupRun::skipped_files() const
{
    uint64_t total = 0;
    for (const auto& r : results)
        total += r.stats.skipped();
    return total;
}

std::wstring cleanup_summary(uint64_t freed, uint64_t skipped)
{
    std::wstring s = L"Liberati " + fmt::bytes(freed);
    if (skipped == 1)
        s += L" · 1 file saltato perché in uso o protetto";
    else if (skipped > 1)
        s += L" · " + fmt::number(skipped) + L" file saltati perché in uso o protetti";
    return s;
}

std::wstring result_detail(const CategoryResult& r)
{
    if (!r.ran)
        return r.message.empty() ? L"Non eseguita" : r.message;
    std::vector<std::wstring> parts;
    parts.push_back(L"Liberati " + fmt::bytes(r.freed));
    const DeleteStats& s = r.stats;
    if (s.files)
        parts.push_back(plural(s.files, L"file tolto", L"file tolti"));
    if (s.skipped())
        parts.push_back(plural(s.skipped(), L"saltato perché in uso o protetto", L"saltati perché in uso o protetti") + L" (" +
                        fmt::bytes(s.skipped_bytes()) + L")");
    if (s.recent)
        parts.push_back(plural(s.recent, L"recente lasciato", L"recenti lasciati"));
    if (s.errors)
        parts.push_back(plural(s.errors, L"errore", L"errori"));
    if (!s.refused.empty())
        parts.push_back(L"percorso protetto: " + s.refused);
    if (s.cancelled)
        parts.push_back(L"interrotta");
    if (!r.message.empty())
        parts.push_back(r.message);
    std::wstring out;
    for (const auto& p : parts)
        out += (out.empty() ? L"" : L" · ") + p;
    return out;
}

std::wstring free_space_change(const std::wstring& drive, uint64_t before, uint64_t after)
{
    const std::wstring change = after >= before ? L"+" + fmt::bytes(after - before) : L"−" + fmt::bytes(before - after);
    return L"Spazio libero su " + drive + L" " + fmt::bytes(before) + L" prima, " + fmt::bytes(after) + L" dopo (" + change + L").";
}

HistoryEntry history_entry_for(const CleanupRun& run)
{
    HistoryEntry e;
    e.time = run.finished;
    e.section = L"pulizia";
    e.title = L"Pulizia";
    e.summary = cleanup_summary(run.freed(), run.skipped_files());
    if (run.cancelled)
        e.summary += L" · interrotta";
    e.freed_bytes = run.freed();
    e.skipped_files = run.skipped_files();
    e.free_before = run.free_before;
    e.free_after = run.free_after;
    for (const auto& r : run.results)
        e.items.push_back({ r.title, result_detail(r), r.freed, r.ran && r.ok });
    return e;
}

std::vector<fs::path> chromium_cache_folders(const fs::path& user_data)
{
    std::vector<fs::path> out;
    if (!is_dir(user_data))
        return out;
    // The root itself (Opera keeps one profile there) and each profile folder below it.
    std::vector<fs::path> profiles{ user_data };
    std::error_code ec;
    for (fs::directory_iterator it(user_data, ec), end; !ec && it != end; it.increment(ec))
        if (is_dir(it->path()))
            profiles.push_back(it->path());
    for (const auto& profile : profiles)
        for (const wchar_t* name : { L"Cache", L"Code Cache", L"GPUCache" })
            if (is_dir(profile / name))
                out.push_back(profile / name);
    return out;
}

std::vector<FirefoxProfile> parse_profiles_ini(const std::string& text)
{
    std::vector<FirefoxProfile> out;
    std::istringstream in(text);
    std::string line;
    bool in_profile = false;
    FirefoxProfile current;
    bool has_path = false;
    auto flush = [&] {
        if (in_profile && has_path)
            out.push_back(current);
        current = {};
        has_path = false;
    };
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.starts_with("\xEF\xBB\xBF"))
            line = line.substr(3);
        if (line.starts_with("[")) {
            flush();
            in_profile = line.starts_with("[Profile");
            continue;
        }
        const size_t eq = line.find('=');
        if (!in_profile || eq == std::string::npos)
            continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "Path") {
            current.path = to_wide(value);
            std::replace(current.path.begin(), current.path.end(), L'/', L'\\');
            has_path = !current.path.empty();
        } else if (key == "IsRelative") {
            current.relative = value != "0";
        }
    }
    flush();
    // A relative path must stay inside the Firefox folder.
    std::erase_if(out, [](const FirefoxProfile& p) {
        return p.relative && (p.path.find(L"..") != std::wstring::npos || fs::path(p.path).has_root_path());
    });
    return out;
}

std::optional<uint64_t> parse_conda_dry_run(const std::string& json_text)
{
    // conda may print warnings before the JSON.
    const size_t start = json_text.find('{');
    if (start == std::string::npos)
        return std::nullopt;
    const auto j = nlohmann::json::parse(json_text.substr(start), nullptr, false);
    if (j.is_discarded() || !j.is_object())
        return std::nullopt;
    uint64_t total = 0;
    bool any = false;
    for (const char* key : { "tarballs", "packages" }) {
        const auto it = j.find(key);
        if (it == j.end() || !it->is_object())
            continue;
        const auto size = it->find("total_size");
        if (size != it->end() && size->is_number_unsigned()) {
            total += size->get<uint64_t>();
            any = true;
        }
    }
    if (!any)
        return std::nullopt;
    return total;
}

} // namespace md
