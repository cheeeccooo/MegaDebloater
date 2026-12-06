#pragma once

// Texts of the steps to connect a Gmail box (plan, 5.8). They live in data/catalog.json, embedded in
// the exe; MegaDebloater_data\mail_guide.json, if present and valid, replaces them so the texts can
// follow Google's pages without a new build.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace md::mail {

inline constexpr const wchar_t* kGuideOverrideFile = L"mail_guide.json";

struct GuideLink {
    std::wstring label;
    std::wstring url;  // https pages of Google only
};

enum class GuideStepKind { Manual, Connect };

struct GuideStep {
    std::string id;
    GuideStepKind kind = GuideStepKind::Manual;
    std::wstring title;
    std::vector<std::wstring> text;
    std::vector<GuideLink> links;
};

struct Guide {
    std::wstring intro;
    std::vector<GuideStep> steps;
    std::wstring source;  // "incorporata" or the override path
};

// Accepts the whole catalog ({"mail_guide": {...}}) or the guide object alone.
std::optional<Guide> parse_guide(const std::string& json_text, std::wstring* error = nullptr);

// The catalog embedded in the exe (RCDATA "CATALOG"); empty when not available (tests).
std::string embedded_catalog();

// Override in the data folder if valid, else the embedded guide. `note` explains an override that
// was ignored.
std::optional<Guide> load_guide(const std::filesystem::path& data_root, std::wstring* note = nullptr);

} // namespace md::mail
