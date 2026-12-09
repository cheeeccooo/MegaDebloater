#pragma once

#include "core/cleanup.h"
#include "core/health.h"
#include "core/reference.h"
#include "core/settings.h"
#include "core/mail/guide.h"
#include "core/tweaks/catalog.h"
#include "core/tweaks/settings_reference.h"
#include "core/tweaks/setup_actions.h"
#include "ui/mail_runner.h"
#include "ui/monitor_runner.h"
#include "ui/programs_runner.h"
#include "ui/space_runner.h"
#include "ui/tweak_runner.h"
#include "platform/elevation.h"

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace md::ui {

enum class Section { Overview, Cleanup, Space, Programs, Health, Mail, System, Debloat, Monitor, Settings };
inline constexpr int kSectionCount = 10;

// ASCII name of a section, used for screenshot file names ("panoramica", "sistema"...).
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
class CleanupRunner;

// Sidebar + current page. Pure UI: draws one frame per call.
class AppShell {
public:
    AppShell(StartupInfo info, AnalysisRunner& analysis, CleanupRunner& cleanup, CleanupPaths cleanup_paths, MailRunner& mail,
             TweakRunner& tweaks, ProgramsRunner& programs, SpaceRunner& space);
    void draw();
    void select(Section s) { current_ = s; }
    // For --screenshot: open the first group of each page so the captures show the details too.
    void expand_examples();
    void expand(const std::string& id) { expanded_.insert(id); }
    void set_debloat_tab(int tab) { debloat_tab_ = tab; }
    void set_monitor(MonitorRunner* m) { monitor_ = m; }
    void set_monitor_tab(int tab) { monitor_tab_ = tab; }
    // For --screenshot: the confirmation dialog of three catalog items.
    void show_tweak_preview_example();
    void close_tweak_dialog()
    {
        tweak_confirm_ = TweakConfirm::None;
        tweak_request_.reset();
    }
    // Every item whose state is read: the catalog valid for this build and the fixes of Sistema.
    std::vector<tweaks::Item> tweak_items_all() const;
    // Excluded paths of settings.json, for the first cleanup calculation.
    const std::vector<std::filesystem::path>& excluded_paths() const;
    // False while settings.json cannot be read: the excluded paths are unknown.
    bool cleanup_allowed() const;

private:
    void draw_sidebar();
    void draw_content();
    void draw_account_banner();
    void draw_placeholder_page();
    void draw_settings_page();

    // Pages with data (page_overview.cpp, page_health.cpp, page_setup.cpp).
    void draw_overview_page();
    void draw_health_page();
    void mark_health_resolved(const HealthGroup& g, bool resolved);
    void draw_system_page();
    // Title, "Ultima analisi: ..." and the button to run it again. Returns false while there is no result yet.
    bool draw_analysis_header(const char* title, const std::string& summary, const char* button = "Analizza di nuovo",
                              const std::wstring& claude_prompt = {});

    // «Chiedi a Claude» (page_claude.cpp): report.md and CLAUDE.md in data\claude, then Claude Code
    // in a terminal with the question.
    std::string current_report() const;
    void ask_claude(const std::wstring& prompt);
    bool claude_button(const char* id, const std::wstring& prompt, bool small = false);
    float claude_button_width() const;
    void draw_claude_dialog();
    // The NVIDIA App flow (plan, 6.3), in Debloat › Gaming e input.
    void ask_claude_nvidia();
    void draw_nvidia_card();
    // With `fixes`, the checks that can be fixed here get a checkbox (Sistema).
    void draw_check_groups(const std::vector<CheckGroup>& groups, const char* id_prefix, bool fixes = false);
    void draw_reference_card();
    void save_reference_now();
    void compare_with_reference();
    std::filesystem::path reference_path() const;

    // Pulizia and the cleanup part of Impostazioni (page_cleanup.cpp).
    void draw_cleanup_page();
    void draw_cleanup_settings_card();
    void sync_cleanup_selection();
    bool cleanup_default(const CleanupCategory& c) const;  // chosen when the page opens
    void draw_cleanup_defaults_card();
    void poll_cleanup();  // every frame: new scans, finished cleanings, pending recalculation
    std::filesystem::path settings_path() const { return info_.data_dir / kSettingsFileName; }

    // Posta and its card in Impostazioni (page_mail.cpp).
    void draw_mail_page();
    void draw_mail_results(const MailState& s);
    void draw_mail_confirmations(const MailState& s, const std::vector<const mail::SenderSummary*>& chosen);
    void draw_mail_settings_card();
    void poll_mail();
    void draw_mail_connect_card(const MailState& s);
    bool save_mail_settings(const std::wstring& what);  // after a change of the blocked senders

    // Spazio (page_space.cpp).
    void draw_space_page();
    void draw_space_tree(const SpaceNode& node, float indent);

    // Programmi (page_programs.cpp).
    void poll_programs();
    void draw_programs_page();
    void draw_updates_tab();

    // Debloat (page_debloat.cpp); fixes of Sistema, dialogs and results (page_tweaks.cpp).
    void poll_tweaks();
    void draw_debloat_page();
    void draw_catalog_tab(const std::wstring& tab);
    void draw_startup_tab();
    void draw_setup_apply_card();
    void draw_check_fix(const CheckItem& check);
    void draw_tweak_progress_and_result();
    // Something changed outside the app: what, and «Ricarica». Every change is blocked until then.
    void draw_outside_change_banner();
    // Reads again the switches, the programs at startup and the Sistema check; forgets the choices.
    void reload_system_state();
    void draw_tweak_confirmations();
    void ask_tweak_confirmation(TweakRequest request);
    const tweaks::ItemState* tweak_state(const std::wstring& id) const;
    const tweaks::SetupAction* setup_action_for(const std::wstring& check_id) const;

    bool is_expanded(const std::string& id) const { return expanded_.count(id) != 0; }
    void toggle(const std::string& id);

    StartupInfo info_;
    AnalysisRunner& analysis_;
    Section current_ = Section::Overview;
    int health_tab_ = 0;
    int debloat_tab_ = 0;
    std::set<std::string> expanded_;

    // Reference (Sistema).
    std::optional<ReferenceComparison> comparison_;
    std::optional<Reference> compared_reference_;
    unsigned comparison_generation_ = 0;
    std::wstring reference_message_;
    bool reference_message_ok_ = true;
    bool confirm_replace_ = false;
    int64_t existing_reference_time_ = 0;

    // Pulizia.
    CleanupRunner& cleanup_;
    CleanupPaths cleanup_paths_;
    Settings settings_;
    SettingsLoad settings_load_ = SettingsLoad::Missing;
    std::wstring settings_error_;    // why settings.json cannot be read
    std::wstring settings_message_;  // result of the last change in Impostazioni
    bool settings_message_ok_ = true;
    std::set<std::wstring> cleanup_selected_;
    std::set<std::wstring> cleanup_known_;  // categories already seen: their checkbox is the user's choice
    unsigned cleanup_seen_generation_ = 0;
    unsigned cleanup_runs_seen_ = 0;
    bool cleanup_rescan_pending_ = false;
    bool show_cleanup_result_ = false;
    bool confirm_cleanup_ = false;
    bool confirm_recycle_ = false;

    // Posta.
    enum class MailConfirm { None, Unsubscribe, Trash, Block };
    MailRunner& mail_;
    std::optional<mail::Guide> mail_guide_;
    std::wstring mail_guide_note_;
    bool mail_adding_ = false;     // the form to add a box is open
    char mail_email_[256] = {};
    char mail_password_[64] = {};  // wiped after use
    unsigned mail_connections_seen_ = 0;
    bool mail_block_trash_too_ = true;
    std::wstring mail_message_;
    std::string mail_account_;  // empty: all the boxes
    int mail_months_index_ = 2;  // 12 months
    bool mail_only_subscriptions_ = false;
    char mail_filter_[128] = {};
    int mail_sort_ = 0;
    size_t mail_rows_shown_ = 150;
    std::set<SenderKey> mail_selected_;
    MailConfirm mail_confirm_ = MailConfirm::None;
    std::string mail_disconnect_;

    // Debloat and the fixes of Sistema.
    enum class TweakConfirm { None, Preview, Advanced, RestoreFailed };
    TweakRunner& tweaks_;
    std::optional<tweaks::Catalog> catalog_;
    std::wstring catalog_error_;
    std::shared_ptr<const TweakStates> tweak_states_;   // copy of the runner's, per frame
    std::map<std::wstring, bool> tweak_choice_;          // catalog items whose switch differs from their state
    std::map<std::wstring, bool> startup_choice_;        // programs at startup: id -> wanted on
    std::vector<tweaks::SetupAction> setup_actions_;
    int64_t setup_actions_taken_at_ = 0;                 // snapshot they come from
    std::set<std::wstring> setup_chosen_;
    std::set<std::wstring> setup_known_;                 // seen: their checkbox is the user's choice
    bool tweak_read_pending_ = false;
    unsigned tweak_runs_seen_ = 0;
    TweakConfirm tweak_confirm_ = TweakConfirm::None;
    std::optional<TweakRequest> tweak_request_;
    std::vector<std::vector<std::wstring>> tweak_preview_now_;  // value now of each step of the request
    bool tweak_advanced_ack_ = false;
    bool show_tweak_result_ = false;
    int sleep_choice_ = -1, display_choice_ = -1;

    // Programmi.
    ProgramsRunner& programs_;
    int programs_tab_ = 0;
    char programs_filter_[128] = {};
    int programs_sort_ = 0;  // Dimensione, Nome, Data
    std::optional<Program> programs_pending_;  // the one being confirmed or uninstalled
    bool programs_confirm_ = false;
    bool programs_restore_dialog_ = false;
    bool show_uninstall_result_ = false;
    unsigned programs_uninstalls_seen_ = 0;
    std::vector<WingetUpgrade> programs_upgrade_pending_;
    bool programs_upgrade_confirm_ = false;
    bool show_upgrade_result_ = false;
    unsigned programs_upgrades_seen_ = 0;
    std::set<std::wstring> leftovers_unchecked_;  // paths the user does not want removed
    bool leftovers_confirm_ = false;
    bool show_leftover_result_ = false;
    unsigned programs_leftovers_seen_ = 0;

    // Spazio.
    SpaceRunner& space_;
    int space_drive_ = 0;
    std::set<std::wstring> space_started_;  // drives read automatically once

    // Riferimento delle impostazioni (page_settings_reference.cpp).
    void draw_settings_reference_card();
    void save_settings_reference_now();
    std::filesystem::path settings_reference_path() const;
    std::optional<tweaks::SettingsReference> current_settings() const;
    const tweaks::SettingsComparison* settings_comparison();  // nullptr: no reference or state not read yet
    std::optional<tweaks::SettingsReference> settings_ref_;
    std::wstring settings_ref_error_, settings_ref_message_;
    bool settings_ref_loaded_ = false, settings_ref_confirm_ = false;
    std::optional<tweaks::SettingsComparison> settings_cmp_;
    std::shared_ptr<const TweakStates> settings_cmp_states_;

    // Monitor (page_monitor.cpp).
    void draw_monitor_page();
    void draw_monitor_live(const MonitorState& s, const ClaudeJob& job);
    void draw_monitor_bloat(const MonitorState& s, const ClaudeJob& job);
    void draw_monitor_group(const monitor::Group& g, const monitor::Advice* advice, const std::string& id);
    void draw_monitor_claude_card(const ClaudeJob& job);
    void monitor_ask_claude(bool analysis, const std::wstring& prompt);
    void open_debloat_item(const std::wstring& id);
    MonitorRunner* monitor_ = nullptr;
    int monitor_tab_ = 0;
    int monitor_filter_ = 0;
    int monitor_period_ = 0;
    bool monitor_filter_chosen_ = false;

    // Chiedi a Claude.
    bool claude_dialog_ = false;
    bool claude_missing_ = false;
    std::wstring claude_message_;
    unsigned long long nvidia_checked_at_ = 0;
    bool nvidia_installed_ = false, nvidia_listening_ = false;
};

} // namespace md::ui
