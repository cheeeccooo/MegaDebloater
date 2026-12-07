#include "core/format.h"

#include <cmath>
#include <format>

namespace md::fmt {
namespace {

constexpr int64_t kTicksPerSecond = 10'000'000;

int64_t ticks_of(const FILETIME& f)
{
    return (static_cast<int64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}

FILETIME filetime_of(int64_t t)
{
    FILETIME f{};
    f.dwLowDateTime = static_cast<DWORD>(t & 0xFFFFFFFF);
    f.dwHighDateTime = static_cast<DWORD>(static_cast<uint64_t>(t) >> 32);
    return f;
}

// Days since 1601-01-01 of a calendar date, to compare dates across months and years.
int64_t day_number(const SYSTEMTIME& st)
{
    SYSTEMTIME d{};
    d.wYear = st.wYear;
    d.wMonth = st.wMonth;
    d.wDay = st.wDay;
    FILETIME f{};
    if (!SystemTimeToFileTime(&d, &f))
        return 0;
    return ticks_of(f) / (kTicksPerSecond * 86400);
}

} // namespace

std::wstring number(uint64_t n)
{
    std::wstring digits = std::to_wstring(n);
    std::wstring out;
    const size_t len = digits.size();
    for (size_t i = 0; i < len; ++i) {
        out += digits[i];
        const size_t rest = len - i - 1;
        if (rest > 0 && rest % 3 == 0)
            out += L'.';
    }
    return out;
}

std::wstring decimal(double v, int decimals)
{
    std::wstring s = std::format(L"{:.{}f}", v, decimals);
    const size_t dot = s.find(L'.');
    if (dot == std::wstring::npos)
        return s;
    // Thousands separator on the integer part, comma for decimals.
    const bool negative = !s.empty() && s[0] == L'-';
    const std::wstring int_part = s.substr(negative ? 1 : 0, dot - (negative ? 1 : 0));
    return (negative ? L"-" : L"") + number(std::stoull(int_part)) + L"," + s.substr(dot + 1);
}

std::wstring bytes(uint64_t n)
{
    static const wchar_t* units[] = { L"KB", L"MB", L"GB", L"TB", L"PB" };
    if (n < 1024)
        return std::format(L"{} byte", n);
    double v = static_cast<double>(n);
    int u = -1;
    while (v >= 1024.0 && u < 4) {
        v /= 1024.0;
        ++u;
    }
    if (v >= 999.5 && u < 4) { // "1.000 GB" reads worse than "0,98 TB"
        v /= 1024.0;
        ++u;
    }
    const int decimals = v < 10 ? 2 : (v < 100 ? 1 : 0);
    // Drop useless zeros: "16,00 GB" -> "16 GB".
    const double rounded = std::round(v);
    if (std::fabs(v - rounded) < 0.005 * (decimals == 2 ? 1 : 10))
        return std::format(L"{} {}", number(static_cast<uint64_t>(rounded)), units[u]);
    return decimal(v, decimals) + L" " + units[u];
}

std::wstring bits_per_second(uint64_t bps)
{
    if (bps >= 1'000'000'000ull) {
        const double g = bps / 1e9;
        return (std::fabs(g - std::round(g)) < 0.05 ? std::to_wstring(static_cast<int>(std::round(g))) : decimal(g, 1)) + L" Gbps";
    }
    if (bps >= 1'000'000ull)
        return std::format(L"{} Mbps", static_cast<uint64_t>(std::llround(bps / 1e6)));
    if (bps >= 1000ull)
        return std::format(L"{} kbps", bps / 1000);
    return std::format(L"{} bps", bps);
}

std::wstring duration_seconds(unsigned seconds)
{
    if (seconds == 0)
        return L"Mai";
    const unsigned minutes = (seconds + 30) / 60;
    if (minutes < 1)
        return std::format(L"{} secondi", seconds);
    const unsigned h = minutes / 60, m = minutes % 60;
    auto mins = [](unsigned v) { return v == 1 ? std::wstring(L"1 minuto") : std::format(L"{} minuti", v); };
    auto hours = [](unsigned v) { return v == 1 ? std::wstring(L"1 ora") : std::format(L"{} ore", v); };
    if (h == 0)
        return mins(m);
    if (m == 0)
        return hours(h);
    return hours(h) + L" e " + mins(m);
}

std::wstring month_name(int month)
{
    static const wchar_t* names[] = { L"gennaio", L"febbraio", L"marzo", L"aprile", L"maggio", L"giugno",
                                      L"luglio", L"agosto", L"settembre", L"ottobre", L"novembre", L"dicembre" };
    return month >= 1 && month <= 12 ? names[month - 1] : L"?";
}

std::wstring date_ymd(const std::wstring& ymd)
{
    if (ymd.size() != 10 || ymd[4] != L'-' || ymd[7] != L'-')
        return ymd;
    const int y = std::stoi(ymd.substr(0, 4));
    const int m = std::stoi(ymd.substr(5, 2));
    const int d = std::stoi(ymd.substr(8, 2));
    return std::format(L"{} {} {}", d, month_name(m), y);
}

std::wstring when(const SYSTEMTIME& t, const SYSTEMTIME& now)
{
    const std::wstring clock = std::format(L"{}:{:02}", t.wHour, t.wMinute);
    const int64_t diff = day_number(now) - day_number(t);
    if (diff == 0)
        return L"oggi alle " + clock;
    if (diff == 1)
        return L"ieri alle " + clock;
    if (t.wYear == now.wYear)
        return std::format(L"il {} {} alle {}", t.wDay, month_name(t.wMonth), clock);
    return std::format(L"il {} {} {} alle {}", t.wDay, month_name(t.wMonth), t.wYear, clock);
}

SYSTEMTIME local_time_of(int64_t utc_ticks)
{
    const FILETIME f = filetime_of(utc_ticks);
    SYSTEMTIME utc{}, local{};
    FileTimeToSystemTime(&f, &utc);
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
        return utc;
    return local;
}

int64_t now_utc_ticks()
{
    FILETIME f{};
    GetSystemTimeAsFileTime(&f);
    return ticks_of(f);
}

int64_t local_offset_ticks()
{
    const int64_t now = now_utc_ticks();
    const SYSTEMTIME local = local_time_of(now);
    FILETIME lf{};
    SystemTimeToFileTime(&local, &lf);
    // Round to whole minutes: the two clocks are read a few microseconds apart.
    const int64_t minute = kTicksPerSecond * 60;
    const int64_t diff = ticks_of(lf) - now;
    return (diff >= 0 ? (diff + minute / 2) : (diff - minute / 2)) / minute * minute;
}

std::wstring when_utc_ticks(int64_t utc_ticks)
{
    return when(local_time_of(utc_ticks), local_time_of(now_utc_ticks()));
}

std::wstring timestamp_utc_ticks(int64_t utc_ticks)
{
    const SYSTEMTIME t = local_time_of(utc_ticks);
    return std::format(L"{:04}-{:02}-{:02} {:02}:{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
}

} // namespace md::fmt
