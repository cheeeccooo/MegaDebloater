#include "ui/programs_runner.h"

#include "core/format.h"
#include "core/log.h"
#include "core/tweaks/restore_point.h"
#include "platform/system_ops.h"
#include "platform/wmi.h"
#include "ui/main_window.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <format>
#include <map>

namespace md::ui {
namespace {

struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComScope()
    {
        wmi_release_thread_cache();
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

std::wstring kind_text(const Program& p)
{
    return p.kind == ProgramKind::Store ? L"app" : L"programma";
}

} // namespace

ProgramsRunner::ProgramsRunner(std::filesystem::path restore_dir) : restore_dir_(std::move(restore_dir)) {}

ProgramsRunner::~ProgramsRunner()
{
    stop_ = true;  // a running measurement stops at the next file; an uninstaller is waited for
    if (worker_.joinable())
        worker_.join();
}

bool ProgramsRunner::begin(bool uninstalling)
{
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true))
        return false;
    if (worker_.joinable())
        worker_.join();
    uninstalling_ = uninstalling;
    return true;
}

void ProgramsRunner::set_progress(const std::wstring& text)
{
    {
        std::lock_guard lock(mutex_);
        progress_ = text;
    }
    MainWindow::request_redraw();
}

std::wstring ProgramsRunner::progress() const
{
    std::lock_guard lock(mutex_);
    return progress_;
}

std::shared_ptr<const ProgramsState> ProgramsRunner::state() const
{
    std::lock_guard lock(mutex_);
    return state_;
}

std::shared_ptr<const UninstallRun> ProgramsRunner::last_uninstall() const
{
    std::lock_guard lock(mutex_);
    return last_uninstall_;
}

std::shared_ptr<const UpdatesState> ProgramsRunner::updates() const
{
    std::lock_guard lock(mutex_);
    return updates_;
}

std::shared_ptr<const UpgradeRun> ProgramsRunner::last_upgrade() const
{
    std::lock_guard lock(mutex_);
    return last_upgrade_;
}

void ProgramsRunner::check_updates_now()
{
    checking_ = true;
    set_progress(L"Cerco gli aggiornamenti con winget…");
    WingetList list = winget_list_upgrades();
    UpdatesState s;
    s.upgrades = std::move(list.upgrades);
    s.error = std::move(list.error);
    s.checked_at = fmt::now_utc_ticks();
    if (s.error.empty())
        log::info(std::format(L"Aggiornamenti: winget ne trova {}", s.upgrades.size()));
    else
        log::warning(L"Aggiornamenti: " + s.error);
    {
        std::lock_guard lock(mutex_);
        updates_ = std::make_shared<const UpdatesState>(std::move(s));
    }
    checking_ = false;
    MainWindow::request_redraw();
}

bool ProgramsRunner::start_check_updates()
{
    if (!begin(false))
        return false;
    worker_ = std::jthread([this](std::stop_token) {
        check_updates_now();
        set_progress({});
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

bool ProgramsRunner::start_upgrade(std::vector<WingetUpgrade> upgrades)
{
    if (upgrades.empty() || !begin(false))
        return false;
    upgrading_ = true;
    // App Installer is winget itself: updating it closes winget, so it goes last.
    std::stable_partition(upgrades.begin(), upgrades.end(), [](const WingetUpgrade& u) { return u.id != L"Microsoft.AppInstaller"; });
    worker_ = std::jthread([this, upgrades = std::move(upgrades)](std::stop_token) {
        ComScope com;
        UpgradeRun run;
        std::wstring names;
        for (const auto& u : upgrades)
            names += (names.empty() ? L"" : L", ") + u.name;
        log::info(L"Aggiornamenti confermati: " + names);
        for (size_t i = 0; i < upgrades.size(); ++i) {
            const auto& u = upgrades[i];
            set_progress(upgrades.size() == 1 ? L"Aggiorno " + u.name + L"…"
                                              : std::format(L"Aggiorno {} ({} di {})…", u.name, i + 1, upgrades.size()));
            const WingetResult r = winget_upgrade(u.id);
            run.items.push_back({ u.name, u.id, r.ok, r.error });
            if (r.ok)
                log::info(std::format(L"Aggiornato: {} ({}) {} → {}", u.name, u.id, u.version, u.available));
            else
                log::error(std::format(L"Non aggiornato: {} ({}): {}", u.name, u.id, r.error));
        }
        {
            std::lock_guard lock(mutex_);
            last_upgrade_ = std::make_shared<const UpgradeRun>(std::move(run));
        }
        ++upgrades_finished_;
        upgrading_ = false;
        check_updates_now();
        read_now();
        set_progress({});
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

std::shared_ptr<const LeftoverRun> ProgramsRunner::last_leftovers() const
{
    std::lock_guard lock(mutex_);
    return last_leftovers_;
}

bool ProgramsRunner::start_remove_leftovers(std::wstring program_name, std::vector<Leftover> leftovers)
{
    if (leftovers.empty() || !begin(true))
        return false;
    worker_ = std::jthread([this, name = std::move(program_name), leftovers = std::move(leftovers)](std::stop_token) {
        ComScope com;
        log::info(std::format(L"Programmi: rimozione confermata di {} residui di «{}»", leftovers.size(), name));
        set_progress(L"Tolgo quello che «" + name + L"» ha lasciato…");
        LeftoverRun run{ name, remove_leftovers(leftovers, restore_dir_, L"Residui di " + name) };
        const auto& o = run.outcome;
        if (!o.restore_file.empty())
            log::info(L"File di ripristino: " + o.restore_file.wstring());
        if (!o.file_error.empty())
            log::error(L"File di ripristino non scritto, chiavi del registro lasciate: " + o.file_error);
        log::info(std::format(L"Programmi: residui tolti: {} cartelle ({}), {} chiavi del registro", o.folders, fmt::bytes(o.bytes), o.keys));
        for (const auto& p : o.problems)
            log::warning(L"  residuo non tolto: " + p);
        {
            std::lock_guard lock(mutex_);
            last_leftovers_ = std::make_shared<const LeftoverRun>(std::move(run));
        }
        ++leftovers_finished_;
        uninstalling_ = false;
        set_progress({});
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

void ProgramsRunner::set_state(std::shared_ptr<const ProgramsState> state)
{
    {
        std::lock_guard lock(mutex_);
        state_ = std::move(state);
    }
    ++generation_;
}

void ProgramsRunner::publish(ProgramsState s)
{
    {
        std::lock_guard lock(mutex_);
        state_ = std::make_shared<const ProgramsState>(std::move(s));
    }
    ++generation_;
    MainWindow::request_redraw();
}

void ProgramsRunner::read_now()
{
    set_progress(L"Leggo i programmi installati…");
    // Sizes measured last time stay until the new measurement, so the list does not jump.
    std::map<std::wstring, uint64_t> old_sizes;
    if (const auto old = state())
        for (const auto& p : old->programs)
            if (p.size_known)
                old_sizes[p.id] = p.size;
    ProgramList quick = read_installed_programs(false);
    ProgramsState first;
    first.programs = std::move(quick.programs);
    for (auto& p : first.programs)
        if (!p.size_known)
            if (const auto it = old_sizes.find(p.id); it != old_sizes.end()) {
                p.size = it->second;
                p.size_known = true;
            }
    first.error = quick.error;
    first.read_at = fmt::now_utc_ticks();
    publish(std::move(first));

    if (stop_)
        return;
    set_progress(L"Misuro le cartelle dei programmi che non dicono quanto occupano…");
    ProgramList full = read_installed_programs(true, &stop_);
    if (stop_)
        return;
    ProgramsState second;
    second.programs = std::move(full.programs);
    second.error = full.error;
    second.read_at = fmt::now_utc_ticks();
    second.sizes_done = true;
    publish(std::move(second));
}

bool ProgramsRunner::start_read()
{
    if (!begin(false))
        return false;
    worker_ = std::jthread([this](std::stop_token) {
        ComScope com;
        read_now();
        set_progress({});
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

bool ProgramsRunner::start_uninstall(Program program, bool restore_point)
{
    if (!program.can_uninstall || !begin(true))
        return false;
    worker_ = std::jthread([this, program = std::move(program), restore_point](std::stop_token) {
        ComScope com;
        UninstallRun run;
        run.name = program.name;
        log::info(std::format(L"Programmi: disinstallazione confermata di «{}» ({}, {}){}", program.name, kind_text(program), program.id,
                              restore_point ? L"" : L", senza punto di ripristino (scelta dell'utente)"));

        if (restore_point) {
            run.restore_requested = true;
            SystemBackend backend;
            const auto rp = tweaks::make_verified_restore_point(backend, L"Disinstalla " + program.name, restore_dir_,
                                                                [this](const std::wstring& t) { set_progress(t); });
            run.restore_verified = rp.verified;
            run.restore_error = rp.error;
            run.restore_file = rp.restore_file;
            if (!rp.verified) {
                run.stopped_for_restore = true;
                log::warning(L"Disinstallazione non avviata: manca il punto di ripristino");
            }
        }

        if (!run.stopped_for_restore) {
            set_progress(program.kind == ProgramKind::Store ? L"Tolgo l'app per il tuo utente…" : L"Avvio il programma di disinstallazione…");
            const UninstallOutcome out = uninstall_program(program, [this](const std::wstring& t) { set_progress(t); });
            run.ok = out.ok;
            run.still_installed = out.still_installed;
            run.error = out.error;
            if (out.ok && program.kind == ProgramKind::Desktop) {
                // What it left behind, for every user (read-only here; removed after a confirmation).
                set_progress(L"Cerco quello che il programma ha lasciato…");
                const ProgramList still = read_installed_programs(false);
                run.leftovers = find_leftovers(program, still.programs);
                uint64_t bytes = 0;
                for (const auto& l : run.leftovers)
                    bytes += l.bytes;
                log::info(std::format(L"Programmi: residui di «{}»: {} ({})", program.name, run.leftovers.size(), fmt::bytes(bytes)));
                for (const auto& l : run.leftovers)
                    log::info(L"  residuo: " + l.label);
            }
            if (out.ok)
                log::info(L"Programmi: «" + program.name + L"» disinstallato");
            else if (!out.error.empty())
                log::error(L"Programmi: «" + program.name + L"» non disinstallato: " + out.error);
            else
                log::warning(L"Programmi: il programma di disinstallazione di «" + program.name +
                             L"» si è chiuso ma il programma risulta ancora installato");
        }

        {
            std::lock_guard lock(mutex_);
            last_uninstall_ = std::make_shared<const UninstallRun>(std::move(run));
        }
        ++uninstalls_finished_;
        uninstalling_ = false;
        read_now();
        set_progress({});
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

} // namespace md::ui
