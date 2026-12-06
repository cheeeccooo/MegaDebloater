#include "platform/elevation.h"

#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <wil/resource.h>

#include <vector>

#pragma comment(lib, "wtsapi32")

namespace md {
namespace {

std::vector<BYTE> token_user(HANDLE token)
{
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    if (size == 0)
        return {};
    std::vector<BYTE> buffer(size);
    if (!GetTokenInformation(token, TokenUser, buffer.data(), size, &size))
        return {};
    return buffer;
}

std::wstring account_name(PSID sid)
{
    wchar_t name[256];
    wchar_t domain[256];
    DWORD name_len = ARRAYSIZE(name);
    DWORD domain_len = ARRAYSIZE(domain);
    SID_NAME_USE use{};
    if (!LookupAccountSidW(nullptr, sid, name, &name_len, domain, &domain_len, &use))
        return {};
    return domain_len ? std::wstring(domain) + L"\\" + name : std::wstring(name);
}

std::wstring wts_string(WTS_INFO_CLASS info)
{
    LPWSTR raw = nullptr;
    DWORD bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, info, &raw, &bytes))
        return {};
    wil::unique_wtsmem_ptr<wchar_t> buffer(raw);
    return buffer ? std::wstring(buffer.get()) : std::wstring();
}

} // namespace

bool is_process_elevated()
{
    wil::unique_handle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (!GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size))
        return false;
    return elevation.TokenIsElevated != 0;
}

RelaunchOutcome relaunch_elevated(const std::filesystem::path& exe, std::wstring_view parameters)
{
    const std::wstring params(parameters);
    const std::wstring folder = exe.parent_path().wstring();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = params.c_str();
    info.lpDirectory = folder.c_str();
    info.nShow = SW_SHOWNORMAL;

    // Let the elevated instance bring its window to the foreground.
    AllowSetForegroundWindow(ASFW_ANY);

    RelaunchOutcome outcome;
    if (ShellExecuteExW(&info)) {
        outcome.result = RelaunchResult::Started;
        return outcome;
    }
    outcome.win32_error = GetLastError();
    outcome.result = outcome.win32_error == ERROR_CANCELLED ? RelaunchResult::Cancelled : RelaunchResult::Failed;
    return outcome;
}

AccountInfo compare_with_session_user()
{
    AccountInfo info;

    wil::unique_handle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return info;
    const std::vector<BYTE> user = token_user(token.get());
    if (user.empty())
        return info;
    PSID process_sid = reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid;
    info.process_user = account_name(process_sid);

    const std::wstring session_name = wts_string(WTSUserName);
    const std::wstring session_domain = wts_string(WTSDomainName);
    if (session_name.empty())
        return info;
    info.session_user = session_domain.empty() ? session_name : session_domain + L"\\" + session_name;

    // Resolve the session account to its SID and compare SIDs.
    DWORD sid_size = 0;
    DWORD domain_len = 0;
    SID_NAME_USE use{};
    LookupAccountNameW(nullptr, info.session_user.c_str(), nullptr, &sid_size, nullptr, &domain_len, &use);
    if (sid_size == 0)
        return info;
    std::vector<BYTE> session_sid(sid_size);
    std::wstring domain(domain_len, L'\0');
    if (!LookupAccountNameW(nullptr, info.session_user.c_str(), session_sid.data(), &sid_size,
                            domain.data(), &domain_len, &use))
        return info;

    info.known = true;
    info.same_user = EqualSid(process_sid, session_sid.data()) != FALSE;
    return info;
}

} // namespace md
