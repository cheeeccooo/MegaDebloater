#include "ui/cleanup_runner.h"

#include "core/format.h"
#include "core/log.h"
#include "ui/main_window.h"

#include <objbase.h>

#include <format>

namespace md::ui {
namespace {

// The shell functions of the recycle bin want COM on the thread.
struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~ComScope()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

} // namespace

CleanupRunner::CleanupRunner(CleanupPaths paths) : paths_(std::move(paths)) {}

CleanupRunner::~CleanupRunner()
{
    cancel_ = true;
    if (worker_.joinable())
        worker_.join();
}

bool CleanupRunner::begin(bool cleaning)
{
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true))
        return false;
    if (worker_.joinable())
        worker_.join(); // the previous worker has finished (busy_ was false)
    cancel_ = false;
    cleaning_ = cleaning;
    return true;
}

bool CleanupRunner::start_scan(std::vector<std::filesystem::path> excluded)
{
    if (!begin(false))
        return false;
    worker_ = std::jthread([this, excluded = std::move(excluded)](std::stop_token) {
        ComScope com;
        scan_now(excluded);
        set_progress({});
        busy_ = false;
        publish();
    });
    return true;
}

void CleanupRunner::scan_now(const std::vector<std::filesystem::path>& excluded)
{
    const ULONGLONG start = GetTickCount64();
    auto s = std::make_shared<CleanupScan>(scan_cleanup(paths_, excluded, &cancel_, [this](const std::wstring& step) { set_progress(step); }));
    log::info(std::format(L"Pulizia: calcolo finito in {} ms, {} voci, {} da togliere, Cestino {}", GetTickCount64() - start,
                          s->categories.size(), fmt::bytes(s->total_bytes()), fmt::bytes(s->recycle_bin.bytes)));
    {
        std::lock_guard lock(mutex_);
        scan_ = std::move(s);
    }
    publish();
}

bool CleanupRunner::start_clean(std::vector<std::wstring> ids, std::vector<std::filesystem::path> excluded,
                                std::filesystem::path history_file)
{
    const auto current = scan();
    if (!current || !begin(true))
        return false;
    worker_ = std::jthread([this, current, ids = std::move(ids), excluded = std::move(excluded),
                            history_file = std::move(history_file)](std::stop_token) {
        ComScope com;
        CleanupRun run;
        run.started = fmt::now_utc_ticks();
        run.free_before = volume_free_bytes(paths_.system_drive);
        log::info(std::format(L"Pulizia: inizio, {} voci confermate. Spazio libero su {} {}", ids.size(),
                              drive_of(paths_.system_drive), fmt::bytes(run.free_before)));
        for (const auto& c : excluded)
            log::info(L"Pulizia: percorso escluso " + c.wstring());
        for (const auto& id : ids) {
            const CleanupCategory* c = current->find(id);
            if (!c)
                continue;
            if (cancel_) {
                run.cancelled = true;
                break;
            }
            set_progress(c->title + L"…");
            run.results.push_back(run_category(*c, excluded, &cancel_, [&](const std::wstring& text) { set_progress(c->title + L" · " + text); }));
        }
        run.cancelled = run.cancelled || cancel_;
        run.finished = fmt::now_utc_ticks();
        run.free_after = volume_free_bytes(paths_.system_drive);
        const HistoryEntry entry = history_entry_for(run);
        log::info(std::format(L"Pulizia: fine. {}{}. {} Byte esatti: {} prima, {} dopo.", entry.summary,
                              run.cancelled ? L" (interrotta)" : L"",
                              free_space_change(drive_of(paths_.system_drive), run.free_before, run.free_after), run.free_before,
                              run.free_after));
        finish_run(std::move(run), entry, history_file);
        cleaning_ = false;
        cancel_ = false;
        scan_now(excluded);
        set_progress({});
        busy_ = false;
        publish();
    });
    return true;
}

bool CleanupRunner::start_empty_recycle_bin(std::vector<std::filesystem::path> excluded, std::filesystem::path history_file)
{
    if (!begin(true))
        return false;
    worker_ = std::jthread([this, excluded = std::move(excluded), history_file = std::move(history_file)](std::stop_token) {
        ComScope com;
        set_progress(L"Svuoto il Cestino…");
        CleanupRun run;
        run.started = fmt::now_utc_ticks();
        run.free_before = volume_free_bytes(paths_.system_drive);
        run.results.push_back(empty_recycle_bin());
        run.finished = fmt::now_utc_ticks();
        run.free_after = volume_free_bytes(paths_.system_drive);
        HistoryEntry entry = history_entry_for(run);
        entry.section = L"cestino";
        entry.title = L"Cestino svuotato";
        finish_run(std::move(run), entry, history_file);
        cleaning_ = false;
        scan_now(excluded);
        set_progress({});
        busy_ = false;
        publish();
    });
    return true;
}

void CleanupRunner::finish_run(CleanupRun run, const HistoryEntry& entry, const std::filesystem::path& history_file)
{
    std::wstring error, note;
    if (!history_file.empty()) {
        if (append_history(history_file, entry, &error, &note))
            log::info(L"Cronologia aggiornata: " + entry.title + L" · " + entry.summary);
        else
            log::error(L"Non riesco a scrivere la cronologia: " + error);
        if (!note.empty())
            log::warning(L"Cronologia: " + note);
    }
    {
        std::lock_guard lock(mutex_);
        last_run_ = std::make_shared<const CleanupRun>(std::move(run));
    }
    ++runs_finished_;
    publish();
}

std::wstring CleanupRunner::progress() const
{
    std::lock_guard lock(mutex_);
    return progress_;
}

std::shared_ptr<const CleanupScan> CleanupRunner::scan() const
{
    std::lock_guard lock(mutex_);
    return scan_;
}

std::shared_ptr<const CleanupRun> CleanupRunner::last_run() const
{
    std::lock_guard lock(mutex_);
    return last_run_;
}

void CleanupRunner::set_scan(std::shared_ptr<const CleanupScan> scan)
{
    {
        std::lock_guard lock(mutex_);
        scan_ = std::move(scan);
    }
    publish();
}

void CleanupRunner::set_progress(const std::wstring& text)
{
    {
        std::lock_guard lock(mutex_);
        progress_ = text;
    }
    MainWindow::request_redraw();
}

void CleanupRunner::publish()
{
    ++generation_;
    MainWindow::request_redraw();
}

} // namespace md::ui
