#include "platform/process.h"

#include <windows.h>
#include <tlhelp32.h>

#include <wil/resource.h>

#include <algorithm>

#include <thread>
#include <vector>

namespace md {

ProcessResult run_hidden(const std::filesystem::path& exe, const std::wstring& arguments, unsigned long timeout_ms)
{
    ProcessResult r;
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    wil::unique_handle read_end, write_end;
    if (!CreatePipe(&read_end, &write_end, &sa, 0))
        return r;
    SetHandleInformation(read_end.get(), HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_end.get();
    si.hStdError = write_end.get();
    si.hStdInput = nullptr;

    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + arguments;
    // Start in System32, never in the exe folder: tools such as "python -m" look for modules in the
    // current folder.
    wchar_t system[MAX_PATH] = {};
    const UINT slen = GetSystemDirectoryW(system, MAX_PATH);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        slen > 0 && slen < MAX_PATH ? system : nullptr, &si, &pi))
        return r;
    r.started = true;
    wil::unique_handle process(pi.hProcess);
    wil::unique_handle thread(pi.hThread);
    write_end.reset(); // only the child keeps the write end: ReadFile ends when it exits

    // Read on a separate thread so a chatty child cannot block on a full pipe.
    std::string output;
    std::thread reader([&] {
        char buffer[4096];
        DWORD n = 0;
        while (ReadFile(read_end.get(), buffer, sizeof(buffer), &n, nullptr) && n > 0)
            output.append(buffer, n);
    });
    if (WaitForSingleObject(process.get(), timeout_ms) == WAIT_TIMEOUT) {
        r.timed_out = true;
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 2000);
    }
    reader.join();
    GetExitCodeProcess(process.get(), &r.exit_code);
    r.output = std::move(output);
    return r;
}

std::filesystem::path find_program(const std::wstring& name)
{
    // System32 first, then the PATH folders only: never the exe folder or the current folder,
    // where a planted program with the same name could be picked up.
    wchar_t system[MAX_PATH] = {};
    const UINT slen = GetSystemDirectoryW(system, MAX_PATH);
    if (slen > 0 && slen < MAX_PATH) {
        const std::filesystem::path candidate = std::filesystem::path(system) / name;
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec))
            return candidate;
    }
    const DWORD plen = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (plen == 0)
        return {};
    std::wstring path(plen, L'\0');
    GetEnvironmentVariableW(L"PATH", path.data(), plen);
    wchar_t buffer[MAX_PATH] = {};
    const DWORD len = SearchPathW(path.c_str(), name.c_str(), nullptr, MAX_PATH, buffer, nullptr);
    if (len == 0 || len >= MAX_PATH)
        return {};
    return buffer;
}

std::vector<std::wstring> running_processes(const std::vector<std::wstring>& exe_names)
{
    std::vector<std::wstring> found;
    wil::unique_handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap || snap.get() == INVALID_HANDLE_VALUE) {
        snap.release();
        return found;
    }
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap.get(), &pe); ok; ok = Process32NextW(snap.get(), &pe)) {
        for (const auto& name : exe_names)
            if (CompareStringOrdinal(pe.szExeFile, -1, name.c_str(), -1, TRUE) == CSTR_EQUAL &&
                std::find(found.begin(), found.end(), name) == found.end())
                found.push_back(name);
    }
    return found;
}

} // namespace md
