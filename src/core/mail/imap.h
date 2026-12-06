#pragma once

// Gmail over IMAP (plan, 5.8): login with an app password, the special folders, Gmail searches
// (X-GM-RAW), the headers of the messages (BODY.PEEK: they stay unread) and the move to the trash.
// The parsing is separate from the connection, for tests.

#include "core/mail/analysis.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace md::mail {

inline constexpr const wchar_t* kGmailImapHost = L"imap.gmail.com";
inline constexpr unsigned short kGmailImapPort = 993;

// ---------------------------------------------------------------- parsing (pure)

struct ImapValue {
    enum class Kind { Atom, String, List, Nil };
    Kind kind = Kind::Atom;
    std::string text;              // atom or string (literals included)
    std::vector<ImapValue> items;  // list
};
// Values of a response line, literals ({N}\r\n...) included. Atoms keep [...] sections whole
// ("BODY[HEADER.FIELDS (FROM)]").
std::vector<ImapValue> parse_imap_values(std::string_view text);

// "abc" with \ and " escaped.
std::string imap_quote(std::string_view text);
// Compact UID set: {1,2,3,7,9,10} -> "1:3,7,9:10". The input must be sorted.
std::string uid_set(const std::vector<uint32_t>& sorted_uids);
// "07-Dec-2026 10:00:00 +0100" -> Unix ms; nullopt if malformed.
std::optional<int64_t> parse_internal_date(std::string_view text);
// Header block ("From: a\r\n b\r\nSubject: x\r\n") -> value of one header, unfolded.
std::string header_field(std::string_view block, std::string_view name);
// "* SEARCH 1 2 3" -> {1,2,3}
std::vector<uint32_t> parse_search(std::string_view line);
// "* 12 FETCH (UID 5 FLAGS (\Seen) ...)" -> message; nullopt if not a FETCH with a UID.
std::optional<MessageMeta> parse_fetch(std::string_view line);

struct ImapFolders {
    std::string all, trash;  // as the server names them ("[Gmail]/Tutti i messaggi", "[Gmail]/Cestino")
};
// From the "* LIST (...) "/" name" lines: the folders flagged \All and \Trash.
ImapFolders parse_folders(const std::vector<std::string>& list_lines);

// ---------------------------------------------------------------- connection

class ImapTransport {
public:
    virtual ~ImapTransport() = default;
    virtual bool send(std::string_view data, std::wstring* error) = 0;
    virtual bool receive(std::string& out, std::wstring* error) = 0;  // appends some bytes
};

// TLS to imap.gmail.com:993.
std::unique_ptr<ImapTransport> connect_gmail_imap(const std::atomic<bool>* cancel, std::wstring* error);

enum class LoginError {
    None,
    Network,          // no connection
    Rejected,         // wrong or revoked app password
    NeedAppPassword,  // the normal Google password was used
    ImapDisabled,
    Other,
};

using Progress = std::function<void(size_t done, size_t total)>;

class GmailImap {
public:
    explicit GmailImap(std::unique_ptr<ImapTransport> transport) : t_(std::move(transport)) {}

    // Reads the greeting and logs in. `kind` says why it failed.
    bool login(const std::string& email, const std::string& app_password, LoginError& kind, std::wstring* error);
    bool folders(ImapFolders& out, std::wstring* error);
    // EXAMINE (read-only) or SELECT. `uidvalidity` identifies the numbering of the UIDs.
    bool open(const std::string& folder, bool read_only, uint32_t& uidvalidity, std::wstring* error);
    bool search(const std::string& gmail_query, std::vector<uint32_t>& uids, std::wstring* error);
    bool fetch_headers(const std::vector<uint32_t>& uids, std::vector<MessageMeta>& out, const Progress& progress, std::wstring* error);
    // UID MOVE to `folder`, in blocks. `moved` counts the UIDs of the blocks the server accepted.
    bool move(const std::vector<uint32_t>& uids, const std::string& folder, size_t& moved, const Progress& progress, std::wstring* error);
    void logout();

private:
    // Sends a command with a new tag and reads up to its tagged answer. Untagged lines go to `untagged`.
    // False on a connection error or a NO/BAD answer (then `error` has the server's text).
    bool command(const std::string& text, std::vector<std::string>* untagged, std::wstring* error);
    bool read_line(std::string& line, std::wstring* error);

    std::unique_ptr<ImapTransport> t_;
    std::string buffer_;
    unsigned tag_ = 0;
    std::string last_status_;  // text of the last tagged answer, for the login errors
};

} // namespace md::mail
