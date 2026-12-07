#pragma once

#include "core/report.h"
#include "ui/app_shell.h"

#include <filesystem>
#include <string>
#include <vector>

namespace md::ui {

struct ScreenshotResult {
    bool ok = false;
    std::vector<std::filesystem::path> files;
    std::wstring error; // Italian, ready to show
};

// Development aid (--screenshot): draws every page off-screen, with no window and no
// elevation, and saves <dir>\<scale>\<NN>_<page>.png for each DPI scale (percent).
// Shows the given analysis (read-only); changes nothing.
// width/height: logical (96 DPI) window size; the images are that size times each scale.
ScreenshotResult save_screenshots(const std::filesystem::path& dir, const std::vector<int>& scales_percent,
                                  int width, int height, StartupInfo info, std::shared_ptr<const Analysis> analysis,
                                  std::shared_ptr<const CleanupScan> cleanup);

} // namespace md::ui
