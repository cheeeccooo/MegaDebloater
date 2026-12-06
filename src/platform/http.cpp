#include "platform/http.h"

#include "app/version.h"
#include "platform/strings.h"

#include <windows.h>
#include <winhttp.h>
#include <ws2tcpip.h>

#include <wil/resource.h>

#include <cwctype>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "ws2_32.lib")

namespace md {
namespace {

using unique_hinternet = wil::unique_any<HINTERNET, decltype(&WinHttpCloseHandle), WinHttpCloseHandle>;

constexpr size_t kMaxBody = 64 * 1024 * 1024;

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring error_text(DWORD e)
{
    switch (e) {
    case ERROR_WINHTTP_TIMEOUT:
        return L"il server non ha risposto in tempo";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        return L"indirizzo non trovato: controlla la connessione a Internet";
    case ERROR_WINHTTP_CANNOT_CONNECT:
        return L"connessione non riuscita";
    case ERROR_WINHTTP_SECURE_FAILURE:
        return L"connessione sicura non valida (certificato)";
    default:
        return win32_error_text(e);
    }
}

std::wstring query_header(HINTERNET request, DWORD info)
{
    DWORD size = 0;
    WinHttpQueryHeaders(request, info, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0)
        return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, info, WINHTTP_HEADER_NAME_BY_INDEX, value.data(), &size, WINHTTP_NO_HEADER_INDEX))
        return {};
    value.resize(size / sizeof(wchar_t));
    return value;
}

bool is_private_ipv4(const IN_ADDR& a)
{
    const unsigned char* b = reinterpret_cast<const unsigned char*>(&a);
    return b[0] == 0 || b[0] == 10 || b[0] == 127 || (b[0] == 169 && b[1] == 254) || (b[0] == 172 && (b[1] & 0xF0) == 16) ||
           (b[0] == 192 && b[1] == 168) || (b[0] == 100 && (b[1] & 0xC0) == 64) || b[0] >= 224;
}

bool is_private_ipv6(const IN6_ADDR& a)
{
    const unsigned char* b = a.u.Byte;
    bool all_zero = true;
    for (int i = 0; i < 15; ++i)
        all_zero = all_zero && b[i] == 0;
    if (all_zero) // :: and ::1
        return true;
    if ((b[0] & 0xFE) == 0xFC || (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) || b[0] == 0xFF)
        return true; // unique local, link local, multicast
    // IPv4-mapped ::ffff:a.b.c.d
    bool mapped = b[10] == 0xFF && b[11] == 0xFF;
    for (int i = 0; i < 10; ++i)
        mapped = mapped && b[i] == 0;
    if (mapped) {
        IN_ADDR v4{};
        memcpy(&v4, b + 12, 4);
        return is_private_ipv4(v4);
    }
    return false;
}

// Every address the name resolves to must be public: a link in an e-mail must not reach the local
// network through a name that points there.
bool resolves_to_public(const std::wstring& host, std::wstring& why)
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        why = L"rete non disponibile";
        return false;
    }
    ADDRINFOW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    ADDRINFOW* list = nullptr;
    const int rc = GetAddrInfoW(host.c_str(), L"443", &hints, &list);
    bool ok = rc == 0 && list;
    if (!ok)
        why = L"indirizzo non trovato: controlla la connessione a Internet";
    for (const ADDRINFOW* a = list; ok && a; a = a->ai_next) {
        if (a->ai_family == AF_INET && is_private_ipv4(reinterpret_cast<const sockaddr_in*>(a->ai_addr)->sin_addr))
            ok = false;
        else if (a->ai_family == AF_INET6 && is_private_ipv6(reinterpret_cast<const sockaddr_in6*>(a->ai_addr)->sin6_addr))
            ok = false;
        if (!ok)
            why = L"il nome porta a un indirizzo di rete privata";
    }
    if (list)
        FreeAddrInfoW(list);
    WSACleanup();
    return ok;
}

} // namespace

std::optional<UrlParts> parse_url(std::wstring_view url)
{
    if (url.empty() || url.size() > 8192)
        return std::nullopt;
    std::wstring copy(url);
    URL_COMPONENTS c{ sizeof(c) };
    c.dwSchemeLength = c.dwHostNameLength = c.dwUrlPathLength = c.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(copy.c_str(), static_cast<DWORD>(copy.size()), 0, &c))
        return std::nullopt;
    UrlParts p;
    p.scheme = lower(std::wstring(c.lpszScheme, c.dwSchemeLength));
    p.host = lower(std::wstring(c.lpszHostName, c.dwHostNameLength));
    p.path = std::wstring(c.lpszUrlPath, c.dwUrlPathLength) + std::wstring(c.lpszExtraInfo ? c.lpszExtraInfo : L"", c.dwExtraInfoLength);
    if (p.path.empty())
        p.path = L"/";
    p.port = c.nPort;
    if (p.host.empty())
        return std::nullopt;
    return p;
}

bool is_public_https_url(std::wstring_view url, std::wstring* why)
{
    auto fail = [&](const wchar_t* reason) {
        if (why)
            *why = reason;
        return false;
    };
    const auto p = parse_url(url);
    if (!p)
        return fail(L"indirizzo non valido");
    if (p->scheme != L"https")
        return fail(L"non è un indirizzo https");
    std::wstring host = p->host;
    if (host.starts_with(L"[") && host.ends_with(L"]"))
        host = host.substr(1, host.size() - 2);
    if (host == L"localhost" || host.ends_with(L".localhost") || host.ends_with(L".local") || host.find(L'.') == std::wstring::npos &&
                                                                                               host.find(L':') == std::wstring::npos)
        return fail(L"indirizzo locale");
    IN_ADDR v4{};
    IN6_ADDR v6{};
    if (InetPtonW(AF_INET, host.c_str(), &v4) == 1 && is_private_ipv4(v4))
        return fail(L"indirizzo di rete privata");
    if (InetPtonW(AF_INET6, host.c_str(), &v6) == 1 && is_private_ipv6(v6))
        return fail(L"indirizzo di rete privata");
    return true;
}

HttpResponse http_request(const HttpRequest& req, UrlPolicy policy)
{
    HttpResponse r;
    const auto url = parse_url(req.url);
    if (!url || url->scheme != L"https") {
        r.error = L"indirizzo non https: rifiutato";
        return r;
    }
    std::wstring why;
    if (policy == UrlPolicy::PublicHttps && (!is_public_https_url(req.url, &why) || !resolves_to_public(url->host, why))) {
        r.error = L"indirizzo rifiutato: " + why;
        return r;
    }

    const std::wstring agent = std::wstring(kAppName) + L"/" + kAppVersion;
    unique_hinternet session(WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                         WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        r.error = error_text(GetLastError());
        return r;
    }
    const int timeout = static_cast<int>(req.timeout_ms);
    WinHttpSetTimeouts(session.get(), timeout, timeout, timeout, timeout);
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(session.get(), WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof(decompress));

    unique_hinternet connect(WinHttpConnect(session.get(), url->host.c_str(), static_cast<INTERNET_PORT>(url->port), 0));
    if (!connect) {
        r.error = error_text(GetLastError());
        return r;
    }
    unique_hinternet request(WinHttpOpenRequest(connect.get(), req.method.c_str(), url->path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request) {
        r.error = error_text(GetLastError());
        return r;
    }
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
    DWORD no_cookies = WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &no_cookies, sizeof(no_cookies));

    std::wstring headers;
    for (const auto& [name, value] : req.headers)
        headers += name + L": " + value + L"\r\n";
    if (!WinHttpSendRequest(request.get(), headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                            headers.empty() ? 0 : static_cast<DWORD>(-1L), const_cast<char*>(req.body.data()),
                            static_cast<DWORD>(req.body.size()), static_cast<DWORD>(req.body.size()), 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        r.error = error_text(GetLastError());
        return r;
    }

    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
                        &size, WINHTTP_NO_HEADER_INDEX);
    r.status = static_cast<int>(status);
    r.content_type = query_header(request.get(), WINHTTP_QUERY_CONTENT_TYPE);
    r.location = query_header(request.get(), WINHTTP_QUERY_LOCATION);
    r.retry_after = query_header(request.get(), WINHTTP_QUERY_RETRY_AFTER);

    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            r.error = error_text(GetLastError());
            return r;
        }
        if (available == 0)
            break;
        if (r.body.size() + available > kMaxBody) {
            r.error = L"risposta troppo grande";
            return r;
        }
        const size_t old = r.body.size();
        r.body.resize(old + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), r.body.data() + old, available, &read)) {
            r.error = error_text(GetLastError());
            return r;
        }
        r.body.resize(old + read);
    }
    r.ok = true;
    return r;
}

std::string url_encode(std::string_view text)
{
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += digits[c >> 4];
            out += digits[c & 15];
        }
    }
    return out;
}

} // namespace md
