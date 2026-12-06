#pragma once

// TLS client connection on Winsock + Schannel (plan, 5.8: IMAP to imap.gmail.com:993). The server
// certificate is checked by Windows (chain and host name). Blocking, with a time limit for each read
// and a cancel flag checked a few times a second.

#include <atomic>
#include <memory>
#include <string>

namespace md {

class TlsConnection {
public:
    TlsConnection();
    ~TlsConnection();
    TlsConnection(const TlsConnection&) = delete;
    TlsConnection& operator=(const TlsConnection&) = delete;

    // Connects and completes the handshake. `error` is Italian, ready to show.
    bool connect(const std::wstring& host, unsigned short port, unsigned long timeout_ms, const std::atomic<bool>* cancel,
                 std::wstring* error);
    bool send(std::string_view data, std::wstring* error);
    // Some decrypted bytes (appended to `out`). False on error, timeout, cancel or closed connection.
    bool receive(std::string& out, std::wstring* error);
    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace md
