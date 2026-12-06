#include "core/cmdline.h"

#include <doctest/doctest.h>

#include <vector>

using namespace md;

namespace {
CommandLine parse(std::vector<std::wstring> args) { return parse_command_line(args); }
} // namespace

TEST_CASE("no arguments opens the GUI")
{
    const CommandLine cl = parse({});
    CHECK(cl.mode == LaunchMode::Gui);
    CHECK_FALSE(cl.relaunched_elevated);
}

TEST_CASE("--elevated alone is the relaunched GUI")
{
    const CommandLine cl = parse({ L"--elevated" });
    CHECK(cl.mode == LaunchMode::Gui);
    CHECK(cl.relaunched_elevated);
}

TEST_CASE("--report with all options")
{
    const CommandLine cl = parse({ L"--report", L"--section", L"health", L"--format", L"json", L"--out", L"C:\\tmp\\r.json" });
    CHECK(cl.mode == LaunchMode::Report);
    CHECK(cl.section == L"health");
    CHECK(cl.format == ReportFormat::Json);
    CHECK(cl.out_path == L"C:\\tmp\\r.json");
}

TEST_CASE("--report defaults to markdown on stdout")
{
    const CommandLine cl = parse({ L"--report" });
    CHECK(cl.mode == LaunchMode::Report);
    CHECK(cl.format == ReportFormat::Markdown);
    CHECK(cl.out_path.empty());
    CHECK(cl.section.empty());
}

TEST_CASE("options may come before --report")
{
    const CommandLine cl = parse({ L"--format", L"md", L"--report" });
    CHECK(cl.mode == LaunchMode::Report);
}

TEST_CASE("version and help")
{
    CHECK(parse({ L"--version" }).mode == LaunchMode::Version);
    CHECK(parse({ L"--help" }).mode == LaunchMode::Help);
    CHECK(parse({ L"-h" }).mode == LaunchMode::Help);
    CHECK(parse({ L"/?" }).mode == LaunchMode::Help);
}

TEST_CASE("--screenshot with default scales")
{
    const CommandLine cl = parse({ L"--screenshot", L"C:\\shots" });
    CHECK(cl.mode == LaunchMode::Screenshot);
    CHECK(cl.screenshot_dir == L"C:\\shots");
    CHECK(cl.scales == std::vector<int>{ 100, 150, 200 });
    CHECK(cl.width == 1280);
    CHECK(cl.height == 840);
}

TEST_CASE("--screenshot with a window size")
{
    const CommandLine cl = parse({ L"--screenshot", L"out", L"--size", L"3440x1440" });
    CHECK(cl.mode == LaunchMode::Screenshot);
    CHECK(cl.width == 3440);
    CHECK(cl.height == 1440);
    CHECK(parse({ L"--screenshot", L"out", L"--size", L"3440" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--screenshot", L"out", L"--size", L"100x100" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--size", L"1920x1080" }).mode == LaunchMode::Invalid);
}

TEST_CASE("--screenshot with chosen scales")
{
    const CommandLine cl = parse({ L"--screenshot", L"out", L"--scale", L"125,100,125" });
    CHECK(cl.mode == LaunchMode::Screenshot);
    CHECK(cl.scales == std::vector<int>{ 125, 100 }); // duplicates dropped, order kept
}

TEST_CASE("invalid screenshot command lines")
{
    CHECK(parse({ L"--screenshot" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--screenshot", L"out", L"--scale", L"30" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--screenshot", L"out", L"--scale", L"100,,150" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--screenshot", L"out", L"--scale", L"abc" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--scale", L"100" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--screenshot", L"out", L"--report" }).mode == LaunchMode::Invalid);
}

TEST_CASE("invalid command lines")
{
    CHECK(parse({ L"--boh" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--report", L"--format", L"html" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--report", L"--format" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--report", L"--out", L"--section", L"x" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--section", L"health" }).mode == LaunchMode::Invalid); // report option without --report
    CHECK(parse({ L"--report", L"--version" }).mode == LaunchMode::Invalid);
    CHECK(parse({ L"--elevated", L"--report" }).mode == LaunchMode::Invalid);

    const CommandLine cl = parse({ L"--boh" });
    CHECK_FALSE(cl.error.empty());
}
