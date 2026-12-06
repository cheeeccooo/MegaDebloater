#pragma once

#include "platform/elevation.h"

#include <filesystem>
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

// Sidebar + current page. Pure UI: draws one frame per call.
class AppShell {
public:
    explicit AppShell(StartupInfo info);
    void draw();
    void select(Section s) { current_ = s; }

private:
    void draw_sidebar();
    void draw_content();
    void draw_account_banner();
    void draw_placeholder_page();
    void draw_settings_page();

    StartupInfo info_;
    Section current_ = Section::Overview;
};

} // namespace md::ui
