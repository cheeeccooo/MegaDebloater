#include "ui/space_runner.h"

#include "core/format.h"
#include "core/log.h"
#include "ui/main_window.h"

#include <format>

namespace md::ui {

SpaceRunner::~SpaceRunner()
{
    cancel_ = true;
    if (worker_.joinable())
        worker_.join();
}

bool SpaceRunner::start_scan(const std::wstring& drive)
{
    bool expected = false;
    if (!busy_.compare_exchange_strong(expected, true))
        return false;
    if (worker_.joinable())
        worker_.join();
    cancel_ = false;
    {
        std::lock_guard lock(mutex_);
        scanning_ = drive;
        progress_ = L"Leggo le cartelle di " + drive + L"…";
    }
    worker_ = std::jthread([this, drive](std::stop_token) {
        const int64_t start = fmt::now_utc_ticks();
        auto r = std::make_shared<SpaceResult>();
        r->drive = drive;
        r->scan = scan_space(drive + L"\\", &cancel_, [this, drive](uint64_t files, uint64_t bytes) {
            {
                std::lock_guard lock(mutex_);
                progress_ = std::format(L"Leggo le cartelle di {}… {} file, {}", drive, fmt::number(files), fmt::bytes(bytes));
            }
            MainWindow::request_redraw();
        });
        r->scanned_at = fmt::now_utc_ticks();
        log::info(std::format(L"Spazio: {} letto in {} s: {} file, {}, {} cartelle non leggibili{}", drive, (r->scanned_at - start) / 10'000'000,
                              fmt::number(r->scan.root.files), fmt::bytes(r->scan.root.bytes), r->scan.root.skipped,
                              r->scan.cancelled ? L" (interrotto)" : L""));
        {
            std::lock_guard lock(mutex_);
            if (!r->scan.cancelled)
                results_[drive] = std::move(r);
            scanning_.clear();
            progress_.clear();
        }
        busy_ = false;
        MainWindow::request_redraw();
    });
    return true;
}

std::wstring SpaceRunner::scanning() const
{
    std::lock_guard lock(mutex_);
    return scanning_;
}

std::wstring SpaceRunner::progress() const
{
    std::lock_guard lock(mutex_);
    return progress_;
}

std::shared_ptr<const SpaceResult> SpaceRunner::result(const std::wstring& drive) const
{
    std::lock_guard lock(mutex_);
    const auto it = results_.find(drive);
    return it == results_.end() ? nullptr : it->second;
}

void SpaceRunner::set_result(std::shared_ptr<const SpaceResult> r)
{
    std::lock_guard lock(mutex_);
    results_[r->drive] = std::move(r);
}

} // namespace md::ui
