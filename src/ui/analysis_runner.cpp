#include "ui/analysis_runner.h"

#include "core/collect.h"
#include "core/log.h"
#include "platform/wmi.h"
#include "ui/main_window.h"

#include <windows.h>
#include <objbase.h>

#include <format>

namespace md::ui {
namespace {

void log_analysis(const SystemSnapshot& s, ULONGLONG ms)
{
    std::wstring steps;
    for (const auto& [name, t] : s.timings_ms)
        steps += std::format(L"{}{} {} ms", steps.empty() ? L"" : L", ", name, t);
    log::info(std::format(L"Analisi completata in {} ms ({})", ms, steps));
    for (const auto& n : s.notes)
        log::warning(L"Analisi: " + n);
}

} // namespace

AnalysisRunner::~AnalysisRunner()
{
    cancel_ = true;
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
}

bool AnalysisRunner::start()
{
    if (running_.exchange(true))
        return false;
    if (worker_.joinable())
        worker_.join(); // previous run, already finished
    cancel_ = false;
    set_progress(L"Inizio dell'analisi…");
    worker_ = std::jthread([this](std::stop_token stop) { work(stop); });
    return true;
}

std::wstring AnalysisRunner::progress() const
{
    std::lock_guard lock(mutex_);
    return progress_;
}

std::shared_ptr<const Analysis> AnalysisRunner::result() const
{
    std::lock_guard lock(mutex_);
    return result_;
}

void AnalysisRunner::set_result(std::shared_ptr<const Analysis> analysis)
{
    publish(std::move(analysis));
}

void AnalysisRunner::publish(std::shared_ptr<const Analysis> analysis)
{
    {
        std::lock_guard lock(mutex_);
        result_ = std::move(analysis);
    }
    ++generation_;
    MainWindow::request_redraw();
}

void AnalysisRunner::set_progress(const std::wstring& text)
{
    {
        std::lock_guard lock(mutex_);
        progress_ = text;
    }
    MainWindow::request_redraw();
}

void AnalysisRunner::work(std::stop_token stop)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const ULONGLONG start = GetTickCount64();
    log::info(L"Analisi del PC avviata (sola lettura)");

    CollectOptions options;
    options.measure_space = false;
    options.cancel = &cancel_;
    options.on_step = [this](const std::wstring& text) { set_progress(text); };

    std::map<std::wstring, int64_t> marks;
    {
        std::lock_guard lock(mutex_);
        marks = marks_;
    }
    auto first = std::make_shared<Analysis>(analyze(collect_snapshot(options), marks));
    publish(first);

    if (!stop.stop_requested()) {
        measuring_space_ = true;
        MainWindow::request_redraw();
        SystemSnapshot with_space = first->snapshot;
        measure_space(with_space, options);
        auto second = std::make_shared<Analysis>(*first);
        second->snapshot = std::move(with_space);
        measuring_space_ = false;
        if (!stop.stop_requested())
            publish(std::move(second));
        log_analysis(result()->snapshot, GetTickCount64() - start);
    }

    wmi_release_thread_cache();
    if (SUCCEEDED(com))
        CoUninitialize();
    set_progress(L"");
    running_ = false;
    MainWindow::request_redraw();
}

void AnalysisRunner::set_health_marks(std::map<std::wstring, int64_t> marks)
{
    std::lock_guard lock(mutex_);
    marks_ = std::move(marks);
}

void AnalysisRunner::reclassify(std::map<std::wstring, int64_t> marks)
{
    set_health_marks(marks);
    const auto current = result();
    if (!current)
        return;
    auto again = std::make_shared<Analysis>(*current);
    again->health = classify_events(again->snapshot.events, health_context(again->snapshot, marks));
    publish(std::move(again));
}

std::shared_ptr<const Analysis> run_analysis_now()
{
    CollectOptions options;
    options.measure_space = true;
    auto a = std::make_shared<Analysis>(analyze(collect_snapshot(options)));
    wmi_release_thread_cache();
    return a;
}

} // namespace md::ui
