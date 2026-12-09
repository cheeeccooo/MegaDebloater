#include "core/monitor_history.h"

#include "core/format.h"
#include "platform/strings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

namespace md::monitor {
namespace {

using json = nlohmann::json;

constexpr int kFormat = 1;

// What is worth keeping for an hour: the rest is noise and would only make the file big.
bool worth_keeping(const HourStats& s, double hour_seconds)
{
    const double avg_mb = s.samples ? s.mem_mb_sum / s.samples : 0;
    return s.cpu_seconds >= 0.5 || avg_mb >= 40 || s.io_mb >= 5 || (hour_seconds > 0 && s.cpu_seconds / hour_seconds >= 0.001);
}

void sort_by_score(std::vector<Contributor>& v)
{
    std::sort(v.begin(), v.end(), [](const Contributor& a, const Contributor& b) {
        if (a.score != b.score)
            return a.score > b.score;
        return a.key < b.key;
    });
}

std::wstring cell(std::wstring s)
{
    for (auto& c : s)
        if (c == L'|' || c == L'\n' || c == L'\r')
            c = L' ';
    return s;
}

} // namespace

void History::add(const std::vector<Group>& groups, double seconds, unsigned cpus, int64_t now_unix)
{
    if (seconds <= 0 || seconds > 600)
        return;  // the PC slept or the clock jumped: not a real interval
    cpus_ = std::max(1u, cpus);
    const int64_t start = now_unix - now_unix % 3600;
    if (hours_.empty() || hours_.back().start != start) {
        if (!hours_.empty() && hours_.back().start > start)
            return;  // clock moved back: ignore until it catches up
        // Drop the noise of the hour that just ended.
        if (!hours_.empty()) {
            Hour& last = hours_.back();
            for (auto it = last.groups.begin(); it != last.groups.end();)
                it = worth_keeping(it->second, last.seconds) ? std::next(it) : last.groups.erase(it);
        }
        hours_.push_back({ start, 0, 0, {} });
    }
    Hour& h = hours_.back();
    h.samples += 1;
    h.seconds += seconds;
    for (const auto& g : groups) {
        if (g.kind == Kind::Essential || g.self)
            continue;
        HourStats& s = h.groups[g.key];
        s.cpu_seconds += g.cpu / 100.0 * cpus_ * seconds;
        const double mb = static_cast<double>(g.private_bytes) / (1024.0 * 1024.0);
        s.mem_mb_sum += mb;
        s.mem_mb_peak = std::max(s.mem_mb_peak, mb);
        s.io_mb += g.io_per_second * seconds / (1024.0 * 1024.0);
        s.samples += 1;
        if (g.has_window)
            s.window_samples += 1;
        titles[g.key] = g.title;
        kinds[g.key] = g.kind;
        known_ids[g.key] = g.known_id;
    }
}

void History::prune(int64_t now_unix, int days)
{
    const int64_t oldest = now_unix - static_cast<int64_t>(days) * 86400;
    hours_.erase(std::remove_if(hours_.begin(), hours_.end(), [&](const Hour& h) { return h.start < oldest; }), hours_.end());
    std::set<std::wstring> used;
    for (const auto& h : hours_)
        for (const auto& [k, s] : h.groups)
            used.insert(k);
    for (auto* m : { &titles, &known_ids })
        for (auto it = m->begin(); it != m->end();)
            it = used.count(it->first) ? std::next(it) : m->erase(it);
    for (auto it = kinds.begin(); it != kinds.end();)
        it = used.count(it->first) ? std::next(it) : kinds.erase(it);
}

double History::observed_seconds(int64_t now_unix, int hours_back) const
{
    const int64_t from = now_unix - static_cast<int64_t>(hours_back) * 3600;
    double total = 0;
    for (const auto& h : hours_)
        if (h.start + 3600 > from)
            total += h.seconds;
    return total;
}

std::string History::to_json() const
{
    json j;
    j["format"] = kFormat;
    j["cpus"] = cpus_;
    json hours = json::array();
    for (const auto& h : hours_) {
        json groups = json::object();
        for (const auto& [k, s] : h.groups) {
            if (!worth_keeping(s, h.seconds))
                continue;
            auto r = [](double v) { return std::round(v * 100) / 100; };
            groups[to_utf8(k)] = json::array({ r(s.cpu_seconds), r(s.mem_mb_sum), r(s.mem_mb_peak), r(s.io_mb), s.samples, s.window_samples });
        }
        hours.push_back({ { "t", h.start }, { "n", h.samples }, { "s", std::round(h.seconds) }, { "g", std::move(groups) } });
    }
    j["hours"] = std::move(hours);
    json names = json::object();
    for (const auto& [k, t] : titles) {
        const auto kind = kinds.find(k);
        const auto known = known_ids.find(k);
        names[to_utf8(k)] = { { "title", to_utf8(t) },
                              { "kind", kind_slug(kind == kinds.end() ? Kind::Unknown : kind->second) },
                              { "known", known == known_ids.end() ? "" : to_utf8(known->second) } };
    }
    j["names"] = std::move(names);
    return j.dump(1, ' ', false, json::error_handler_t::replace) + "\n";
}

std::optional<History> History::from_json(const std::string& text, std::wstring* error)
{
    auto fail = [&](const std::wstring& why) -> std::optional<History> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("format", 0) != kFormat || !j.contains("hours") || !j["hours"].is_array())
        return fail(L"storico del Monitor non leggibile");
    History h;
    h.cpus_ = std::max(1u, j.value("cpus", 1u));
    int64_t last = INT64_MIN;
    for (const auto& o : j["hours"]) {
        if (!o.is_object() || !o.contains("t") || !o["t"].is_number_integer())
            return fail(L"ora non valida nello storico del Monitor");
        Hour hour;
        hour.start = o["t"].get<int64_t>();
        if (hour.start <= last || hour.start % 3600 != 0)
            return fail(L"ore non in ordine nello storico del Monitor");
        last = hour.start;
        hour.samples = o.value("n", 0);
        hour.seconds = o.value("s", 0.0);
        if (const auto g = o.find("g"); g != o.end() && g->is_object())
            for (const auto& [k, v] : g->items()) {
                if (!v.is_array() || v.size() != 6 || !std::all_of(v.begin(), v.end(), [](const json& x) { return x.is_number(); }))
                    return fail(L"valori non validi nello storico del Monitor");
                HourStats s{ v[0].get<double>(), v[1].get<double>(), v[2].get<double>(), v[3].get<double>(), v[4].get<int>(), v[5].get<int>() };
                hour.groups[to_wide(k)] = s;
            }
        h.hours_.push_back(std::move(hour));
    }
    if (const auto names = j.find("names"); names != j.end() && names->is_object())
        for (const auto& [k, v] : names->items()) {
            if (!v.is_object())
                continue;
            const std::wstring key = to_wide(k);
            h.titles[key] = to_wide(v.value("title", std::string()));
            h.kinds[key] = kind_from_slug(v.value("kind", std::string())).value_or(Kind::Unknown);
            h.known_ids[key] = to_wide(v.value("known", std::string()));
        }
    return h;
}

double contributor_score(double cpu_avg, double mem_avg_mb, double io_mb_per_hour, double background)
{
    // 1% of CPU on average ≈ 250 MB of memory ≈ 500 MB of disk per hour.
    const double raw = cpu_avg * 4.0 + mem_avg_mb / 62.5 + io_mb_per_hour / 125.0;
    return raw * (0.5 + 0.5 * std::clamp(background, 0.0, 1.0));
}

std::vector<Contributor> rank_since_start(const std::vector<Group>& groups, int64_t now, unsigned cpus)
{
    std::vector<Contributor> out;
    for (const auto& g : groups) {
        if (g.kind == Kind::Essential || g.self || g.oldest_created <= 0 || now <= g.oldest_created)
            continue;
        const double alive = static_cast<double>(now - g.oldest_created);  // 100 ns ticks
        Contributor c;
        c.key = g.key;
        c.title = g.title;
        c.known_id = g.known_id;
        c.kind = g.kind;
        c.cpu_avg = static_cast<double>(g.cpu_total_100ns) * 100.0 / (alive * std::max(1u, cpus));
        c.mem_avg_mb = c.mem_peak_mb = static_cast<double>(g.private_bytes) / (1024.0 * 1024.0);
        c.io_mb = static_cast<double>(g.io_total) / (1024.0 * 1024.0);
        c.presence = 1;
        c.background = g.has_window ? 0 : 1;
        c.running_now = true;
        const double hours = std::max(alive / 36e9, 0.25);
        c.score = contributor_score(c.cpu_avg, c.mem_avg_mb, c.io_mb / hours, c.background);
        out.push_back(std::move(c));
    }
    sort_by_score(out);
    return out;
}

std::vector<Contributor> rank_history(const History& h, int64_t now_unix, int hours_back, const std::vector<Group>& current)
{
    const int64_t from = now_unix - static_cast<int64_t>(hours_back) * 3600;
    std::map<std::wstring, HourStats> acc;
    double observed = 0;
    for (const auto& hour : h.hours()) {
        if (hour.start + 3600 <= from)
            continue;
        observed += hour.seconds;
        for (const auto& [k, s] : hour.groups) {
            HourStats& a = acc[k];
            a.cpu_seconds += s.cpu_seconds;
            a.mem_mb_sum += s.mem_mb_sum;
            a.mem_mb_peak = std::max(a.mem_mb_peak, s.mem_mb_peak);
            a.io_mb += s.io_mb;
            a.samples += s.samples;
            a.window_samples += s.window_samples;
        }
    }
    std::vector<Contributor> out;
    if (observed <= 0)
        return out;
    int total_samples = 0;
    for (const auto& hour : h.hours())
        if (hour.start + 3600 > from)
            total_samples += hour.samples;
    std::map<std::wstring, const Group*> now;
    for (const auto& g : current)
        now[g.key] = &g;
    for (const auto& [k, s] : acc) {
        if (s.samples == 0)
            continue;
        Contributor c;
        c.key = k;
        const auto g = now.find(k);
        c.running_now = g != now.end();
        if (c.running_now) {
            c.title = g->second->title;
            c.kind = g->second->kind;
            c.known_id = g->second->known_id;
        } else {
            const auto t = h.titles.find(k);
            const auto kind = h.kinds.find(k);
            const auto known = h.known_ids.find(k);
            c.title = t != h.titles.end() ? t->second : k;
            c.kind = kind != h.kinds.end() ? kind->second : Kind::Unknown;
            c.known_id = known != h.known_ids.end() ? known->second : L"";
        }
        if (c.kind == Kind::Essential)
            continue;
        c.cpu_avg = s.cpu_seconds * 100.0 / (observed * h.cpus());
        c.mem_avg_mb = s.mem_mb_sum / s.samples;
        c.mem_peak_mb = s.mem_mb_peak;
        c.io_mb = s.io_mb;
        c.presence = total_samples ? std::min(1.0, static_cast<double>(s.samples) / total_samples) : 0;
        c.background = 1.0 - static_cast<double>(s.window_samples) / s.samples;
        // Memory counts for the time it was there.
        c.score = contributor_score(c.cpu_avg, c.mem_avg_mb * c.presence, c.io_mb / std::max(observed / 3600.0, 0.25), c.background);
        out.push_back(std::move(c));
    }
    sort_by_score(out);
    return out;
}

std::string history_markdown(const std::vector<Contributor>& since_start, const std::vector<Contributor>& day,
                             const std::vector<Contributor>& week, double day_hours, double week_hours)
{
    std::wstring o = L"# Cosa pesa di più sul PC\n\n";
    o += L"Calcolato da MegaDebloater. «CPU media»: percentuale di tutto il PC, in media sul periodo. «Fuori finestra»: quota del "
         L"tempo in cui non aveva finestre aperte (lavoro in background). I processi essenziali di Windows non compaiono.\n\n";
    auto table = [&](const wchar_t* title, const std::vector<Contributor>& list, const std::wstring& note) {
        o += std::wstring(L"## ") + title + L"\n\n" + note + L"\n\n";
        if (list.empty()) {
            o += L"Nessun dato.\n\n";
            return;
        }
        o += L"| # | Chiave | Nome | Classe | CPU media % | Memoria media | Picco | Disco | Presenza | Fuori finestra | In esecuzione ora |\n";
        o += L"|---|---|---|---|---|---|---|---|---|---|---|\n";
        int n = 0;
        for (const auto& c : list) {
            if (++n > 40)
                break;
            o += std::format(L"| {} | {} | {} | {} | {} | {} | {} | {} | {}% | {}% | {} |\n", n, cell(c.key), cell(c.title), kind_text(c.kind),
                             fmt::decimal(c.cpu_avg, 2), fmt::bytes(static_cast<uint64_t>(c.mem_avg_mb * 1048576)),
                             fmt::bytes(static_cast<uint64_t>(c.mem_peak_mb * 1048576)), fmt::bytes(static_cast<uint64_t>(c.io_mb * 1048576)),
                             static_cast<int>(std::lround(c.presence * 100)), static_cast<int>(std::lround(c.background * 100)),
                             c.running_now ? L"sì" : L"no");
        }
        o += L"\n";
    };
    table(L"Da quando è partito ogni processo", since_start, L"Contatori di Windows dall'avvio di ciascun processo (di solito dall'accensione del PC).");
    table(L"Ultime 24 ore", day, std::format(L"Storico dell'app: osservate {} ore (solo mentre MegaDebloater era aperto).", fmt::decimal(day_hours, 1)));
    table(L"Ultimi 7 giorni", week, std::format(L"Storico dell'app: osservate {} ore (solo mentre MegaDebloater era aperto).", fmt::decimal(week_hours, 1)));
    return to_utf8(o);
}

} // namespace md::monitor
