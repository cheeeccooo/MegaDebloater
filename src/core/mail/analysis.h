#pragma once

// Analysis of a Gmail box from the message headers only (plan, 5.8): senders, opened and never
// opened mails, size, tab, unsubscribe methods. Pure functions, for tests; the one network call
// is one_click_unsubscribe().

#include <cstdint>
#include <string>
#include <vector>

namespace md::mail {

// One message as read from the server: headers only, never the body.
struct MessageMeta {
    std::string id;                   // IMAP UID in "Tutti i messaggi"
    std::vector<std::string> labels;  // "UNREAD", "CATEGORY_PROMOTIONS"...
    int64_t internal_ms = 0;          // arrival, Unix milliseconds
    uint64_t size = 0;
    std::string from, subject, list_unsubscribe, list_unsubscribe_post;
};

// "=?UTF-8?B?...?=" and "=?ISO-8859-1?Q?...?=" words (RFC 2047) decoded to UTF-8.
std::string decode_mime_words(const std::string& text);

struct Address {
    std::string name;   // decoded display name, may be empty
    std::string email;  // lowercase
};
// "Name <a@b.c>", "\"Name, Inc\" <a@b.c>", "a@b.c (Name)", "a@b.c".
Address parse_from(const std::string& header);

struct Unsubscribe {
    std::string https;   // first https link, if any (plain http links are ignored)
    std::string mailto;  // first mailto link, if any (shown only, never sent by the app)
    bool one_click = false;  // RFC 8058: https link + "List-Unsubscribe-Post: List-Unsubscribe=One-Click"
    bool any() const { return !https.empty() || !mailto.empty(); }
};
Unsubscribe parse_list_unsubscribe(const std::string& header, const std::string& post_header);

enum class Tab { Primary, Promotions, Updates, Social, Forums };
Tab tab_of(const std::vector<std::string>& labels);
const wchar_t* tab_name(Tab t);  // "Principale", "Promozioni"...

struct SenderSummary {
    std::string account;  // the box that received the mails
    Address from;
    size_t count = 0;
    size_t unread = 0;     // never opened (label UNREAD)
    uint64_t bytes = 0;
    int64_t last_ms = 0;   // most recent mail, Unix ms
    std::string last_subject;
    Tab tab = Tab::Primary;   // tab of most of the mails
    Unsubscribe unsubscribe;  // from the most recent mail that has one
    std::vector<std::string> ids;  // the messages found in the period, for the trash

    size_t opened() const { return count - unread; }
};

struct AccountAnalysis {
    std::string account;
    int months = 12;
    size_t messages = 0;
    bool truncated = false;   // more than the limit in the period
    int64_t analyzed_at = 0;  // UTC ticks
    std::string folder;       // "Tutti i messaggi" as the server names it
    uint32_t uidvalidity = 0; // the ids are valid only while this does not change
    std::vector<SenderSummary> senders;  // most mails first
};

inline constexpr size_t kMaxMessagesPerBox = 5000;
// Gmail search (X-GM-RAW) of the analysed period: "newer_than:12m -in:sent -in:chats -in:drafts".
std::string analysis_query(int months);

AccountAnalysis summarize(const std::string& account, int months, const std::vector<MessageMeta>& messages);

struct Totals {
    size_t senders = 0, subscriptions = 0, messages = 0, unread = 0;
    uint64_t bytes = 0;
};
Totals totals_of(const std::vector<const SenderSummary*>& senders);
// "206 iscrizioni tra 600 mittenti · 2.570 mail mai aperte su 4.292"
std::wstring totals_text(const Totals& t);

// RFC 8058: POST "List-Unsubscribe=One-Click" to a public https address, no redirects.
bool one_click_unsubscribe(const std::string& url, std::wstring* error);

} // namespace md::mail
