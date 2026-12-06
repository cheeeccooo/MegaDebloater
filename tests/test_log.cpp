#include "core/log.h"

#include <doctest/doctest.h>

#include <windows.h>

#include <fstream>
#include <sstream>

using namespace md;

namespace {

SYSTEMTIME sample_time()
{
    SYSTEMTIME t{};
    t.wYear = 2026;
    t.wMonth = 12;
    t.wDay = 6;
    t.wHour = 9;
    t.wMinute = 5;
    t.wSecond = 1;
    t.wMilliseconds = 23;
    return t;
}

} // namespace

TEST_CASE("log line format")
{
    const std::string line = log::format_line(sample_time(), 42, log::Level::Info, L"Avvio");
    CHECK(line == "2026-12-06 09:05:01.023 [INFO  ] [pid 42] Avvio\r\n");
}

TEST_CASE("log levels are in Italian and aligned")
{
    CHECK(log::format_line(sample_time(), 1, log::Level::Warning, L"x").find("[AVVISO]") != std::string::npos);
    CHECK(log::format_line(sample_time(), 1, log::Level::Error, L"x").find("[ERRORE]") != std::string::npos);
}

TEST_CASE("log messages stay on one line and are UTF-8")
{
    const std::string line = log::format_line(sample_time(), 1, log::Level::Info, L"prima\r\ndopo\nfine · così");
    CHECK(line.find("prima | dopo | fine \xC2\xB7 cos\xC3\xAC\r\n") != std::string::npos);
    CHECK(line.find('\n') == line.size() - 1);
}

TEST_CASE("one log file per day")
{
    CHECK(log::file_name_for(sample_time()) == L"MegaDebloater_2026-12-06.log");
}

TEST_CASE("log file is appended, never truncated")
{
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / (L"md_log_test_" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(dir);

    REQUIRE(log::open(dir));
    log::info(L"prima riga");
    log::close();
    REQUIRE(log::open(dir));
    log::warning(L"seconda riga");
    const auto file = log::current_file();
    log::close();

    std::ifstream in(file, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    CHECK(text.find("prima riga") != std::string::npos);
    CHECK(text.find("seconda riga") != std::string::npos);
    CHECK(text.find("prima riga") < text.find("seconda riga"));

    in.close();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
