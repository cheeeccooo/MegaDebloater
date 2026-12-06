#include "core/mail/analysis.h"

#include "core/format.h"
#include "platform/http.h"
#include "platform/strings.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <optional>

namespace md::mail {
namespace {

std::string lower(std::string s)
{
    for (auto& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return std::string(s);
}

int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::optional<std::string> base64_decode(std::string_view text)
{
    std::string out;
    unsigned buffer = 0;
    int bits = 0;
    for (char c : text) {
        int v;
        if (c >= 'A' && c <= 'Z')
            v = c - 'A';
        else if (c >= 'a' && c <= 'z')
            v = c - 'a' + 26;
        else if (c >= '0' && c <= '9')
            v = c - '0' + 52;
        else if (c == '+' || c == '-')
            v = 62;
        else if (c == '/' || c == '_')
            v = 63;
        else if (c == '=')
            break;
        else
            return std::nullopt;
        buffer = (buffer << 6) | static_cast<unsigned>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((buffer >> bits) & 0xFF));
        }
    }
    return out;
}

std::string q_decode(std::string_view text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '_')
            out.push_back(' ');
        else if (text[i] == '=' && i + 2 < text.size() && hex_value(text[i + 1]) >= 0 && hex_value(text[i + 2]) >= 0) {
            out.push_back(static_cast<char>(hex_value(text[i + 1]) * 16 + hex_value(text[i + 2])));
            i += 2;
        } else
            out.push_back(text[i]);
    }
    return out;
}

// Bytes in `charset` -> UTF-8. Unknown charsets are kept as they are.
std::string charset_to_utf8(const std::string& bytes, std::string charset)
{
    charset = lower(charset);
    if (const size_t star = charset.find('*'); star != std::string::npos)
        charset.resize(star); // RFC 2231 language suffix
    UINT cp = 0;
    if (charset == "utf-8" || charset == "utf8" || charset == "us-ascii")
        return bytes;
    if (charset == "iso-8859-1" || charset == "latin1" || charset == "windows-1252" || charset == "cp1252")
        cp = 1252;
    else if (charset == "iso-8859-15")
        cp = 28605;
    else if (charset == "iso-8859-2")
        cp = 28592;
    else if (charset == "windows-1250")
        cp = 1250;
    else if (charset == "windows-1251")
        cp = 1251;
    else if (charset == "koi8-r")
        cp = 20866;
    else if (charset == "iso-2022-jp")
        cp = 50220;
    else if (charset == "shift_jis")
        cp = 932;
    else if (charset == "gb2312" || charset == "gbk")
        cp = 936;
    else if (charset == "big5")
        cp = 950;
    else if (charset == "euc-kr" || charset == "ks_c_5601-1987")
        cp = 949;
    if (cp == 0 || bytes.empty())
        return bytes;
    const int n = MultiByteToWideChar(cp, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (n <= 0)
        return bytes;
    std::wstring wide(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(cp, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), n);
    return to_utf8(wide);
}

bool is_https(const std::string& url)
{
    return lower(url.substr(0, 8)) == "https://";
}

} // namespace

std::string decode_mime_words(const std::string& text)
{
    std::string out;
    size_t pos = 0;
    bool last_was_word = false;
    std::string pending_space;
    while (pos < text.size()) {
        const size_t start = text.find("=?", pos);
        if (start == std::string::npos) {
            out += pending_space + text.substr(pos);
            return out;
        }
        // =?charset?enc?data?=
        const size_t q1 = text.find('?', start + 2);
        const size_t q2 = q1 == std::string::npos ? q1 : text.find('?', q1 + 1);
        const size_t end = q2 == std::string::npos ? q2 : text.find("?=", q2 + 1);
        if (q1 == std::string::npos || q2 != q1 + 2 || end == std::string::npos) {
            out += pending_space + text.substr(pos, start + 2 - pos);
            pending_space.clear();
            last_was_word = false;
            pos = start + 2;
            continue;
        }
        const std::string between = text.substr(pos, start - pos);
        const bool only_space = std::all_of(between.begin(), between.end(), [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
        // Whitespace between two encoded words is dropped (RFC 2047, 6.2).
        if (!(last_was_word && only_space))
            out += between;
        const std::string charset = text.substr(start + 2, q1 - start - 2);
        const char encoding = static_cast<char>(std::toupper(static_cast<unsigned char>(text[q1 + 1])));
        const std::string data = text.substr(q2 + 1, end - q2 - 1);
        std::optional<std::string> bytes;
        if (encoding == 'B')
            bytes = base64_decode(data);
        else if (encoding == 'Q')
            bytes = q_decode(data);
        if (bytes)
            out += charset_to_utf8(*bytes, charset);
        else
            out += text.substr(start, end + 2 - start);
        last_was_word = true;
        pos = end + 2;
    }
    return out;
}

Address parse_from(const std::string& raw)
{
    Address a;
    const std::string header = trim(raw);
    const size_t lt = header.rfind('<');
    const size_t gt = lt == std::string::npos ? lt : header.find('>', lt);
    if (lt != std::string::npos && gt != std::string::npos) {
        a.email = lower(trim(std::string_view(header).substr(lt + 1, gt - lt - 1)));
        std::string name = trim(std::string_view(header).substr(0, lt));
        if (name.size() >= 2 && name.front() == '"' && name.back() == '"') {
            std::string unquoted;
            for (size_t i = 1; i + 1 < name.size(); ++i) {
                if (name[i] == '\\' && i + 2 < name.size())
                    ++i;
                unquoted.push_back(name[i]);
            }
            name = unquoted;
        }
        a.name = trim(decode_mime_words(name));
    } else {
        std::string rest = header;
        if (const size_t paren = rest.find('('); paren != std::string::npos) {
            const size_t close = rest.find(')', paren);
            a.name = trim(decode_mime_words(rest.substr(paren + 1, (close == std::string::npos ? rest.size() : close) - paren - 1)));
            rest = rest.substr(0, paren);
        }
        a.email = lower(trim(rest));
    }
    if (a.name == a.email)
        a.name.clear();
    return a;
}

Unsubscribe parse_list_unsubscribe(const std::string& header, const std::string& post_header)
{
    Unsubscribe u;
    size_t pos = 0;
    while ((pos = header.find('<', pos)) != std::string::npos) {
        const size_t end = header.find('>', pos);
        if (end == std::string::npos)
            break;
        std::string link = trim(std::string_view(header).substr(pos + 1, end - pos - 1));
        link.erase(std::remove_if(link.begin(), link.end(), [](char c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t'; }), link.end());
        if (u.https.empty() && is_https(link))
            u.https = link;
        else if (u.mailto.empty() && lower(link.substr(0, 7)) == "mailto:")
            u.mailto = link;
        pos = end + 1;
    }
    std::string post = lower(post_header);
    post.erase(std::remove_if(post.begin(), post.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)); }), post.end());
    u.one_click = !u.https.empty() && post.find("list-unsubscribe=one-click") != std::string::npos;
    return u;
}

Tab tab_of(const std::vector<std::string>& labels)
{
    for (const auto& l : labels) {
        if (l == "CATEGORY_PROMOTIONS")
            return Tab::Promotions;
        if (l == "CATEGORY_UPDATES")
            return Tab::Updates;
        if (l == "CATEGORY_SOCIAL")
            return Tab::Social;
        if (l == "CATEGORY_FORUMS")
            return Tab::Forums;
    }
    return Tab::Primary;
}

const wchar_t* tab_name(Tab t)
{
    switch (t) {
    case Tab::Primary: return L"Principale";
    case Tab::Promotions: return L"Promozioni";
    case Tab::Updates: return L"Aggiornamenti";
    case Tab::Social: return L"Social";
    case Tab::Forums: return L"Forum";
    }
    return L"";
}

std::string analysis_query(int months)
{
    return std::format("newer_than:{}m -in:sent -in:chats -in:drafts", months);
}

AccountAnalysis summarize(const std::string& account, int months, const std::vector<MessageMeta>& messages)
{
    AccountAnalysis a;
    a.account = account;
    a.months = months;
    a.messages = messages.size();
    a.analyzed_at = fmt::now_utc_ticks();

    struct Acc {
        SenderSummary s;
        int64_t unsubscribe_ms = -1;
        int64_t name_ms = -1;
        size_t tabs[5] = {};
    };
    std::map<std::string, Acc> by_email;
    for (const MessageMeta& m : messages) {
        const Address from = parse_from(m.from);
        if (from.email.empty())
            continue;
        Acc& acc = by_email[from.email];
        SenderSummary& s = acc.s;
        if (s.count == 0) {
            s.account = account;
            s.from.email = from.email;
        }
        ++s.count;
        if (std::find(m.labels.begin(), m.labels.end(), "UNREAD") != m.labels.end())
            ++s.unread;
        s.bytes += m.size;
        ++acc.tabs[static_cast<int>(tab_of(m.labels))];
        if (m.internal_ms >= s.last_ms) {
            s.last_ms = m.internal_ms;
            s.last_subject = decode_mime_words(m.subject);
        }
        if (!from.name.empty() && m.internal_ms >= acc.name_ms) {
            s.from.name = from.name;
            acc.name_ms = m.internal_ms;
        }
        if (!m.list_unsubscribe.empty() && m.internal_ms >= acc.unsubscribe_ms) {
            const Unsubscribe u = parse_list_unsubscribe(m.list_unsubscribe, m.list_unsubscribe_post);
            if (u.any()) {
                s.unsubscribe = u;
                acc.unsubscribe_ms = m.internal_ms;
            }
        }
        s.ids.push_back(m.id);
    }
    for (auto& [email, acc] : by_email) {
        const auto most = std::max_element(std::begin(acc.tabs), std::end(acc.tabs));
        acc.s.tab = static_cast<Tab>(most - std::begin(acc.tabs));
        a.senders.push_back(std::move(acc.s));
    }
    std::stable_sort(a.senders.begin(), a.senders.end(), [](const SenderSummary& x, const SenderSummary& y) {
        return x.count != y.count ? x.count > y.count : x.last_ms > y.last_ms;
    });
    return a;
}

Totals totals_of(const std::vector<const SenderSummary*>& senders)
{
    Totals t;
    for (const SenderSummary* s : senders) {
        ++t.senders;
        if (s->unsubscribe.any())
            ++t.subscriptions;
        t.messages += s->count;
        t.unread += s->unread;
        t.bytes += s->bytes;
    }
    return t;
}

std::wstring totals_text(const Totals& t)
{
    return std::format(L"{} {} tra {} {} · {} mail mai aperte su {}", fmt::number(t.subscriptions), t.subscriptions == 1 ? L"iscrizione" : L"iscrizioni",
                       fmt::number(t.senders), t.senders == 1 ? L"mittente" : L"mittenti", fmt::number(t.unread), fmt::number(t.messages));
}

bool one_click_unsubscribe(const std::string& url, std::wstring* error)
{
    std::wstring why;
    if (!is_public_https_url(to_wide(url), &why)) {
        if (error)
            *error = why;
        return false;
    }
    HttpRequest req;
    req.method = L"POST";
    req.url = to_wide(url);
    req.headers = { { L"Content-Type", L"application/x-www-form-urlencoded" } };
    req.body = "List-Unsubscribe=One-Click";
    req.timeout_ms = 20000;
    const HttpResponse r = http_request(req, UrlPolicy::PublicHttps);
    if (!r.ok) {
        if (error)
            *error = L"Il sito non risponde: " + r.error;
        return false;
    }
    if (r.status >= 200 && r.status < 300)
        return true;
    if (error)
        *error = r.status >= 300 && r.status < 400 ? std::format(L"Il sito ha risposto con un reindirizzamento ({}), che non si segue: usa il link.", r.status)
                                                    : std::format(L"Il sito ha risposto con l'errore {}.", r.status);
    return false;
}

} // namespace md::mail
