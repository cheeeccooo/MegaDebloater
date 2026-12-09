#include "platform/claude.h"

#include "core/claude.h"
#include "platform/process.h"
#include "platform/system.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include <vector>

namespace md {

std::filesystem::path find_claude()
{
    for (const wchar_t* name : { L"claude.exe", L"claude.cmd" })
        if (auto p = find_program(name); !p.empty())
            return p;
    wchar_t profile[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH)) {
        const std::filesystem::path p = std::filesystem::path(profile) / L".local" / L"bin" / L"claude.exe";
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec))
            return p;
    }
    return {};
}

bool nvidia_app_with_mcp_installed()
{
    wchar_t pf[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"ProgramW6432", pf, MAX_PATH) && !GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH))
        return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::path(pf) / L"NVIDIA Corporation" / L"NVIDIA App" / L"McpServer" / L"NvAppMcpServer.exe", ec);
}

bool local_port_listening(unsigned short port)
{
    ULONG size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    std::vector<unsigned char> buf(size + 1024);
    size = static_cast<ULONG>(buf.size());
    if (GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR)
        return false;
    const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buf.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const auto& row = table->table[i];
        const unsigned short p = ntohs(static_cast<u_short>(row.dwLocalPort));
        const DWORD addr = row.dwLocalAddr;  // network order
        if (p == port && (addr == htonl(INADDR_LOOPBACK) || addr == htonl(INADDR_ANY)))
            return true;
    }
    return false;
}

bool open_claude(const std::filesystem::path& dir, const std::filesystem::path& claude, const std::wstring& prompt)
{
    // Windows Terminal is an app execution alias: the shell finds it by name.
    if (!find_program(L"wt.exe").empty() && launch_unelevated(L"wt.exe", terminal_arguments(dir.wstring(), claude.wstring(), prompt), dir.wstring()))
        return true;
    return launch_unelevated(L"cmd.exe", cmd_arguments(claude.wstring(), prompt), dir.wstring());
}

bool start_claude_background(const std::filesystem::path& dir, const std::filesystem::path& claude, const std::wstring& prompt)
{
    const std::filesystem::path cmd = find_program(L"cmd.exe");
    if (cmd.empty())
        return false;
    return launch_unelevated(cmd.wstring(), headless_cmd_arguments(claude.wstring(), prompt), dir.wstring(), true);
}

} // namespace md
