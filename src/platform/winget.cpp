#include "platform/winget.h"

#include "platform/process.h"
#include "platform/strings.h"

#include <format>

namespace md {
namespace {

constexpr wchar_t kMissing[] = L"winget non c'è: fa parte di «App Installer», che si installa dal Microsoft Store.";

std::wstring code_text(unsigned long code)
{
    return (code & 0x80000000ul) ? std::format(L"0x{:08X}", code) : std::to_wstring(code);
}

} // namespace

WingetList winget_list_upgrades()
{
    WingetList r;
    const auto exe = find_program(L"winget.exe");
    if (exe.empty()) {
        r.error = kMissing;
        return r;
    }
    const ProcessResult p = run_hidden(exe, winget_list_arguments(), 180000);
    if (!p.started) {
        r.error = kMissing;
        return r;
    }
    if (p.timed_out) {
        r.error = L"winget non ha risposto in tempo: controlla la connessione e riprova.";
        return r;
    }
    const std::wstring text = to_wide(p.output);
    r.upgrades = parse_winget_upgrade(text);
    if (p.exit_code != 0 && r.upgrades.empty()) {
        const std::wstring msg = winget_message(text);
        r.error = std::format(L"winget è terminato con il codice {}{}", code_text(p.exit_code), msg.empty() ? L"" : L": " + msg);
        return r;
    }
    r.ok = true;
    return r;
}

WingetResult winget_upgrade(const std::wstring& id)
{
    WingetResult r;
    const auto exe = find_program(L"winget.exe");
    if (exe.empty()) {
        r.error = kMissing;
        return r;
    }
    const ProcessResult p = run_hidden(exe, winget_upgrade_arguments(id), 30 * 60 * 1000);
    if (!p.started) {
        r.error = kMissing;
        return r;
    }
    if (p.timed_out) {
        r.error = L"L'aggiornamento non è finito entro 30 minuti.";
        return r;
    }
    if (p.exit_code != 0) {
        const std::wstring msg = winget_message(to_wide(p.output));
        r.error = std::format(L"winget è terminato con il codice {}{}", code_text(p.exit_code), msg.empty() ? L"" : L": " + msg);
        return r;
    }
    r.ok = true;
    return r;
}

std::optional<bool> winget_source_present(const std::wstring& name, std::wstring* error)
{
    const auto exe = find_program(L"winget.exe");
    if (exe.empty()) {
        if (error)
            *error = kMissing;
        return std::nullopt;
    }
    const ProcessResult p = run_hidden(exe, L"source list --disable-interactivity", 60000);
    if (!p.started || p.timed_out || p.exit_code != 0) {
        if (error)
            *error = L"winget non risponde all'elenco delle sorgenti";
        return std::nullopt;
    }
    for (const auto& n : parse_winget_sources(to_wide(p.output)))
        if (_wcsicmp(n.c_str(), name.c_str()) == 0)
            return true;
    return false;
}

bool winget_source_set(const std::wstring& name, bool present, std::wstring* error)
{
    const auto exe = find_program(L"winget.exe");
    if (exe.empty()) {
        if (error)
            *error = kMissing;
        return false;
    }
    if (winget_source_present(name, nullptr) == present)
        return true;
    const ProcessResult p = run_hidden(exe, present ? winget_source_add_arguments(name) : winget_source_remove_arguments(name), 120000);
    if (!p.started || p.timed_out || p.exit_code != 0) {
        if (error) {
            const std::wstring msg = winget_message(to_wide(p.output));
            *error = std::format(L"winget non ha {} la sorgente {}{}", present ? L"aggiunto" : L"tolto", name, msg.empty() ? L"" : L": " + msg);
        }
        return false;
    }
    return true;
}

} // namespace md
