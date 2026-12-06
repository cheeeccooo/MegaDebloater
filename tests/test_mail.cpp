#include "core/mail/analysis.h"
#include "core/mail/guide.h"
#include "core/mail/imap.h"
#include "core/mail/store.h"
#include "core/settings.h"
#include "platform/crypto.h"
#include "platform/http.h"
#include "platform/strings.h"
#include "platform/tls.h"

#include <doctest/doctest.h>

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace md;
using namespace md::mail;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    fs::path path;
    TempFolder()
    {
        static int counter = 0;
        path = fs::temp_directory_path() / (L"md_mail_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()) +
                                            L"_" + std::to_wstring(++counter));
        fs::create_directories(path);
    }
    ~TempFolder()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

MessageMeta message(const std::string& id, const std::string& from, int64_t ms, std::vector<std::string> labels, uint64_t size = 1000,
                    const std::string& unsub = {}, const std::string& post = {})
{
    MessageMeta m;
    m.id = id;
    m.from = from;
    m.internal_ms = ms;
    m.labels = std::move(labels);
    m.size = size;
    m.subject = "Oggetto " + id;
    m.list_unsubscribe = unsub;
    m.list_unsubscribe_post = post;
    return m;
}

std::string read_text(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// A server that answers each command (matched by its text after the tag) with a script. The data
// comes out 7 bytes at a time to exercise the reading of lines and literals.
class ScriptedServer final : public ImapTransport {
public:
    std::string greeting = "* OK Gimap ready\r\n";
    // command prefix -> untagged lines; for LOGIN an answer starting with "NO" is the tagged answer
    std::vector<std::pair<std::string, std::string>> script;
    std::vector<std::string> received;

    bool send(std::string_view data, std::wstring*) override
    {
        const std::string line(data);
        received.push_back(line);
        const size_t space = line.find(' ');
        const std::string tag = line.substr(0, space);
        const std::string command = line.substr(space + 1, line.size() - space - 3);
        std::string untagged;
        std::string tagged = "OK done";
        for (const auto& [prefix, answer] : script)
            if (command.starts_with(prefix)) {
                if (answer.starts_with("NO"))
                    tagged = answer;
                else
                    untagged = answer;
                break;
            }
        pending_ += untagged + tag + " " + tagged + "\r\n";
        return true;
    }
    bool receive(std::string& out, std::wstring* error) override
    {
        if (!greeting.empty()) {
            pending_ = greeting + pending_;
            greeting.clear();
        }
        if (pending_.empty()) {
            if (error)
                *error = L"il server ha chiuso la connessione";
            return false;
        }
        const size_t n = std::min<size_t>(7, pending_.size());
        out += pending_.substr(0, n);
        pending_.erase(0, n);
        return true;
    }

private:
    std::string pending_;
};

} // namespace

TEST_CASE("sha256 and hex")
{
    CHECK(hex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hex(std::string("\x00\xff", 2)) == "00ff");
}

TEST_CASE("DPAPI round trip")
{
    const std::string plain = "abcdefghijklmnop \xc3\xa8 segreto";
    const auto blob = dpapi_protect(plain);
    REQUIRE(blob.has_value());
    CHECK(blob->find("segreto") == std::string::npos);
    CHECK(dpapi_unprotect(*blob).value() == plain);
    std::string broken = *blob;
    broken[broken.size() / 2] ^= 0x55;
    CHECK_FALSE(dpapi_unprotect(broken).has_value());
}

TEST_CASE("URL helpers")
{
    CHECK(url_encode("from:a@b.it é") == "from%3Aa%40b.it%20%C3%A9");
    const auto p = parse_url(L"https://example.com:8443/a/b?x=1");
    REQUIRE(p.has_value());
    CHECK(p->scheme == L"https");
    CHECK(p->host == L"example.com");
    CHECK(p->port == 8443);
    CHECK(p->path == L"/a/b?x=1");
}

TEST_CASE("only public https addresses are used for links found in e-mails")
{
    CHECK(is_public_https_url(L"https://news.example.com/unsub?id=1"));
    CHECK(is_public_https_url(L"https://8.8.8.8/u"));
    CHECK_FALSE(is_public_https_url(L"http://news.example.com/unsub"));
    CHECK_FALSE(is_public_https_url(L"https://localhost/x"));
    CHECK_FALSE(is_public_https_url(L"https://printer.local/x"));
    CHECK_FALSE(is_public_https_url(L"https://intranet/x"));
    CHECK_FALSE(is_public_https_url(L"https://127.0.0.1/x"));
    CHECK_FALSE(is_public_https_url(L"https://10.1.2.3/x"));
    CHECK_FALSE(is_public_https_url(L"https://192.168.1.1/x"));
    CHECK_FALSE(is_public_https_url(L"https://172.16.0.1/x"));
    CHECK_FALSE(is_public_https_url(L"https://169.254.169.254/x"));
    CHECK_FALSE(is_public_https_url(L"https://100.64.0.1/x"));
    CHECK_FALSE(is_public_https_url(L"https://[::1]/x"));
    CHECK_FALSE(is_public_https_url(L"https://[fe80::1]/x"));
    CHECK_FALSE(is_public_https_url(L"https://[fd00::1]/x"));
    CHECK_FALSE(is_public_https_url(L"https://[::ffff:192.168.1.1]/x"));
    CHECK_FALSE(is_public_https_url(L"javascript:alert(1)"));
}

TEST_CASE("plain http and private addresses are refused before any connection")
{
    HttpRequest req;
    req.url = L"http://example.com/";
    const HttpResponse r = http_request(req);
    CHECK_FALSE(r.ok);
    CHECK_FALSE(r.error.empty());
    req.url = L"https://192.168.1.1/";
    CHECK_FALSE(http_request(req, UrlPolicy::PublicHttps).ok);
    req.url = L"https://localhost/";
    CHECK_FALSE(http_request(req, UrlPolicy::PublicHttps).ok);
}

TEST_CASE("IMAP values, quoting and UID sets")
{
    auto v = parse_imap_values(R"(* LIST (\HasNoChildren \Trash) "/" "[Gmail]/Cestino")");
    REQUIRE(v.size() == 5);
    CHECK(v[2].kind == ImapValue::Kind::List);
    CHECK(v[2].items.size() == 2);
    CHECK(v[2].items[1].text == "\\Trash");
    CHECK(v[3].text == "/");
    CHECK(v[4].text == "[Gmail]/Cestino");

    v = parse_imap_values("* 1 FETCH (BODY[HEADER.FIELDS (FROM SUBJECT)] {5}\r\nab\"c) UID 7 X NIL)");
    REQUIRE(v.size() == 4);
    REQUIRE(v[3].items.size() == 6);
    CHECK(v[3].items[0].text == "BODY[HEADER.FIELDS (FROM SUBJECT)]");
    CHECK(v[3].items[1].kind == ImapValue::Kind::String);
    CHECK(v[3].items[1].text == "ab\"c)");
    CHECK(v[3].items[3].text == "7");
    CHECK(v[3].items[5].kind == ImapValue::Kind::Nil);

    CHECK(imap_quote(R"(a"b\c)") == R"("a\"b\\c")");
    CHECK(uid_set({ 1, 2, 3, 7, 9, 10 }) == "1:3,7,9:10");
    CHECK(uid_set({ 5 }) == "5");
    CHECK(uid_set({}) == "");
}

TEST_CASE("IMAP dates, headers, SEARCH and LIST")
{
    CHECK(parse_internal_date("01-Jan-1970 00:00:00 +0000").value() == 0);
    CHECK(parse_internal_date("07-Dec-2026 10:00:00 +0100").value() == 1796634000000LL);
    CHECK(parse_internal_date(" 7-Dec-2026 09:00:00 +0000").value() == 1796634000000LL);
    CHECK_FALSE(parse_internal_date("ieri").has_value());

    const std::string block = "From: \"Shop\" <news@shop.example>\r\nSubject: =?UTF-8?Q?Saldi?=\r\n"
                              "List-Unsubscribe: <mailto:u@shop.example>,\r\n <https://shop.example/u>\r\n\r\n";
    CHECK(header_field(block, "from") == "\"Shop\" <news@shop.example>");
    CHECK(header_field(block, "List-Unsubscribe") == "<mailto:u@shop.example>, <https://shop.example/u>");
    CHECK(header_field(block, "List-Unsubscribe-Post").empty());

    CHECK(parse_search("* SEARCH 4 10 2") == std::vector<uint32_t>{ 4, 10, 2 });
    CHECK(parse_search("* SEARCH").empty());

    const ImapFolders f = parse_folders({ R"(* LIST (\HasNoChildren) "/" "INBOX")", R"(* LIST (\All \HasNoChildren) "/" "[Gmail]/Tutti i messaggi")",
                                          R"(* LIST (\HasNoChildren \Trash) "/" "[Gmail]/Cestino")" });
    CHECK(f.all == "[Gmail]/Tutti i messaggi");
    CHECK(f.trash == "[Gmail]/Cestino");
}

TEST_CASE("IMAP FETCH response")
{
    const std::string headers = "From: Shop <news@shop.example>\r\nSubject: Saldi\r\nList-Unsubscribe: <https://shop.example/u>\r\n"
                                "List-Unsubscribe-Post: List-Unsubscribe=One-Click\r\n\r\n";
    const std::string line = "* 3 FETCH (UID 42 FLAGS (\\Seen \\Flagged) INTERNALDATE \"01-Jan-1970 00:00:01 +0000\" RFC822.SIZE 1234 "
                             "BODY[HEADER.FIELDS (FROM SUBJECT LIST-UNSUBSCRIBE LIST-UNSUBSCRIBE-POST)] {" +
                             std::to_string(headers.size()) + "}\r\n" + headers + ")";
    const auto m = parse_fetch(line);
    REQUIRE(m.has_value());
    CHECK(m->id == "42");
    CHECK(m->labels.empty()); // seen
    CHECK(m->internal_ms == 1000);
    CHECK(m->size == 1234);
    CHECK(m->from == "Shop <news@shop.example>");
    CHECK(m->subject == "Saldi");
    CHECK(m->list_unsubscribe == "<https://shop.example/u>");
    CHECK(m->list_unsubscribe_post == "List-Unsubscribe=One-Click");

    const auto unread = parse_fetch("* 4 FETCH (UID 43 FLAGS () RFC822.SIZE 10)");
    REQUIRE(unread.has_value());
    CHECK(unread->labels == std::vector<std::string>{ "UNREAD" });
    CHECK_FALSE(parse_fetch("* 4 FETCH (FLAGS (\\Seen))").has_value());
    CHECK_FALSE(parse_fetch("* 5 EXISTS").has_value());
}

TEST_CASE("Gmail IMAP session against a scripted server")
{
    const std::string headers = "From: Shop <news@shop.example>\r\nSubject: Saldi\r\n\r\n";
    auto server = std::make_unique<ScriptedServer>();
    ScriptedServer* srv = server.get();
    srv->script = {
        { "LOGIN", "" },
        { "LIST", "* LIST (\\All) \"/\" \"[Gmail]/All Mail\"\r\n* LIST (\\Trash) \"/\" \"[Gmail]/Trash\"\r\n" },
        { "EXAMINE", "* 3 EXISTS\r\n* OK [UIDVALIDITY 77] UIDs valid\r\n" },
        { "SELECT", "* OK [UIDVALIDITY 77] UIDs valid\r\n" },
        { "UID SEARCH", "* SEARCH 5 3 4\r\n" },
        { "UID FETCH", "* 1 FETCH (UID 3 FLAGS (\\Seen) RFC822.SIZE 100 BODY[HEADER.FIELDS (FROM SUBJECT)] {" + std::to_string(headers.size()) +
                           "}\r\n" + headers + ")\r\n* 2 FETCH (UID 4 FLAGS () RFC822.SIZE 200)\r\n" },
        { "UID MOVE", "* OK [COPYUID 1 3:4 10:11]\r\n" },
    };
    GmailImap imap(std::move(server));
    LoginError kind = LoginError::Other;
    std::wstring error;
    REQUIRE(imap.login("me@gmail.com", "abcdefghijklmnop", kind, &error));
    CHECK(kind == LoginError::None);
    CHECK(srv->received.back() == "a1 LOGIN \"me@gmail.com\" \"abcdefghijklmnop\"\r\n");

    ImapFolders f;
    REQUIRE(imap.folders(f, &error));
    CHECK(f.all == "[Gmail]/All Mail");
    CHECK(f.trash == "[Gmail]/Trash");

    uint32_t uidvalidity = 0;
    REQUIRE(imap.open(f.all, true, uidvalidity, &error));
    CHECK(uidvalidity == 77);
    CHECK(srv->received.back().find("EXAMINE \"[Gmail]/All Mail\"") != std::string::npos);

    std::vector<uint32_t> uids;
    REQUIRE(imap.search(analysis_query(12), uids, &error));
    CHECK(uids == std::vector<uint32_t>{ 3, 4, 5 });
    CHECK(srv->received.back().find("UID SEARCH X-GM-RAW \"newer_than:12m -in:sent -in:chats -in:drafts\"") != std::string::npos);

    std::vector<MessageMeta> messages;
    size_t last_progress = 0;
    REQUIRE(imap.fetch_headers(uids, messages, [&](size_t done, size_t) { last_progress = done; }, &error));
    CHECK(srv->received.back().find("UID FETCH 3:5 (") != std::string::npos);
    CHECK(srv->received.back().find("BODY.PEEK[HEADER.FIELDS") != std::string::npos);
    REQUIRE(messages.size() == 2);
    CHECK(messages[0].from == "Shop <news@shop.example>");
    CHECK(messages[1].labels == std::vector<std::string>{ "UNREAD" });
    CHECK(last_progress == 3);

    REQUIRE(imap.open(f.all, false, uidvalidity, &error));
    size_t moved = 0;
    REQUIRE(imap.move({ 3, 4 }, f.trash, moved, nullptr, &error));
    CHECK(moved == 2);
    CHECK(srv->received.back().find("UID MOVE 3:4 \"[Gmail]/Trash\"") != std::string::npos);
}

TEST_CASE("Gmail IMAP login errors")
{
    auto attempt = [](const std::string& answer) {
        auto server = std::make_unique<ScriptedServer>();
        server->script = { { "LOGIN", answer } };
        GmailImap imap(std::move(server));
        LoginError kind = LoginError::None;
        std::wstring error;
        CHECK_FALSE(imap.login("me@gmail.com", "x", kind, &error));
        CHECK_FALSE(error.empty());
        return kind;
    };
    CHECK(attempt("NO [AUTHENTICATIONFAILED] Invalid credentials (Failure)") == LoginError::Rejected);
    CHECK(attempt("NO [ALERT] Application-specific password required: https://support.google.com/accounts/answer/185833 (Failure)") ==
          LoginError::NeedAppPassword);
    CHECK(attempt("NO [ALERT] Your account is not enabled for IMAP use. (Failure)") == LoginError::ImapDisabled);
    CHECK(attempt("NO something else") == LoginError::Other);
}

TEST_CASE("From headers and MIME words")
{
    CHECK(decode_mime_words("=?UTF-8?B?Q2lhbyDDqA==?=") == "Ciao \xc3\xa8");
    CHECK(decode_mime_words("=?iso-8859-1?Q?Caf=E9_Roma?=") == "Caf\xc3\xa9 Roma");
    CHECK(decode_mime_words("=?UTF-8?Q?a?= =?UTF-8?Q?b?=") == "ab");
    CHECK(decode_mime_words("Plain =?UTF-8?Q?x?= text") == "Plain x text");
    CHECK(decode_mime_words("=?broken") == "=?broken");

    Address a = parse_from("Amazon <Store-News@Amazon.IT>");
    CHECK(a.name == "Amazon");
    CHECK(a.email == "store-news@amazon.it");
    a = parse_from("\"Rossi, Mario\" <mario@example.com>");
    CHECK(a.name == "Rossi, Mario");
    a = parse_from("=?UTF-8?B?w4hsaXRl?= <e@x.it>");
    CHECK(a.name == "\xc3\x88lite");
    a = parse_from("solo@example.com");
    CHECK(a.name.empty());
    CHECK(a.email == "solo@example.com");
    a = parse_from("x@example.com (Nome)");
    CHECK(a.name == "Nome");
    CHECK(a.email == "x@example.com");
}

TEST_CASE("List-Unsubscribe")
{
    Unsubscribe u = parse_list_unsubscribe("<mailto:u@list.example?subject=unsub>, <https://list.example/u?id=1>", "List-Unsubscribe=One-Click");
    CHECK(u.https == "https://list.example/u?id=1");
    CHECK(u.mailto == "mailto:u@list.example?subject=unsub");
    CHECK(u.one_click);

    u = parse_list_unsubscribe("<https://list.example/u>", "");
    CHECK_FALSE(u.one_click);
    CHECK(u.any());

    u = parse_list_unsubscribe("<http://list.example/u>", "List-Unsubscribe=One-Click");
    CHECK(u.https.empty());
    CHECK_FALSE(u.one_click);
    CHECK_FALSE(u.any());

    u = parse_list_unsubscribe("<mailto:x@y.z>", "List-Unsubscribe=One-Click");
    CHECK_FALSE(u.one_click);
    CHECK(u.any());

    u = parse_list_unsubscribe("<https://list.example/a\r\n b>", "list-unsubscribe = one-click");
    CHECK(u.https == "https://list.example/ab");
    CHECK(u.one_click);
}

TEST_CASE("analysis groups by sender")
{
    const std::vector<MessageMeta> messages = {
        message("1", "Shop <news@shop.example>", 100, { "UNREAD", "CATEGORY_PROMOTIONS" }, 2000, "<https://shop.example/old>"),
        message("2", "Shop Italia <NEWS@shop.example>", 300, { "CATEGORY_PROMOTIONS" }, 3000, "<https://shop.example/new>",
                "List-Unsubscribe=One-Click"),
        message("3", "Shop <news@shop.example>", 200, { "UNREAD", "CATEGORY_UPDATES" }, 1000),
        message("4", "Mamma <mamma@example.com>", 50, {}, 500),
        message("5", "", 10, {}, 1),
    };
    const AccountAnalysis a = summarize("me@gmail.com", 12, messages);
    CHECK(a.messages == 5);
    REQUIRE(a.senders.size() == 2);
    const SenderSummary& shop = a.senders[0];
    CHECK(shop.account == "me@gmail.com");
    CHECK(shop.from.email == "news@shop.example");
    CHECK(shop.from.name == "Shop Italia");
    CHECK(shop.count == 3);
    CHECK(shop.unread == 2);
    CHECK(shop.opened() == 1);
    CHECK(shop.bytes == 6000);
    CHECK(shop.last_ms == 300);
    CHECK(shop.last_subject == "Oggetto 2");
    CHECK(shop.tab == Tab::Promotions);
    CHECK(shop.unsubscribe.https == "https://shop.example/new");
    CHECK(shop.unsubscribe.one_click);
    CHECK(shop.ids.size() == 3);
    CHECK(a.senders[1].tab == Tab::Primary);
    CHECK_FALSE(a.senders[1].unsubscribe.any());

    const Totals t = totals_of({ &a.senders[0], &a.senders[1] });
    CHECK(t.senders == 2);
    CHECK(t.subscriptions == 1);
    CHECK(t.messages == 4);
    CHECK(t.unread == 2);
    CHECK(totals_text(t) == L"1 iscrizione tra 2 mittenti · 2 mail mai aperte su 4");
    CHECK(totals_text({ 600, 206, 4292, 2570, 0 }) == L"206 iscrizioni tra 600 mittenti · 2.570 mail mai aperte su 4.292");
    CHECK(analysis_query(6) == "newer_than:6m -in:sent -in:chats -in:drafts");
    CHECK(std::wstring(tab_name(Tab::Updates)) == L"Aggiornamenti");
}

TEST_CASE("store keeps the app passwords encrypted")
{
    TempFolder tmp;
    const Store store(tmp.path / L"mail");
    CHECK(normalize_app_password(" abcd efgh\tijkl mnop ") == "abcdefghijklmnop");

    const Account b{ "b@gmail.com", "bbbbbbbbbbbbbbbb", 7, false };
    const Account a{ "A@gmail.com", "aaaaaaaaaaaaaaaa", 1, true };
    REQUIRE(store.save_account(b));
    REQUIRE(store.save_account(a));
    CHECK(read_text(store.account_file("b@gmail.com")).find("bbbb") == std::string::npos);
    CHECK(store.account_file("A@GMAIL.com") == store.account_file("a@gmail.com"));
    std::vector<std::wstring> errors;
    auto accounts = store.load_accounts(&errors);
    CHECK(errors.empty());
    REQUIRE(accounts.size() == 2);
    CHECK(accounts[0].email == "A@gmail.com");
    CHECK(accounts[0].needs_reconnect);
    CHECK(accounts[1].app_password == "bbbbbbbbbbbbbbbb");
    CHECK(accounts[1].connected_at == 7);

    // A damaged file is reported and skipped.
    {
        std::ofstream out(store.account_file("c@gmail.com"), std::ios::binary);
        out << "garbage";
    }
    accounts = store.load_accounts(&errors);
    CHECK(accounts.size() == 2);
    CHECK(errors.size() == 1);

    REQUIRE(store.remove_account("b@gmail.com"));
    CHECK(store.remove_account("b@gmail.com")); // already gone: fine
    errors.clear();
    CHECK(store.load_accounts(&errors).size() == 1);
}

TEST_CASE("connection steps from the catalog")
{
    const std::string catalog = read_text(fs::path(MD_SOURCE_DIR) / L"data" / L"catalog.json");
    std::wstring error;
    const auto g = parse_guide(catalog, &error);
    REQUIRE_MESSAGE(g.has_value(), to_utf8(error));
    CHECK(g->steps.size() == 3);
    CHECK(g->steps[2].kind == GuideStepKind::Connect);
    CHECK(g->steps[1].links.at(0).url == L"https://myaccount.google.com/apppasswords");

    CHECK_FALSE(parse_guide(R"({"steps":[{"id":"a","title":"A","links":[{"label":"x","url":"https://evil.example"}]}]})", &error));
    CHECK_FALSE(parse_guide(R"({"steps":[{"id":"a","title":"A"}]})", &error));

    // Override in the data folder: used when valid, ignored with a note when not.
    TempFolder tmp;
    {
        std::ofstream out(tmp.path / kGuideOverrideFile, std::ios::binary);
        out << catalog;
    }
    std::wstring note;
    const auto loaded = load_guide(tmp.path, &note);
    REQUIRE(loaded.has_value());
    CHECK(loaded->source == (tmp.path / kGuideOverrideFile).wstring());
    {
        std::ofstream out(tmp.path / kGuideOverrideFile, std::ios::binary);
        out << "{";
    }
    load_guide(tmp.path, &note); // the tests have no embedded catalog: only the note is checked
    CHECK(note.find(L"ignorato") != std::wstring::npos);
}

TEST_CASE("settings keep the blocked senders")
{
    Settings s;
    s.blocked_senders = { { "me@gmail.com", "news@shop.example" } };
    const auto back = settings_from_json(settings_to_json(s));
    REQUIRE(back.has_value());
    REQUIRE(back->blocked_senders.size() == 1);
    CHECK(back->blocked_senders[0] == BlockedSender{ "me@gmail.com", "news@shop.example" });
    CHECK(settings_to_json(Settings{}).find("mail") == std::string::npos);
}

// Real TLS to Gmail, no login. Skipped by default; run by hand with
// MegaDebloater_tests.exe -tc="*imap.gmail.com*" -ns (needs Internet).
TEST_CASE("TLS greeting from imap.gmail.com" * doctest::skip())
{
    std::wstring error;
    auto t = connect_gmail_imap(nullptr, &error);
    REQUIRE_MESSAGE(t != nullptr, to_utf8(error));
    std::string data;
    while (data.find("\r\n") == std::string::npos)
        REQUIRE(t->receive(data, &error));
    MESSAGE(data);
    CHECK(data.starts_with("* OK"));
}

// Certificate checks of Schannel. Skipped by default; run by hand with
// MegaDebloater_tests.exe -tc="*invalid certificate*" -ns (needs Internet).
TEST_CASE("TLS refuses an invalid certificate" * doctest::skip())
{
    for (const wchar_t* host : { L"wrong.host.badssl.com", L"expired.badssl.com", L"self-signed.badssl.com" }) {
        TlsConnection c;
        std::wstring error;
        CHECK_MESSAGE(!c.connect(host, 443, 20000, nullptr, &error), to_utf8(host));
        MESSAGE(to_utf8(std::wstring(host) + L": " + error));
    }
}
