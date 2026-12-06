#include "ui/tweak_runner.h"

#include "core/format.h"
#include "core/log.h"
#include "core/tweaks/restore_file.h"
#include "platform/change_watch.h"
#include "platform/restore.h"
#include "platform/startup.h"
#include "platform/system_ops.h"
#include "platform/wmi.h"
#include "ui/main_window.h"

#include <objbase.h>

#include <algorithm>
#include <format>
#include <map>

namespace md::ui {
namespace {

// WMI (System Restore) wants COM on the thread.
struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComScope()
    {
        wmi_release_thread_cache();
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

int restart_rank(const std::wstring& r)
{
    if (r == L"reboot")
        return 3;
    if (r == L"logoff")
        return 2;
    if (r == L"explorer")
        return 1;
    return 0;
}

bool uses_dism(const tweaks::Item& item)
{
    return std::any_of(item.steps.begin(), item.steps.end(), [](const tweaks::Step& s) {
        return s.op.type == tweaks::OpType::ReservedStorage || s.op.type == tweaks::OpType::WingetSource;
    });
}

std::wstring join_names(const std::vector<std::wstring>& names)
{
    std::wstring out;
    for (const auto& n : names)
        out += (out.empty() ? L"" : L", ") + n;
    return out;
}

void log_change(const tweaks::Change& c, const wchar_t* verb)
{
    log::info(std::format(L"{}: {} · {}: {} → {}", verb, c.item_title, tweaks::describe_target(c.op), tweaks::describe_value(c.op, c.before),
                          tweaks::describe_value(c.op, c.after)));
}

} // namespace

std::wstring stronger_restart(const std::wstring& a, const std::wstring& b)
{
    return restart_rank(b) > restart_rank(a) ? b : a;
}

bool TweakRun::ok() const
{
    if (stopped_for_restore || !file_error.empty() || !changed_outside.empty())
        return false;
    return std::all_of(items.begin(), items.end(), [](const TweakItemResult& r) { return r.ok; });
}

TweakRunner::TweakRunner(std::filesystem::path restore_dir) : restore_dir_(std::move(restore_dir)) {}

TweakRunner::~TweakRunner()
{
    SetEvent(stop_event_.get());
    if (watcher_.joinable())
        watcher_.join();
    if (worker_.joinable())
        worker_.join();
}

bool TweakRunner::begin(bool applying)
{
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true))
        return false;
    if (worker_.joinable())
        worker_.join();
    applying_ = applying;
    return true;
}

void TweakRunner::set_progress(const std::wstring& text)
{
    {
        std::lock_guard lock(mutex_);
        progress_ = text;
    }
    MainWindow::request_redraw();
}

std::wstring TweakRunner::progress() const
{
    std::lock_guard lock(mutex_);
    return progress_;
}

std::shared_ptr<const TweakStates> TweakRunner::states() const
{
    std::lock_guard lock(mutex_);
    return states_;
}

std::shared_ptr<const TweakRun> TweakRunner::last_run() const
{
    std::lock_guard lock(mutex_);
    return last_run_;
}

void TweakRunner::set_states(std::shared_ptr<const TweakStates> s)
{
    std::lock_guard lock(mutex_);
    states_ = std::move(s);
    ++generation_;
}

void TweakRunner::set_last_run(std::shared_ptr<const TweakRun> r)
{
    std::lock_guard lock(mutex_);
    last_run_ = std::move(r);
}

void TweakRunner::read_now(const std::vector<tweaks::Item>& items)
{
    set_progress(L"Leggo lo stato delle impostazioni…");
    const ULONGLONG start = GetTickCount64();
    SystemBackend backend;
    auto s = std::make_shared<TweakStates>();
    for (const auto& item : items)
        s->items[item.id] = tweaks::read_state(backend, item.steps);
    s->startup = read_startup_entries();
    s->read_at = fmt::now_utc_ticks();
    log::info(std::format(L"Debloat: stato di {} voci e {} programmi all'avvio letto in {} ms", items.size(), s->startup.size(),
                          GetTickCount64() - start));
    const bool had_outside = outside_.exchange(false);
    {
        std::lock_guard lock(mutex_);
        states_ = std::move(s);
        last_items_ = items;
        outside_names_.clear();
    }
    ++generation_;
    if (had_outside)
        log::info(L"Debloat: stato ricaricato dopo i cambiamenti fatti fuori dall'app");
    SetEvent(rearm_event_.get());  // the items may be different: watch their keys
    MainWindow::request_redraw();
}

std::vector<std::wstring> TweakRunner::changes_since_reading(bool slow) const
{
    std::shared_ptr<const TweakStates> base;
    std::vector<tweaks::Item> items;
    {
        std::lock_guard lock(mutex_);
        base = states_;
        items = last_items_;
    }
    if (!base || items.empty())
        return {};
    std::vector<std::wstring> out;
    SystemBackend backend;
    for (const auto& item : items) {
        if (!slow && uses_dism(item))
            continue;
        const auto was = base->items.find(item.id);
        if (was == base->items.end())
            continue;
        const auto now = tweaks::read_state(backend, item.steps);
        if (now.readable != was->second.readable || now.current != was->second.current)
            out.push_back(item.title);
    }
    // Programs at startup: added, removed, switched on or off (not the command: updaters rewrite it).
    std::map<std::wstring, const tweaks::StartupEntry*> before;
    for (const auto& e : base->startup)
        before[e.id] = &e;
    for (const auto& e : read_startup_entries()) {
        const auto it = before.find(e.id);
        if (it == before.end() || it->second->enabled != e.enabled || it->second->policy != e.policy)
            out.push_back(L"Avvio: " + e.display_name());
        if (it != before.end())
            before.erase(it);
    }
    for (const auto& [id, e] : before)
        out.push_back(L"Avvio: " + e->display_name());
    return out;
}

void TweakRunner::mark_outside(const std::vector<std::wstring>& names)
{
    {
        std::lock_guard lock(mutex_);
        for (const auto& n : names)
            if (std::find(outside_names_.begin(), outside_names_.end(), n) == outside_names_.end())
                outside_names_.push_back(n);
    }
    if (!outside_.exchange(true))
        log::info(L"Debloat: valori cambiati fuori dall'app (" + join_names(names) + L"): modifiche bloccate finché non si ricarica");
    MainWindow::request_redraw();
}

void TweakRunner::set_outside_changes(std::vector<std::wstring> names)
{
    {
        std::lock_guard lock(mutex_);
        outside_names_ = names;
    }
    outside_ = !names.empty();
}

std::vector<std::wstring> TweakRunner::outside_changes() const
{
    std::lock_guard lock(mutex_);
    return outside_names_;
}

void TweakRunner::request_check()
{
    SetEvent(check_event_.get());
}

void TweakRunner::start_watching()
{
    if (!watcher_.joinable())
        watcher_ = std::jthread([this](std::stop_token st) { watch_loop(st); });
}

void TweakRunner::watch_loop(std::stop_token stop)
{
    ComScope com;
    ChangeWatch watch;
    const std::vector<HANDLE> extra = { stop_event_.get(), check_event_.get(), rearm_event_.get() };
    auto arm = [&] {
        std::vector<tweaks::Op> ops;
        {
            std::lock_guard lock(mutex_);
            for (const auto& item : last_items_)
                for (const auto& step : item.steps)
                    ops.push_back(step.op);
        }
        watch.arm(ops, true);
    };
    auto stopped = [&](DWORD ms) { return stop.stop_requested() || WaitForSingleObject(stop_event_.get(), ms) == WAIT_OBJECT_0; };

    bool armed = false, pending = false;
    while (!stop.stop_requested()) {
        if (!armed) {
            arm();
            armed = true;
        }
        size_t which = 0;
        // While a job runs the comparison waits: the app's own writes are not "outside".
        const auto wake = watch.wait(extra, pending ? 500 : INFINITE, &which);
        if (wake == ChangeWatch::Wake::Extra && which == 0)
            return;
        if (wake == ChangeWatch::Wake::Extra && which == 2) {
            armed = false;
            continue;
        }
        if (wake == ChangeWatch::Wake::Failed) {
            armed = false;
            if (stopped(1000))
                return;
            continue;
        }
        if (wake == ChangeWatch::Wake::Changed) {
            // Settings writes several values in a row: let it finish, then watch again before
            // reading, so a change made during the comparison is not lost.
            pending = true;
            if (stopped(400))
                return;
            arm();
        } else if (wake == ChangeWatch::Wake::Extra && which == 1) {
            pending = true;
        }
        if (!pending || busy_.load())
            continue;
        pending = false;
        const unsigned gen = generation_.load();
        const auto names = changes_since_reading(false);
        // A reading finished meanwhile: the comparison was against the old one.
        if (!names.empty() && gen == generation_.load() && !busy_.load())
            mark_outside(names);
    }
}

bool TweakRunner::start_read(std::vector<tweaks::Item> items)
{
    if (!begin(false))
        return false;
    worker_ = std::jthread([this, items = std::move(items)](std::stop_token) {
        ComScope com;
        read_now(items);
        set_progress({});
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

void TweakRunner::finish(TweakRun run, bool read_again)
{
    {
        std::lock_guard lock(mutex_);
        last_run_ = std::make_shared<TweakRun>(std::move(run));
    }
    ++runs_finished_;
    std::vector<tweaks::Item> items;
    {
        std::lock_guard lock(mutex_);
        items = last_items_;
    }
    applying_ = false;
    if (read_again && !items.empty())
        read_now(items);
    set_progress({});
    busy_ = false;
    MainWindow::request_redraw();
}

bool TweakRunner::start_apply(TweakRequest request)
{
    if (request.items.empty() || !begin(true))
        return false;
    worker_ = std::jthread([this, request = std::move(request)](std::stop_token) {
        ComScope com;
        SystemBackend backend;
        TweakRun run;
        run.title = request.title;
        log::info(std::format(L"Debloat: «{}», {} voci{}", request.title, request.items.size(),
                              request.restore_point ? L"" : L", senza punto di ripristino (scelta dell'utente)"));

        // Last check: the preview showed the values of the last reading. If something changed
        // outside the app since then, nothing is applied (the old reading must not decide).
        set_progress(L"Controllo che niente sia cambiato fuori dall'app…");
        if (auto outside = changes_since_reading(true); !outside.empty()) {
            log::warning(L"Niente applicato: cambiati fuori dall'app dopo l'ultima lettura: " + join_names(outside));
            mark_outside(outside);
            run.changed_outside = std::move(outside);
            finish(std::move(run), false);
            return;
        }

        // Turning System Protection on comes first: without it there is no restore point.
        std::vector<const tweaks::Item*> first, rest;
        for (const auto& item : request.items) {
            const bool protection = std::any_of(item.steps.begin(), item.steps.end(),
                                                [](const tweaks::Step& st) { return st.op.type == tweaks::OpType::SystemProtection; });
            (protection ? first : rest).push_back(&item);
        }
        const bool make_point = request.restore_point && !rest.empty();
        // Windows makes at most one point every 24 hours unless this is 0 (plan, 5.9).
        const tweaks::Step frequency{ tweaks::Op{ tweaks::OpType::RegistryValue, L"HKLM",
                                                  L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore",
                                                  L"SystemRestorePointCreationFrequency" },
                                      tweaks::Value::dword(0) };
        const std::wstring frequency_title = L"Punti di ripristino senza attesa di 24 ore";

        // The restore file comes before any change: the values that are about to change, as they are now.
        set_progress(L"Salvo i valori di adesso nel file di ripristino…");
        std::vector<tweaks::SavedValue> saved;
        for (const auto* item : first)
            tweaks::add_current_values(backend, item->title, item->steps, saved);
        if (make_point)
            tweaks::add_current_values(backend, frequency_title, { frequency }, saved);
        for (const auto* item : rest)
            tweaks::add_current_values(backend, item->title, item->steps, saved);
        if (!saved.empty()) {
            const int64_t now = fmt::now_utc_ticks();
            const SYSTEMTIME t = fmt::local_time_of(now);
            const std::wstring stamp = std::format(L"{:04}-{:02}-{:02} {:02}-{:02}-{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
            const auto file = restore_dir_ / tweaks::restore_file_name(stamp, request.title);
            std::wstring error;
            if (!tweaks::write_restore_file(file, tweaks::restore_file_text(saved, request.title, fmt::timestamp_utc_ticks(now)), &error)) {
                run.file_error = error;
                log::error(L"File di ripristino non scritto, niente applicato: " + error);
                finish(std::move(run));
                return;
            }
            run.restore_file = file;
            log::info(std::format(L"File di ripristino: {} ({} valori)", file.wstring(), saved.size()));
        }

        // One item at a time; a failing item is put back as it was and the others go on.
        auto apply_item = [&](const tweaks::Item& item) {
            set_progress(L"Applico: " + item.title + L"…");
            const auto r = tweaks::apply_steps(backend, item.id, item.title, item.steps);
            TweakItemResult ir{ item.id, item.title, r.ok, static_cast<int>(r.changes.size()), r.already, r.error };
            if (r.ok) {
                for (const auto& c : r.changes)
                    log_change(c, L"Modificato");
                if (!r.changes.empty())
                    run.restart = stronger_restart(run.restart, item.restart);
            } else {
                log::error(L"Non applicata: " + item.title + L": " + r.error);
            }
            run.items.push_back(std::move(ir));
        };
        for (const auto* item : first)
            apply_item(*item);

        // Verified restore point (plan, 5.9).
        if (make_point) {
            run.restore_requested = true;
            const std::wstring drive = windows_drive();
            const auto protection = system_protection_on(drive);
            if (protection && !*protection) {
                run.restore_error = L"la Protezione sistema su " + drive + L" è spenta";
            } else {
                set_progress(L"Preparo il punto di ripristino…");
                const auto f = tweaks::apply_steps(backend, L"restore.frequency", frequency_title, { frequency });
                for (const auto& c : f.changes)
                    log_change(c, L"Modificato");
                if (!f.ok)
                    log::warning(L"Frequenza dei punti di ripristino non cambiata: " + f.error);
                set_progress(L"Creo il punto di ripristino (può volerci un minuto)…");
                const RestorePointResult rp = create_restore_point(request.title);
                log::info(L"Punto di ripristino: " + (rp.details.empty() ? std::wstring(L"nessun dettaglio") : rp.details));
                run.restore_verified = rp.verified;
                run.restore_error = rp.error;
            }
            if (run.restore_verified) {
                log::info(L"Punto di ripristino creato e verificato");
            } else {
                log::warning(L"Punto di ripristino non riuscito: " + run.restore_error);
                run.stopped_for_restore = true;
                finish(std::move(run));
                return;
            }
        }

        for (const auto* item : rest)
            apply_item(*item);
        finish(std::move(run));
    });
    return true;
}

bool TweakRunner::start_restart_explorer()
{
    if (!begin(false))
        return false;
    worker_ = std::jthread([this](std::stop_token) {
        set_progress(L"Riavvio Esplora file…");
        std::wstring details;
        const bool ok = restart_explorer(&details);
        log::info((ok ? L"Esplora file riavviato" : L"Esplora file non riavviato") + (details.empty() ? std::wstring() : L": " + details));
        set_progress({});
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

} // namespace md::ui
