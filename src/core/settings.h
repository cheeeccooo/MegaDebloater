#pragma once

// settings.json in the data folder (plan, 4 and 5.10). Only what the user chose: no defaults are
// written until something is changed.

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace md {

inline constexpr const wchar_t* kSettingsFileName = L"settings.json";

// A sender blocked in one box (plan, 5.8): IMAP cannot create Gmail filters, so the app remembers it
// and offers to move its new mails to the trash after each analysis.
struct BlockedSender {
    std::string account, email;
    bool operator==(const BlockedSender&) const = default;
};

struct Settings {
    // The Pulizia never touches these folders nor anything inside them (plan, 5.2).
    std::vector<std::filesystem::path> excluded_paths;
    // Categories of the Pulizia chosen (or not) when the page opens, where the user changed the
    // plan's default (plan, 5.10). Category id -> chosen.
    std::map<std::string, bool> cleanup_defaults;
    std::vector<BlockedSender> blocked_senders;
    // Salute: groups marked as fixed -> time of their last event then (UTC ticks).
    std::map<std::wstring, int64_t> health_resolved;
};

std::string settings_to_json(const Settings& s);
std::optional<Settings> settings_from_json(const std::string& text);

enum class SettingsLoad {
    Ok,        // read from the file
    Missing,   // no file yet: defaults
    Invalid,   // the file exists but cannot be read or understood: defaults, and the caller must not
               // run the cleanup (the excluded paths are unknown) nor overwrite the file silently
};

SettingsLoad load_settings(const std::filesystem::path& file, Settings& out, std::wstring* error = nullptr);
bool save_settings(const std::filesystem::path& file, const Settings& s, std::wstring* error = nullptr);

// Adds a path unless it (or a folder containing it) is already there. Returns false if nothing changed.
bool add_excluded_path(Settings& s, const std::filesystem::path& path);

} // namespace md
