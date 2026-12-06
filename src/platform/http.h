#pragma once

// HTTPS client on WinHTTP (plan, 5.8). Used only after an action of the user: the one-click
// unsubscribe of the Posta (plan, 4 "Rete" and 7.6).
// Plain HTTP is refused, redirects are never followed.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace md {

struct HttpRequest {
    std::wstring method = L"GET";
    std::wstring url;
    std::vector<std::pair<std::wstring, std::wstring>> headers;
    std::string body;
    unsigned long timeout_ms = 30000;
};

struct HttpResponse {
    bool ok = false;            // a response arrived, whatever its status
    int status = 0;
    std::string body;
    std::wstring content_type;
    std::wstring location;      // of a redirect, which is not followed
    std::wstring retry_after;   // seconds, when the server asks to slow down
    std::wstring error;         // why there is no response (Italian, with the Windows text)
};

enum class UrlPolicy {
    Https,         // any https URL
    PublicHttps,   // https, and not a local or private address (links taken from e-mails)
};

HttpResponse http_request(const HttpRequest& request, UrlPolicy policy = UrlPolicy::Https);

struct UrlParts {
    std::wstring scheme, host, path;  // path includes the query
    int port = 0;
};
std::optional<UrlParts> parse_url(std::wstring_view url);

// True for https URLs whose host is a name or a public IP address. `why` says what is wrong.
bool is_public_https_url(std::wstring_view url, std::wstring* why = nullptr);

// Percent-encoding of everything but the unreserved characters (RFC 3986).
std::string url_encode(std::string_view text);

} // namespace md
