#pragma once

// history.json in the data folder: every action of the app (plan, 5.9). In M2 only the cleanup,
// which cannot be undone; M4 adds the snapshots of the tweaks.

#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace md {

inline constexpr const wchar_t* kHistoryFileName = L"history.json";

struct HistoryItem {
    std::wstring title;        // "File temporanei"
    std::wstring detail;       // "1.234 file · 12 saltati perché in uso"
    uint64_t freed_bytes = 0;
    bool ok = true;            // false: failed or skipped
};

struct HistoryEntry {
    int64_t time = 0;          // UTC ticks (FILETIME)
    std::wstring section;      // "pulizia", "cestino"
    std::wstring title;        // "Pulizia"
    std::wstring summary;      // "Liberati 6,13 GB · 23 file saltati perché in uso o protetti"
    uint64_t freed_bytes = 0;
    uint64_t skipped_files = 0;
    // Free space of the system drive before and after: the check that the numbers add up.
    uint64_t free_before = 0, free_after = 0;
    std::vector<HistoryItem> items;
};

std::string history_to_json(const std::vector<HistoryEntry>& entries);
std::optional<std::vector<HistoryEntry>> history_from_json(const std::string& text);

// Oldest first. A missing file is an empty history (true); an unreadable one gives false.
bool load_history(const std::filesystem::path& file, std::vector<HistoryEntry>& out, std::wstring* error = nullptr);

// Reads the file, adds the entry and writes it back. An unreadable file is never overwritten: it is
// renamed history.illeggibile-<time>.json and a new history starts (the new name goes in *note).
bool append_history(const std::filesystem::path& file, const HistoryEntry& entry, std::wstring* error = nullptr,
                    std::wstring* note = nullptr);

// Latest entry of these sections, if any.
const HistoryEntry* last_entry(const std::vector<HistoryEntry>& entries, std::initializer_list<std::wstring_view> sections);

} // namespace md
