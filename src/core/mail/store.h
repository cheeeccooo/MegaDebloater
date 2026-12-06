#pragma once

// MegaDebloater_data\mail\: one file per Gmail box with its app password, encrypted with DPAPI for
// the current Windows user (plan, 4 and 5.8). Nothing of the mail itself is ever written: analyses
// stay in memory.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace md::mail {

inline constexpr const wchar_t* kMailDirName = L"mail";

struct Account {
    std::string email;
    std::string app_password;      // 16 letters, without spaces
    int64_t connected_at = 0;      // UTC ticks of the last successful login
    bool needs_reconnect = false;  // Google refused the password: a new one is needed
};

std::string account_to_json(const Account& a);
std::optional<Account> account_from_json(const std::string& text);

// "abcd efgh ijkl mnop" as Google shows it -> "abcdefghijklmnop".
std::string normalize_app_password(const std::string& text);

class Store {
public:
    explicit Store(std::filesystem::path mail_dir) : dir_(std::move(mail_dir)) {}
    const std::filesystem::path& dir() const { return dir_; }

    // Sorted by e-mail. Files that cannot be decrypted are reported in *errors and skipped.
    std::vector<Account> load_accounts(std::vector<std::wstring>* errors = nullptr) const;
    bool save_account(const Account& a, std::wstring* error = nullptr) const;
    bool remove_account(const std::string& email, std::wstring* error = nullptr) const;

    std::filesystem::path account_file(const std::string& email) const;

private:
    std::filesystem::path dir_;
};

} // namespace md::mail
