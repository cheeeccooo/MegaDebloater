#pragma once

#include <filesystem>
#include <string>

namespace md {

inline constexpr const wchar_t* kDataDirName = L"MegaDebloater_data";
inline constexpr const wchar_t* kLogsDirName = L"logs";

enum class DataDirStatus {
    Ok,
    CannotCreate,  // the folder (or logs\ inside it) could not be created
    NotWritable,   // the folder exists but a test file cannot be written in it
};

struct DataDir {
    DataDirStatus status = DataDirStatus::Ok;
    std::filesystem::path root;  // <exe folder>\MegaDebloater_data
    std::filesystem::path logs;  // <root>\logs
    unsigned long win32_error = 0;

    bool ok() const { return status == DataDirStatus::Ok; }
};

// Full path of the running executable, and the folder that contains it.
std::filesystem::path executable_path();
std::filesystem::path executable_directory();

// Creates <base>\MegaDebloater_data\logs if missing and checks that it is writable
// by creating and deleting a temporary file. There is no fallback location (plan, 4).
DataDir prepare_data_dir(const std::filesystem::path& base);

} // namespace md
