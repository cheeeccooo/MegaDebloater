#pragma once

// "Salva come riferimento" / "Confronta col riferimento" (plan, 5.6): the values of the checks
// on this PC, saved in MegaDebloater_data\reference.json and compared later.

#include "core/checks.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace md {

inline constexpr const wchar_t* kReferenceFileName = L"reference.json";

struct ReferenceItem {
    std::wstring id, group, title, value;
};

struct Reference {
    int64_t saved_at = 0;  // UTC ticks
    std::wstring app_version;
    std::wstring machine_id, manufacturer, model, board, computer_name;
    std::vector<ReferenceItem> items;
};

struct ReferenceDifference {
    std::wstring group, title, before, after;  // after empty = no longer found
};

struct ReferenceComparison {
    bool same_pc = true;
    std::vector<ReferenceDifference> differences;
    int compared = 0;  // values compared
};

// Reference from the current checks: only items with a non-empty reference value.
Reference make_reference(const SystemSnapshot& s, const std::vector<CheckGroup>& setup);

// JSON (UTF-8) round trip. parse returns nullopt if the text is not a reference file.
std::string reference_to_json(const Reference& r);
std::optional<Reference> reference_from_json(const std::string& json);

// Same PC: same SMBIOS UUID when both have one, otherwise same board and model.
bool is_same_pc(const Reference& r, const SystemSnapshot& s);

// Differences between the saved reference and the current checks. Values that cannot be read
// now (empty reference value, e.g. a network cable unplugged) are not differences; items missing
// now are (a GPU, a disk, a monitor or a RAM module no longer found).
ReferenceComparison compare_reference(const Reference& r, const SystemSnapshot& s, const std::vector<CheckGroup>& setup);

// File helpers. save writes to a temporary file and renames it, so a crash never leaves half a file.
std::optional<Reference> load_reference(const std::filesystem::path& file, std::wstring* error = nullptr);
bool save_reference(const std::filesystem::path& file, const Reference& r, std::wstring* error = nullptr);

} // namespace md
