#pragma once

#include "core/reference.h"
#include "platform/elevation.h"

#include <filesystem>
#include <optional>
#include <set>
#include <string>

namespace md::ui {

enum class Section { Overview, Cleanup, Space, Programs, Health, Mail, Setup, History, Settings };
inline constexpr int kSectionCount = 9;

// ASCII name of a section, used for screenshot file names ("panoramica", "primo-avvio"...).
const char* section_slug(Section s);

// Facts gathered at startup and shown in Settings.
struct StartupInfo {
    std::wstring version;
    std::wstring windows;
    std::filesystem::path data_dir;
    std::filesystem::path log_file;
    bool elevated = false;
    AccountInfo account;
};

class AnalysisRunner;

// Sidebar + current page. Pure UI: draws one frame per call.
class AppShell {
public:
    AppShell(StartupInfo info, AnalysisRunner& analysis);
    void draw();
    void select(Section s) { current_ = s; }
    // For --screenshot: open the first group of each page so the captures show the details too.
    void expand_examples();

private:
    void draw_sidebar();
    void draw_content();
    void draw_account_banner();
    void draw_placeholder_page();
    void draw_settings_page();

    // Pages with data (page_overview.cpp, page_health.cpp, page_setup.cpp).
    void draw_overview_page();
    void draw_health_page();
    void draw_setup_page();
    // Title, "Ultima analisi: ..." and the button to run it again. Returns false while there is no result yet.
    bool draw_analysis_header(const char* title, const std::string& summary, const char* button = "Analizza di nuovo");
    void draw_check_groups(const std::vector<CheckGroup>& groups, const char* id_prefix);
    void draw_reference_card();
    void save_reference_now();
    void compare_with_reference();
    std::filesystem::path reference_path() const;

    bool is_expanded(const std::string& id) const { return expanded_.count(id) != 0; }
    void toggle(const std::string& id);

    StartupInfo info_;
    AnalysisRunner& analysis_;
    Section current_ = Section::Overview;
    int health_tab_ = 0;
    int setup_tab_ = 0;
    std::set<std::string> expanded_;

    // Reference (Primo avvio).
    std::optional<ReferenceComparison> comparison_;
    std::optional<Reference> compared_reference_;
    unsigned comparison_generation_ = 0;
    std::wstring reference_message_;
    bool reference_message_ok_ = true;
    bool confirm_replace_ = false;
    int64_t existing_reference_time_ = 0;
};

} // namespace md::ui
