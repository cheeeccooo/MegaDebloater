#include "core/data_dir.h"

#include <doctest/doctest.h>

#include <windows.h>

#include <fstream>

using namespace md;

namespace {

// A fresh, empty folder under %TEMP%, removed at the end of the test.
struct TempFolder {
    std::filesystem::path path;
    TempFolder()
    {
        path = std::filesystem::temp_directory_path() /
               (L"md_test_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(path);
    }
    ~TempFolder()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

} // namespace

TEST_CASE("data folder is created next to the given base folder")
{
    TempFolder tmp;
    const DataDir d = prepare_data_dir(tmp.path);
    CHECK(d.ok());
    CHECK(d.root == tmp.path / L"MegaDebloater_data");
    CHECK(d.logs == d.root / L"logs");
    CHECK(std::filesystem::is_directory(d.logs));
    // The write probe must not be left behind.
    CHECK(std::filesystem::is_empty(d.root / L"logs"));
    CHECK_FALSE(std::filesystem::exists(d.root / L".write_test.tmp"));
}

TEST_CASE("an existing data folder is reused")
{
    TempFolder tmp;
    REQUIRE(prepare_data_dir(tmp.path).ok());
    std::ofstream(tmp.path / L"MegaDebloater_data" / L"settings.json") << "{}";
    const DataDir d = prepare_data_dir(tmp.path);
    CHECK(d.ok());
    CHECK(std::filesystem::exists(d.root / L"settings.json"));
}

TEST_CASE("a file with the folder's name is reported, not overwritten")
{
    TempFolder tmp;
    std::ofstream(tmp.path / L"MegaDebloater_data") << "not a folder";
    const DataDir d = prepare_data_dir(tmp.path);
    CHECK(d.status == DataDirStatus::CannotCreate);
    CHECK(d.win32_error != 0);
    CHECK(std::filesystem::is_regular_file(tmp.path / L"MegaDebloater_data"));
}

TEST_CASE("a missing base folder is reported")
{
    TempFolder tmp;
    const DataDir d = prepare_data_dir(tmp.path / L"does_not_exist");
    CHECK(d.status == DataDirStatus::CannotCreate);
}

TEST_CASE("executable path and folder")
{
    const auto exe = executable_path();
    CHECK(exe.filename() == L"MegaDebloater_tests.exe");
    CHECK(executable_directory() == exe.parent_path());
}
