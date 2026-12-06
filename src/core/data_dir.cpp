#include "core/data_dir.h"

#include <windows.h>

#include <wil/resource.h>

#include <vector>

namespace md {
namespace {

// Creates the directory if needed. Fails when the path exists but is not a directory.
DWORD ensure_directory(const std::filesystem::path& dir)
{
    if (CreateDirectoryW(dir.c_str(), nullptr))
        return ERROR_SUCCESS;
    const DWORD error = GetLastError();
    if (error != ERROR_ALREADY_EXISTS)
        return error;
    const DWORD attributes = GetFileAttributesW(dir.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return GetLastError();
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) ? ERROR_SUCCESS : ERROR_ALREADY_EXISTS;
}

DWORD check_writable(const std::filesystem::path& dir)
{
    const std::filesystem::path probe = dir / L".write_test.tmp";
    wil::unique_hfile file(CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    if (!file)
        return GetLastError();
    const char byte = 0;
    DWORD written = 0;
    if (!WriteFile(file.get(), &byte, 1, &written, nullptr))
        return GetLastError();
    return ERROR_SUCCESS; // the file is deleted when the handle closes
}

} // namespace

std::filesystem::path executable_path()
{
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (len == 0)
            return {};
        if (len < buffer.size())
            return std::filesystem::path(std::wstring(buffer.data(), len));
        buffer.resize(buffer.size() * 2);
    }
}

std::filesystem::path executable_directory()
{
    return executable_path().parent_path();
}

DataDir prepare_data_dir(const std::filesystem::path& base)
{
    DataDir result;
    result.root = base / kDataDirName;
    result.logs = result.root / kLogsDirName;

    for (const auto& dir : { result.root, result.logs }) {
        if (const DWORD error = ensure_directory(dir); error != ERROR_SUCCESS) {
            result.status = DataDirStatus::CannotCreate;
            result.win32_error = error;
            return result;
        }
    }
    if (const DWORD error = check_writable(result.root); error != ERROR_SUCCESS) {
        result.status = DataDirStatus::NotWritable;
        result.win32_error = error;
    }
    return result;
}

} // namespace md
