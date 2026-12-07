#pragma once

// Italian formatting of numbers, sizes, speeds, durations and dates. Pure, for tests
// (except the *_now helpers, which read the clock and the time zone).

#include <cstdint>
#include <string>

#include <windows.h>

namespace md::fmt {

std::wstring number(uint64_t n);                     // 4292 -> "4.292"
std::wstring decimal(double v, int decimals);        // 6.125, 2 -> "6,13"
std::wstring bytes(uint64_t n);                      // "931 GB", "6,13 GB", "512 MB" (binary units, as Windows)
std::wstring bits_per_second(uint64_t bps);          // "2,5 Gbps", "100 Mbps"
std::wstring duration_seconds(unsigned seconds);     // "Mai" for 0, "5 minuti", "1 ora e 30 minuti"
std::wstring date_ymd(const std::wstring& ymd);      // "2026-12-06" -> "6 dicembre 2026"; returned as is if malformed
std::wstring month_name(int month);                  // 1 -> "gennaio"

// "oggi alle 18:08", "ieri alle 9:05", "il 3 dicembre alle 9:05", "il 3 dicembre 2025 alle 9:05".
std::wstring when(const SYSTEMTIME& local, const SYSTEMTIME& now_local);

// Same, from UTC FILETIME ticks, with the current time zone and clock.
std::wstring when_utc_ticks(int64_t utc_ticks);
// "2026-12-06 18:08" in local time, from UTC FILETIME ticks.
std::wstring timestamp_utc_ticks(int64_t utc_ticks);
SYSTEMTIME local_time_of(int64_t utc_ticks);
int64_t now_utc_ticks();
// Ticks to add to UTC to get local time now (for day buckets).
int64_t local_offset_ticks();

} // namespace md::fmt
