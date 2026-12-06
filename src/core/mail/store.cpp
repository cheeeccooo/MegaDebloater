#include "core/mail/store.h"

#include "platform/crypto.h"
#include "platform/fileops.h"
#include "platform/strings.h"

#include <windows.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

namespace md::mail {
namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

constexpr const wchar_t* kAccountsDir = L"accounts";

std::string lower(std::string s)
{
    for (auto& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool write_encrypted(const fs::path& file, const std::string& plain, std::wstring* error)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const auto blob = dpapi_protect(plain);
    if (!blob) {
        if (error)
            *error = L"Cifratura non riuscita: " + win32_error_text(GetLastError());
        return false;
    }
    return write_file_atomically(file, *blob, error);
}

std::optional<std::string> read_encrypted(const fs::path& file, std::wstring* error)
{
    std::string blob;
    if (!read_file_bytes(file, blob, error))
        return std::nullopt;
    auto plain = dpapi_unprotect(blob);
    if (!plain && error)
        *error = L"Il file " + file.filename().wstring() + L" non si decifra: è stato creato da un altro account Windows o su un altro PC.";
    return plain;
}

} // namespace

std::string account_to_json(const Account& a)
{
    json j = { { "email", a.email },
               { "app_password", a.app_password },
               { "connected_at", a.connected_at },
               { "needs_reconnect", a.needs_reconnect } };
    return j.dump();
}

std::optional<Account> account_from_json(const std::string& text)
{
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object())
        return std::nullopt;
    Account a;
    a.email = j.value("email", std::string());
    a.app_password = j.value("app_password", std::string());
    a.connected_at = j.value("connected_at", int64_t{ 0 });
    a.needs_reconnect = j.value("needs_reconnect", false);
    if (a.email.empty())
        return std::nullopt;
    return a;
}

std::string normalize_app_password(const std::string& text)
{
    std::string out;
    for (char c : text)
        if (!std::isspace(static_cast<unsigned char>(c)))
            out.push_back(c);
    return out;
}

fs::path Store::account_file(const std::string& email) const
{
    return dir_ / kAccountsDir / (to_wide(hex(sha256(lower(email))).substr(0, 20)) + L".bin");
}

std::vector<Account> Store::load_accounts(std::vector<std::wstring>* errors) const
{
    std::vector<Account> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir_ / kAccountsDir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != L".bin")
            continue;
        std::wstring error;
        const auto plain = read_encrypted(it->path(), &error);
        auto account = plain ? account_from_json(*plain) : std::nullopt;
        if (!account) {
            if (errors)
                errors->push_back(error.empty() ? L"File di casella non valido: " + it->path().filename().wstring() : error);
            continue;
        }
        out.push_back(std::move(*account));
    }
    std::sort(out.begin(), out.end(), [](const Account& a, const Account& b) { return lower(a.email) < lower(b.email); });
    return out;
}

bool Store::save_account(const Account& a, std::wstring* error) const
{
    return write_encrypted(account_file(a.email), account_to_json(a), error);
}

bool Store::remove_account(const std::string& email, std::wstring* error) const
{
    const fs::path file = account_file(email);
    if (!DeleteFileW(file.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) {
        if (error)
            *error = win32_error_text(GetLastError());
        return false;
    }
    return true;
}

} // namespace md::mail
