#include "core/mail/imap.h"

#include "platform/strings.h"
#include "platform/tls.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>

namespace md::mail {
namespace {

constexpr size_t kFetchBlock = 500;
constexpr size_t kMoveBlock = 500;
constexpr unsigned long kReadTimeoutMs = 60000;

bool iequals(std::string_view a, std::string_view b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

bool istarts_with(std::string_view s, std::string_view prefix)
{
    return s.size() >= prefix.size() && iequals(s.substr(0, prefix.size()), prefix);
}

bool icontains(std::string_view s, std::string_view what)
{
    if (what.size() > s.size())
        return false;
    for (size_t i = 0; i + what.size() <= s.size(); ++i)
        if (iequals(s.substr(i, what.size()), what))
            return true;
    return false;
}

std::optional<uint64_t> number(std::string_view s)
{
    uint64_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size())
        return std::nullopt;
    return v;
}

class Parser {
public:
    explicit Parser(std::string_view s) : s_(s) {}

    std::vector<ImapValue> values(bool in_list)
    {
        std::vector<ImapValue> out;
        for (;;) {
            skip_spaces();
            if (i_ >= s_.size())
                return out;
            const char c = s_[i_];
            if (c == ')') {
                if (in_list)
                    ++i_;
                return out;
            }
            if (c == '\r' || c == '\n') {
                ++i_;
                continue;
            }
            out.push_back(value());
        }
    }

private:
    void skip_spaces()
    {
        while (i_ < s_.size() && s_[i_] == ' ')
            ++i_;
    }

    ImapValue value()
    {
        ImapValue v;
        const char c = s_[i_];
        if (c == '(') {
            ++i_;
            v.kind = ImapValue::Kind::List;
            v.items = values(true);
            return v;
        }
        if (c == '"') {
            ++i_;
            v.kind = ImapValue::Kind::String;
            while (i_ < s_.size() && s_[i_] != '"') {
                if (s_[i_] == '\\' && i_ + 1 < s_.size())
                    ++i_;
                v.text.push_back(s_[i_++]);
            }
            ++i_; // closing quote
            return v;
        }
        if (c == '{') {
            const size_t close = s_.find('}', i_);
            if (close != std::string_view::npos) {
                std::string_view digits = s_.substr(i_ + 1, close - i_ - 1);
                if (!digits.empty() && digits.back() == '+')
                    digits.remove_suffix(1);
                const auto n = number(digits);
                size_t start = close + 1;
                if (s_.compare(start, 2, "\r\n") == 0)
                    start += 2;
                if (n && start + *n <= s_.size()) {
                    v.kind = ImapValue::Kind::String;
                    v.text = std::string(s_.substr(start, static_cast<size_t>(*n)));
                    i_ = start + static_cast<size_t>(*n);
                    return v;
                }
            }
        }
        // Atom; a [...] section stays whole, spaces and parentheses included.
        const size_t start = i_;
        int depth = 0;
        while (i_ < s_.size()) {
            const char x = s_[i_];
            if (x == '[')
                ++depth;
            else if (x == ']' && depth > 0)
                --depth;
            else if (depth == 0 && (x == ' ' || x == '(' || x == ')' || x == '\r' || x == '\n'))
                break;
            ++i_;
        }
        if (i_ == start)
            ++i_; // never stall on an unexpected character
        v.text = std::string(s_.substr(start, i_ - start));
        if (iequals(v.text, "NIL"))
            v.kind = ImapValue::Kind::Nil;
        return v;
    }

    std::string_view s_;
    size_t i_ = 0;
};

int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

class TlsTransport final : public ImapTransport {
public:
    bool open(const std::atomic<bool>* cancel, std::wstring* error)
    {
        return conn_.connect(kGmailImapHost, kGmailImapPort, kReadTimeoutMs, cancel, error);
    }
    bool send(std::string_view data, std::wstring* error) override { return conn_.send(data, error); }
    bool receive(std::string& out, std::wstring* error) override { return conn_.receive(out, error); }

private:
    TlsConnection conn_;
};

} // namespace

std::vector<ImapValue> parse_imap_values(std::string_view text)
{
    return Parser(text).values(false);
}

std::string imap_quote(std::string_view text)
{
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\')
            out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string uid_set(const std::vector<uint32_t>& uids)
{
    std::string out;
    for (size_t i = 0; i < uids.size();) {
        size_t j = i;
        while (j + 1 < uids.size() && uids[j + 1] == uids[j] + 1)
            ++j;
        if (!out.empty())
            out.push_back(',');
        out += std::to_string(uids[i]);
        if (j > i)
            out += ":" + std::to_string(uids[j]);
        i = j + 1;
    }
    return out;
}

std::optional<int64_t> parse_internal_date(std::string_view text)
{
    // dd-Mon-yyyy hh:mm:ss +zzzz (the day may have a leading space)
    while (!text.empty() && text.front() == ' ')
        text.remove_prefix(1);
    static constexpr const char* months[] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
    const size_t d1 = text.find('-');
    const size_t d2 = d1 == std::string_view::npos ? d1 : text.find('-', d1 + 1);
    if (d2 == std::string_view::npos || text.size() < d2 + 20)
        return std::nullopt;
    const auto day = number(text.substr(0, d1));
    const std::string_view mon = text.substr(d1 + 1, d2 - d1 - 1);
    const auto year = number(text.substr(d2 + 1, 4));
    const std::string_view time = text.substr(d2 + 6, 8);
    const std::string_view zone = text.substr(d2 + 15, 5);
    unsigned month = 0;
    for (unsigned m = 0; m < 12; ++m)
        if (iequals(mon, months[m]))
            month = m + 1;
    const auto hh = number(time.substr(0, 2));
    const auto mm = number(time.substr(3, 2));
    const auto ss = number(time.substr(6, 2));
    const auto zh = number(zone.substr(1, 2));
    const auto zm = number(zone.substr(3, 2));
    if (!day || !year || !month || !hh || !mm || !ss || !zh || !zm || (zone[0] != '+' && zone[0] != '-'))
        return std::nullopt;
    int64_t seconds = days_from_civil(static_cast<int64_t>(*year), month, static_cast<unsigned>(*day)) * 86400 +
                      static_cast<int64_t>(*hh * 3600 + *mm * 60 + *ss);
    const int64_t offset = static_cast<int64_t>(*zh * 3600 + *zm * 60);
    seconds += zone[0] == '+' ? -offset : offset;
    return seconds * 1000;
}

std::string header_field(std::string_view block, std::string_view name)
{
    std::string value;
    bool in_field = false;
    size_t pos = 0;
    while (pos < block.size()) {
        size_t end = block.find('\n', pos);
        if (end == std::string_view::npos)
            end = block.size();
        std::string_view line = block.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        pos = end + 1;
        if (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
            if (in_field) {
                while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
                    line.remove_prefix(1);
                value += " ";
                value += line;
            }
            continue;
        }
        if (in_field)
            break; // only the first occurrence
        const size_t colon = line.find(':');
        if (colon != std::string_view::npos && iequals(line.substr(0, colon), name)) {
            in_field = true;
            std::string_view v = line.substr(colon + 1);
            while (!v.empty() && (v.front() == ' ' || v.front() == '\t'))
                v.remove_prefix(1);
            value = std::string(v);
        }
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
        value.pop_back();
    return value;
}

std::vector<uint32_t> parse_search(std::string_view line)
{
    std::vector<uint32_t> out;
    const auto v = parse_imap_values(line);
    if (v.size() < 2 || v[0].text != "*" || !iequals(v[1].text, "SEARCH"))
        return out;
    for (size_t i = 2; i < v.size(); ++i)
        if (const auto n = number(v[i].text); n && *n <= UINT32_MAX)
            out.push_back(static_cast<uint32_t>(*n));
    return out;
}

std::optional<MessageMeta> parse_fetch(std::string_view line)
{
    const auto v = parse_imap_values(line);
    if (v.size() < 4 || v[0].text != "*" || !iequals(v[2].text, "FETCH") || v[3].kind != ImapValue::Kind::List)
        return std::nullopt;
    const auto& items = v[3].items;
    MessageMeta m;
    bool seen = false;
    for (size_t i = 0; i + 1 < items.size(); i += 2) {
        const std::string& key = items[i].text;
        const ImapValue& value = items[i + 1];
        if (iequals(key, "UID"))
            m.id = value.text;
        else if (iequals(key, "FLAGS")) {
            for (const auto& f : value.items)
                seen = seen || iequals(f.text, "\\Seen");
        } else if (iequals(key, "INTERNALDATE"))
            m.internal_ms = parse_internal_date(value.text).value_or(0);
        else if (iequals(key, "RFC822.SIZE"))
            m.size = number(value.text).value_or(0);
        else if (istarts_with(key, "BODY[")) {
            m.from = header_field(value.text, "From");
            m.subject = header_field(value.text, "Subject");
            m.list_unsubscribe = header_field(value.text, "List-Unsubscribe");
            m.list_unsubscribe_post = header_field(value.text, "List-Unsubscribe-Post");
        }
    }
    if (m.id.empty())
        return std::nullopt;
    if (!seen)
        m.labels.push_back("UNREAD");
    return m;
}

ImapFolders parse_folders(const std::vector<std::string>& lines)
{
    ImapFolders f;
    for (const auto& line : lines) {
        const auto v = parse_imap_values(line);
        // * LIST (flags) delimiter name
        if (v.size() < 5 || v[0].text != "*" || !iequals(v[1].text, "LIST") || v[2].kind != ImapValue::Kind::List)
            continue;
        const std::string& name = v[4].text;
        for (const auto& flag : v[2].items) {
            if (iequals(flag.text, "\\All") && f.all.empty())
                f.all = name;
            else if (iequals(flag.text, "\\Trash") && f.trash.empty())
                f.trash = name;
        }
    }
    return f;
}

std::unique_ptr<ImapTransport> connect_gmail_imap(const std::atomic<bool>* cancel, std::wstring* error)
{
    auto t = std::make_unique<TlsTransport>();
    if (!t->open(cancel, error))
        return nullptr;
    return t;
}

bool GmailImap::read_line(std::string& line, std::wstring* error)
{
    size_t segment = 0;  // start of the current piece of line (after the last literal)
    size_t scan = 0;     // where to look for the next CRLF
    for (;;) {
        const size_t crlf = buffer_.find("\r\n", scan);
        if (crlf == std::string::npos) {
            scan = std::max(segment, buffer_.size() > 0 ? buffer_.size() - 1 : 0);
            if (!t_->receive(buffer_, error))
                return false;
            continue;
        }
        // A line ending with {N} is followed by N bytes of literal, then the line goes on.
        if (crlf > 0 && buffer_[crlf - 1] == '}') {
            const size_t open = buffer_.rfind('{', crlf);
            if (open != std::string::npos && open >= segment) {
                std::string_view digits(buffer_.data() + open + 1, crlf - open - 2);
                if (!digits.empty() && digits.back() == '+')
                    digits.remove_suffix(1);
                if (const auto n = number(digits)) {
                    const size_t need = crlf + 2 + static_cast<size_t>(*n);
                    while (buffer_.size() < need)
                        if (!t_->receive(buffer_, error))
                            return false;
                    segment = scan = need;
                    continue;
                }
            }
        }
        line = buffer_.substr(0, crlf);
        buffer_.erase(0, crlf + 2);
        return true;
    }
}

bool GmailImap::command(const std::string& text, std::vector<std::string>* untagged, std::wstring* error)
{
    const std::string tag = std::format("a{}", ++tag_);
    if (!t_->send(tag + " " + text + "\r\n", error))
        return false;
    for (;;) {
        std::string line;
        if (!read_line(line, error))
            return false;
        if (line.starts_with(tag + " ")) {
            last_status_ = line.substr(tag.size() + 1);
            if (istarts_with(last_status_, "OK"))
                return true;
            if (error) {
                std::string message = last_status_;
                if (istarts_with(message, "NO ") || istarts_with(message, "BAD "))
                    message = message.substr(message.find(' ') + 1);
                *error = L"Gmail ha risposto: " + to_wide(message);
            }
            return false;
        }
        if (untagged && line.starts_with("* "))
            untagged->push_back(std::move(line));
        else if (line.starts_with("* ") && (icontains(line, "[ALERT]") || icontains(line, "[WEBALERT")))
            last_status_ = line; // kept for the login errors
    }
}

bool GmailImap::login(const std::string& email, const std::string& app_password, LoginError& kind, std::wstring* error)
{
    kind = LoginError::None;
    std::string greeting;
    if (!read_line(greeting, error)) {
        kind = LoginError::Network;
        return false;
    }
    if (!istarts_with(greeting, "* OK")) {
        kind = LoginError::Other;
        if (error)
            *error = L"Il server di Gmail non è pronto: " + to_wide(greeting);
        return false;
    }
    std::vector<std::string> untagged;
    std::wstring server_error;
    if (command("LOGIN " + imap_quote(email) + " " + imap_quote(app_password), &untagged, &server_error))
        return true;
    std::string all = last_status_;
    for (const auto& u : untagged)
        all += " " + u;
    if (all.empty() || server_error.starts_with(L"connessione") || server_error.starts_with(L"il server")) {
        kind = LoginError::Network;
        if (error)
            *error = server_error;
        return false;
    }
    if (icontains(all, "Application-specific password required")) {
        kind = LoginError::NeedAppPassword;
        if (error)
            *error = L"Google chiede una password per le app, non la password normale dell'account.";
    } else if (icontains(all, "not enabled for IMAP") || icontains(all, "IMAP access is disabled")) {
        kind = LoginError::ImapDisabled;
        if (error)
            *error = L"IMAP è disattivato per questa casella: attivalo in Gmail, Impostazioni → Inoltro e POP/IMAP.";
    } else if (icontains(all, "AUTHENTICATIONFAILED") || icontains(all, "Invalid credentials")) {
        kind = LoginError::Rejected;
        if (error)
            *error = L"Google non accetta indirizzo e codice: controlla l'indirizzo, oppure il codice è stato revocato. Creane uno nuovo.";
    } else {
        kind = LoginError::Other;
        if (error)
            *error = server_error;
    }
    return false;
}

bool GmailImap::folders(ImapFolders& out, std::wstring* error)
{
    std::vector<std::string> lines;
    if (!command("LIST \"\" \"*\"", &lines, error))
        return false;
    out = parse_folders(lines);
    if (out.all.empty() || out.trash.empty()) {
        if (error)
            *error = L"Non trovo le cartelle «Tutti i messaggi» e «Cestino»: è davvero una casella Gmail? In Gmail, Impostazioni → "
                     L"Etichette, devono essere visibili in IMAP.";
        return false;
    }
    return true;
}

bool GmailImap::open(const std::string& folder, bool read_only, uint32_t& uidvalidity, std::wstring* error)
{
    std::vector<std::string> lines;
    if (!command(std::string(read_only ? "EXAMINE " : "SELECT ") + imap_quote(folder), &lines, error))
        return false;
    uidvalidity = 0;
    for (const auto& l : lines) {
        const size_t p = l.find("[UIDVALIDITY ");
        if (p != std::string::npos) {
            const size_t start = p + 13;
            const size_t end = l.find(']', start);
            uidvalidity = static_cast<uint32_t>(number(std::string_view(l).substr(start, end - start)).value_or(0));
        }
    }
    return true;
}

bool GmailImap::search(const std::string& gmail_query, std::vector<uint32_t>& uids, std::wstring* error)
{
    std::vector<std::string> lines;
    if (!command("UID SEARCH X-GM-RAW " + imap_quote(gmail_query), &lines, error))
        return false;
    uids.clear();
    for (const auto& l : lines) {
        const auto part = parse_search(l);
        uids.insert(uids.end(), part.begin(), part.end());
    }
    std::sort(uids.begin(), uids.end());
    uids.erase(std::unique(uids.begin(), uids.end()), uids.end());
    return true;
}

bool GmailImap::fetch_headers(const std::vector<uint32_t>& uids, std::vector<MessageMeta>& out, const Progress& progress, std::wstring* error)
{
    out.clear();
    for (size_t i = 0; i < uids.size(); i += kFetchBlock) {
        std::vector<uint32_t> block(uids.begin() + static_cast<std::ptrdiff_t>(i),
                                    uids.begin() + static_cast<std::ptrdiff_t>(std::min(uids.size(), i + kFetchBlock)));
        std::vector<std::string> lines;
        if (!command("UID FETCH " + uid_set(block) +
                         " (UID FLAGS INTERNALDATE RFC822.SIZE BODY.PEEK[HEADER.FIELDS (FROM SUBJECT LIST-UNSUBSCRIBE "
                         "LIST-UNSUBSCRIBE-POST)])",
                     &lines, error))
            return false;
        for (const auto& l : lines)
            if (auto m = parse_fetch(l))
                out.push_back(std::move(*m));
        if (progress)
            progress(std::min(uids.size(), i + kFetchBlock), uids.size());
    }
    return true;
}

bool GmailImap::move(const std::vector<uint32_t>& uids, const std::string& folder, size_t& moved, const Progress& progress,
                     std::wstring* error)
{
    moved = 0;
    for (size_t i = 0; i < uids.size(); i += kMoveBlock) {
        std::vector<uint32_t> block(uids.begin() + static_cast<std::ptrdiff_t>(i),
                                    uids.begin() + static_cast<std::ptrdiff_t>(std::min(uids.size(), i + kMoveBlock)));
        if (!command("UID MOVE " + uid_set(block) + " " + imap_quote(folder), nullptr, error))
            return false;
        moved += block.size();
        if (progress)
            progress(moved, uids.size());
    }
    return true;
}

void GmailImap::logout()
{
    std::wstring ignored;
    command("LOGOUT", nullptr, &ignored);
}

} // namespace md::mail
