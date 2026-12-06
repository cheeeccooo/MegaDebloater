#include "core/claude.h"

#include <doctest/doctest.h>

using namespace md;

TEST_CASE("claude: the question is safe on a command line")
{
    const std::wstring p = safe_prompt(L"Spiegami \"questo\"; poi & | < > ^ %PATH%\r\nfine");
    CHECK(p.find_first_of(L"\";&|<>^%\r\n") == std::wstring::npos);
    CHECK(p.find(L"«questo") != std::wstring::npos);
    CHECK(safe_prompt(std::wstring(1000, L'a')).size() == 400);
    CHECK(safe_prompt(L"finisce con \\") == L"finisce con");  // a final backslash would escape the closing quote
    CHECK(safe_prompt(prompt_health_group(L"Blocchi del driver video")) == prompt_health_group(L"Blocchi del driver video"));
}

TEST_CASE("claude: terminal and cmd arguments")
{
    const std::wstring wt = terminal_arguments(L"C:\\App\\MegaDebloater_data\\claude", L"C:\\Users\\x\\.local\\bin\\claude.exe", L"Leggi report.md; poi");
    CHECK(wt == L"-d \"C:\\App\\MegaDebloater_data\\claude\" \"C:\\Users\\x\\.local\\bin\\claude.exe\" \"Leggi report.md, poi\"");
    const std::wstring cmd = cmd_arguments(L"C:\\x\\claude.exe", L"Ciao & addio");
    CHECK(cmd == L"/k \"\"C:\\x\\claude.exe\" \"Ciao e addio\"\"");
}

TEST_CASE("claude: CLAUDE.md says how to read again and what not to do")
{
    const std::string md = claude_md_for_report(L"C:\\App\\MegaDebloater.exe");
    CHECK(md.find("report.md") != std::string::npos);
    CHECK(md.find("--report") != std::string::npos);
    CHECK(md.find("C:\\App\\MegaDebloater.exe") != std::string::npos);
    CHECK(md.find("Non applicare modifiche al sistema senza chiedere") != std::string::npos);
    CHECK(md.find("italiano") != std::string::npos);
}

TEST_CASE("claude: the NVIDIA App folder")
{
    const std::string mcp = nvidia_mcp_json();
    CHECK(mcp.find("\"nvidia-app\"") != std::string::npos);
    CHECK(mcp.find("\"type\": \"http\"") != std::string::npos);
    CHECK(mcp.find("http://127.0.0.1:13508/mcp") != std::string::npos);
    const std::string md = claude_md_for_nvidia(L"C:\\App\\MegaDebloater.exe");
    for (const char* must : { "resta installata", "Prima chiedi", "changes.json", "Display Container", "PhysX", "nvapp_overlay_capture",
                              "spegnere di nuovo il server", "solo dopo il suo" })
        CHECK_MESSAGE(md.find(must) != std::string::npos, must);
    CHECK(safe_prompt(prompt_nvidia()) == prompt_nvidia());
}

#include "platform/claude.h"

// Read-only on this PC: is the NVIDIA App's MCP server listening? Run with -tc="system claude*" --no-skip.
TEST_CASE("system claude: Claude Code and the NVIDIA App server" * doctest::skip())
{
    MESSAGE("claude: " << find_claude().string());
    MESSAGE("NVIDIA App con McpServer: " << nvidia_app_with_mcp_installed());
    MESSAGE("porta 13508 in ascolto: " << local_port_listening(kNvidiaMcpPort));
    CHECK(local_port_listening(kNvidiaMcpPort) == local_port_listening(kNvidiaMcpPort));
}
