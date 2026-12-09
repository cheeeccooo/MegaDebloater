#include "ui/monitor_runner.h"

#include "core/log.h"
#include "platform/fileops.h"
#include "platform/startup.h"
#include "platform/strings.h"
#include "ui/main_window.h"

#include <windows.h>

#include <format>

namespace md::ui {
namespace {

struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComScope()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

constexpr int64_t kUnixEpochTicks = 116444736000000000LL;
constexpr unsigned long long kFastMs = 2000, kSlowMs = 10000;
constexpr int64_t kClaudeTimeoutSeconds = 15 * 60;

int64_t unix_of(int64_t filetime)
{
    return (filetime - kUnixEpochTicks) / 10'000'000;
}

int64_t unix_now()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return unix_of(static_cast<int64_t>((static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime));
}

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(towlower(c));
    return s;
}

std::wstring tail_text(const std::filesystem::path& file, size_t max_bytes)
{
    std::string bytes;
    if (!read_file_bytes(file, bytes))
        return {};
    if (bytes.size() > max_bytes)
        bytes = bytes.substr(bytes.size() - max_bytes);
    std::wstring s = to_wide(bytes);
    while (!s.empty() && iswspace(s.back()))
        s.pop_back();
    return s;
}

} // namespace

MonitorRunner::MonitorRunner(std::filesystem::path data_root, bool persist) : data_root_(std::move(data_root)), persist_(persist)
{
    kb_ = monitor::load_knowledge(&kb_error_);
    if (!kb_)
        log::error(L"Monitor: " + kb_error_);
    ctx_.kb = kb_ ? &*kb_ : nullptr;
    ctx_.windir = windows_dir_lower();
    ctx_.profile = profile_dir_lower();
    ctx_.self_pid = GetCurrentProcessId();
    if (persist_) {
        load_history();
        load_claude_answer();
    }
}

MonitorRunner::~MonitorRunner()
{
    if (worker_.joinable()) {
        worker_.request_stop();
        wake_.notify_all();
        worker_.join();
    }
}

void MonitorRunner::start()
{
    if (worker_.joinable())
        return;
    worker_ = std::jthread([this](std::stop_token st) { loop(st); });
}

void MonitorRunner::loop(std::stop_token st)
{
    ComScope com;
    while (!st.stop_requested()) {
        read_once(true);
        check_claude();
        const bool visible = GetTickCount64() - visible_at_.load() < 3000;
        if (visible)
            MainWindow::request_redraw();
        std::unique_lock lock(wake_mutex_);
        wake_.wait_for(lock, st, std::chrono::milliseconds(visible ? kFastMs : kSlowMs), [] { return false; });
    }
    if (persist_)
        save_history();
}

void MonitorRunner::sample_now()
{
    ComScope com;
    read_once(false);
    Sleep(1000);
    read_once(false);
}

void MonitorRunner::set_visible()
{
    const unsigned long long before = visible_at_.exchange(GetTickCount64());
    // Coming back to the page after a while: a reading now, not at the end of the slow wait.
    if (GetTickCount64() - before > 3000)
        wake_.notify_all();
}

void MonitorRunner::refresh_context()
{
    context_requested_ = true;
    wake_.notify_all();
}

void MonitorRunner::update_context(bool force)
{
    const unsigned long long now = GetTickCount64();
    if (context_requested_.exchange(false))
        force = true;
    if (force || context_at_ == 0 || now - context_at_ > 60000) {
        context_at_ = now;
        ctx_.startup = read_startup_entries();
        ctx_.background_off = background_off_families();
    }
    if (force || tasks_at_ == 0 || now - tasks_at_ > 300000) {
        tasks_at_ = now;
        ctx_.tasks = read_task_actions();
    }
}

void MonitorRunner::read_once(bool keep_history)
{
    update_context(false);
    monitor::Sample s = reader_.read();
    // Description, company and signature of each program file, once (the signature only outside
    // the Windows folder: Windows' files are signed in its catalogs).
    for (const auto& p : s.processes) {
        if (p.path.empty())
            continue;
        const std::wstring key = lower(p.path);
        if (ctx_.facts.count(key))
            continue;
        const bool windows_file = !ctx_.windir.empty() && key.rfind(ctx_.windir + L"\\", 0) == 0;
        ctx_.facts[key] = read_file_facts(p.path, !windows_file);
    }
    auto groups = monitor::build_groups(s, previous_ ? &*previous_ : nullptr, ctx_);
    const int64_t now_unix = unix_of(s.at);
    if (keep_history && previous_) {
        history_.add(groups, static_cast<double>(s.at - previous_->at) / 1e7, s.cpus, now_unix);
        if (persist_ && (saved_at_ == 0 || GetTickCount64() - saved_at_ > 600000)) {
            if (saved_at_ != 0)
                save_history();
            saved_at_ = GetTickCount64();
        }
    }

    auto state = std::make_shared<MonitorState>();
    state->since_start = monitor::rank_since_start(groups, s.at, s.cpus);
    const auto old = this->state();
    // The history changes slowly: ranked again every 30 seconds.
    if (old && ranked_at_ != 0 && GetTickCount64() - ranked_at_ < 30000) {
        state->day = old->day;
        state->week = old->week;
        state->day_hours = old->day_hours;
        state->week_hours = old->week_hours;
    } else {
        ranked_at_ = GetTickCount64();
        history_.prune(now_unix);
        state->day = monitor::rank_history(history_, now_unix, 24, groups);
        state->week = monitor::rank_history(history_, now_unix, 24 * 7, groups);
        state->day_hours = history_.observed_seconds(now_unix, 24) / 3600.0;
        state->week_hours = history_.observed_seconds(now_unix, 24 * 7) / 3600.0;
    }
    state->history_since = history_.hours().empty() ? 0 : history_.hours().front().start;
    state->groups = std::move(groups);
    state->sample = s;
    {
        std::lock_guard lock(mutex_);
        state_ = std::move(state);
    }
    previous_ = std::move(s);
}

std::shared_ptr<const MonitorState> MonitorRunner::state() const
{
    std::lock_guard lock(mutex_);
    return state_;
}

void MonitorRunner::load_history()
{
    const auto file = data_root_ / L"monitor" / L"storico.json";
    std::string text;
    if (!read_file_bytes(file, text))
        return;
    std::wstring error;
    if (auto h = monitor::History::from_json(text, &error))
        history_ = std::move(*h);
    else
        log::warning(L"Monitor: " + error + L" (" + file.wstring() + L"): si riparte da zero");
}

void MonitorRunner::save_history()
{
    std::error_code ec;
    std::filesystem::create_directories(data_root_ / L"monitor", ec);
    std::wstring error;
    if (!write_file_atomically(data_root_ / L"monitor" / L"storico.json", history_.to_json(), &error))
        log::warning(L"Monitor: storico non salvato: " + error);
}

// ---------------------------------------------------------------- Claude

void MonitorRunner::claude_started()
{
    std::lock_guard lock(mutex_);
    claude_ = {};
    claude_.status = ClaudeJob::Status::Running;
    claude_.started_at = unix_now();
}

ClaudeJob MonitorRunner::claude_job() const
{
    std::lock_guard lock(mutex_);
    return claude_;
}

void MonitorRunner::forget_claude_answer()
{
    std::lock_guard lock(mutex_);
    if (claude_.status != ClaudeJob::Status::Running)
        claude_ = {};
}

void MonitorRunner::load_claude_answer()
{
    const auto file = claude_dir() / L"risposta.json";
    std::string text;
    if (!read_file_bytes(file, text) || text.empty())
        return;
    std::wstring error;
    if (auto a = monitor::parse_claude_answer(text, &error)) {
        std::error_code ec;
        const auto when = std::filesystem::last_write_time(file, ec);
        claude_.status = ClaudeJob::Status::Done;
        claude_.answer = std::move(a);
        if (!ec)
            claude_.finished_at = std::chrono::duration_cast<std::chrono::seconds>(
                                      std::chrono::clock_cast<std::chrono::system_clock>(when).time_since_epoch())
                                      .count();
    }
}

void MonitorRunner::check_claude()
{
    {
        std::lock_guard lock(mutex_);
        if (claude_.status != ClaudeJob::Status::Running)
            return;
    }
    const auto dir = claude_dir();
    std::error_code ec;
    const bool finished = std::filesystem::exists(dir / L"fine.txt", ec);
    ClaudeJob job = claude_job();
    if (!finished) {
        if (unix_now() - job.started_at > kClaudeTimeoutSeconds) {
            job.status = ClaudeJob::Status::Failed;
            job.error = L"Claude non ha finito in 15 minuti. Puoi riprovare, o premere «Parla con Claude» per vedere cosa succede.";
            job.finished_at = unix_now();
            log::warning(L"Monitor: analisi di Claude scaduta");
            std::lock_guard lock(mutex_);
            claude_ = std::move(job);
        }
        return;
    }
    std::string text;
    read_file_bytes(dir / L"risposta.json", text);
    std::wstring error;
    auto answer = text.empty() ? std::nullopt : monitor::parse_claude_answer(text, &error);
    job.finished_at = unix_now();
    if (answer) {
        job.status = ClaudeJob::Status::Done;
        job.answer = std::move(answer);
        log::info(std::format(L"Monitor: analisi di Claude pronta, {} consigli", job.answer->advice.size()));
    } else {
        job.status = ClaudeJob::Status::Failed;
        const std::wstring err = tail_text(dir / L"errori.txt", 1500);
        job.error = text.empty() ? L"Claude non ha risposto." : L"La risposta di Claude non si legge: " + error + L".";
        if (!err.empty())
            job.error += L" Messaggio: " + err;
        log::warning(L"Monitor: analisi di Claude non riuscita: " + job.error);
    }
    std::lock_guard lock(mutex_);
    claude_ = std::move(job);
    MainWindow::request_redraw();
}

std::string MonitorRunner::processes_markdown() const
{
    const auto s = state();
    if (!s || !kb_)
        return {};
    return monitor::processes_markdown(s->groups, *kb_, s->sample);
}

std::string MonitorRunner::history_markdown() const
{
    const auto s = state();
    if (!s)
        return {};
    return monitor::history_markdown(s->since_start, s->day, s->week, s->day_hours, s->week_hours);
}

} // namespace md::ui
