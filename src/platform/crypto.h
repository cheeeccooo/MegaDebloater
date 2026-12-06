#pragma once

// Small cryptographic helpers for the mail module (plan, 5.8): SHA-256 for file names, and DPAPI to
// keep the app passwords encrypted on disk.

#include <optional>
#include <string>
#include <string_view>

namespace md {

// SHA-256 of the input, 32 raw bytes. Empty on failure.
std::string sha256(std::string_view data);
std::string hex(std::string_view data);  // lowercase

// DPAPI for the current user: only this Windows account on this PC can decrypt.
std::optional<std::string> dpapi_protect(std::string_view plain);
std::optional<std::string> dpapi_unprotect(std::string_view encrypted);

} // namespace md
