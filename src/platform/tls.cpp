#include "platform/tls.h"

#include "platform/strings.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#define SECURITY_WIN32
#include <security.h>
#include <subauth.h>
#define SCHANNEL_USE_BLACKLISTS
#include <schannel.h>

#include <chrono>
#include <cstring>
#include <format>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "secur32.lib")

namespace md {
namespace {

constexpr DWORD kContextFlags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_EXTENDED_ERROR |
                                ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM;

std::wstring tls_error(SECURITY_STATUS st)
{
    switch (st) {
    case SEC_E_UNTRUSTED_ROOT:
    case SEC_E_CERT_UNKNOWN:
    case SEC_E_CERT_EXPIRED:
    case SEC_E_WRONG_PRINCIPAL:
    case CERT_E_CN_NO_MATCH:
    case CERT_E_UNTRUSTEDROOT:
    case CERT_E_EXPIRED:
        return L"il certificato del server non è valido: connessione rifiutata";
    default:
        return std::format(L"errore della connessione sicura (0x{:08X}): {}", static_cast<unsigned>(st), win32_error_text(static_cast<unsigned long>(st)));
    }
}

} // namespace

struct TlsConnection::Impl {
    SOCKET sock = INVALID_SOCKET;
    CredHandle cred{};
    CtxtHandle ctx{};
    bool has_cred = false;
    bool has_ctx = false;
    bool wsa = false;
    SecPkgContext_StreamSizes sizes{};
    std::string incoming;  // encrypted bytes received and not yet decrypted
    std::wstring host;
    unsigned long timeout_ms = 60000;
    const std::atomic<bool>* cancel = nullptr;

    bool fail(std::wstring* error, const std::wstring& text)
    {
        if (error)
            *error = text;
        return false;
    }

    bool raw_send(const char* data, size_t size, std::wstring* error)
    {
        while (size > 0) {
            const int n = ::send(sock, data, static_cast<int>(std::min<size_t>(size, 1 << 20)), 0);
            if (n == SOCKET_ERROR)
                return fail(error, L"invio non riuscito: " + win32_error_text(static_cast<unsigned long>(WSAGetLastError())));
            data += n;
            size -= static_cast<size_t>(n);
        }
        return true;
    }

    // Appends what arrives on the socket, waiting at most timeout_ms.
    bool raw_receive(std::string& out, std::wstring* error)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        for (;;) {
            if (cancel && cancel->load())
                return fail(error, L"Interrotto.");
            fd_set read{};
            FD_SET(sock, &read);
            timeval tv{ 0, 250'000 };
            const int ready = select(0, &read, nullptr, nullptr, &tv);
            if (ready == SOCKET_ERROR)
                return fail(error, L"connessione interrotta: " + win32_error_text(static_cast<unsigned long>(WSAGetLastError())));
            if (ready == 0) {
                if (std::chrono::steady_clock::now() > deadline)
                    return fail(error, L"il server non ha risposto in tempo");
                continue;
            }
            char buffer[16384];
            const int n = recv(sock, buffer, sizeof(buffer), 0);
            if (n == 0)
                return fail(error, L"il server ha chiuso la connessione");
            if (n == SOCKET_ERROR)
                return fail(error, L"connessione interrotta: " + win32_error_text(static_cast<unsigned long>(WSAGetLastError())));
            out.append(buffer, static_cast<size_t>(n));
            return true;
        }
    }

    // Feeds Schannel the handshake messages until the context is complete. Used for the handshake
    // and for the messages TLS 1.3 sends after it (SEC_I_RENEGOTIATE from DecryptMessage).
    bool handshake_loop(bool need_more, std::wstring* error)
    {
        for (;;) {
            if (need_more) {
                if (!raw_receive(incoming, error))
                    return false;
            }
            SecBuffer in[2] = { { static_cast<unsigned long>(incoming.size()), SECBUFFER_TOKEN, incoming.data() },
                                { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc in_desc{ SECBUFFER_VERSION, 2, in };
            SecBuffer out[1] = { { 0, SECBUFFER_TOKEN, nullptr } };
            SecBufferDesc out_desc{ SECBUFFER_VERSION, 1, out };
            DWORD attrs = 0;
            const SECURITY_STATUS st = InitializeSecurityContextW(&cred, &ctx, host.data(), kContextFlags, 0, 0, &in_desc, 0, nullptr,
                                                                  &out_desc, &attrs, nullptr);
            if (st == SEC_E_INCOMPLETE_MESSAGE) {
                need_more = true;
                continue;
            }
            if (out[0].pvBuffer) {
                const bool sent = out[0].cbBuffer == 0 || raw_send(static_cast<const char*>(out[0].pvBuffer), out[0].cbBuffer, error);
                FreeContextBuffer(out[0].pvBuffer);
                if (!sent)
                    return false;
            }
            if (st != SEC_E_OK && st != SEC_I_CONTINUE_NEEDED)
                return fail(error, st == SEC_I_INCOMPLETE_CREDENTIALS ? L"il server chiede un certificato del client" : tls_error(st));
            if (in[1].BufferType == SECBUFFER_EXTRA && in[1].cbBuffer > 0)
                incoming = incoming.substr(incoming.size() - in[1].cbBuffer);
            else
                incoming.clear();
            if (st == SEC_E_OK)
                return true;
            need_more = incoming.empty();
        }
    }
};

TlsConnection::TlsConnection() : impl_(std::make_unique<Impl>()) {}

TlsConnection::~TlsConnection()
{
    close();
}

bool TlsConnection::connect(const std::wstring& host, unsigned short port, unsigned long timeout_ms, const std::atomic<bool>* cancel,
                            std::wstring* error)
{
    close();
    Impl& d = *impl_;
    d.host = host;
    d.timeout_ms = timeout_ms;
    d.cancel = cancel;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return d.fail(error, L"rete non disponibile");
    d.wsa = true;

    ADDRINFOW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    ADDRINFOW* list = nullptr;
    if (GetAddrInfoW(host.c_str(), std::to_wstring(port).c_str(), &hints, &list) != 0 || !list)
        return d.fail(error, L"indirizzo " + host + L" non trovato: controlla la connessione a Internet");
    int last_error = 0;
    for (const ADDRINFOW* a = list; a && d.sock == INVALID_SOCKET; a = a->ai_next) {
        SOCKET s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET)
            continue;
        if (::connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) {
            d.sock = s;
        } else {
            last_error = WSAGetLastError();
            closesocket(s);
        }
    }
    FreeAddrInfoW(list);
    if (d.sock == INVALID_SOCKET)
        return d.fail(error, L"connessione a " + host + L" non riuscita: " + win32_error_text(static_cast<unsigned long>(last_error)));

    // Windows checks the certificate chain and the host name (SCH_CRED_AUTO_CRED_VALIDATION).
    SCH_CREDENTIALS sc{};
    sc.dwVersion = SCH_CREDENTIALS_VERSION;
    sc.dwFlags = SCH_CRED_AUTO_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
    SECURITY_STATUS st = AcquireCredentialsHandleW(nullptr, const_cast<wchar_t*>(UNISP_NAME_W), SECPKG_CRED_OUTBOUND, nullptr, &sc,
                                                   nullptr, nullptr, &d.cred, nullptr);
    if (st != SEC_E_OK)
        return d.fail(error, tls_error(st));
    d.has_cred = true;

    SecBuffer out[1] = { { 0, SECBUFFER_TOKEN, nullptr } };
    SecBufferDesc out_desc{ SECBUFFER_VERSION, 1, out };
    DWORD attrs = 0;
    st = InitializeSecurityContextW(&d.cred, nullptr, d.host.data(), kContextFlags, 0, 0, nullptr, 0, &d.ctx, &out_desc, &attrs, nullptr);
    if (st != SEC_I_CONTINUE_NEEDED) {
        if (out[0].pvBuffer)
            FreeContextBuffer(out[0].pvBuffer);
        return d.fail(error, tls_error(st));
    }
    d.has_ctx = true;
    const bool sent = d.raw_send(static_cast<const char*>(out[0].pvBuffer), out[0].cbBuffer, error);
    FreeContextBuffer(out[0].pvBuffer);
    if (!sent || !d.handshake_loop(true, error))
        return false;
    st = QueryContextAttributesW(&d.ctx, SECPKG_ATTR_STREAM_SIZES, &d.sizes);
    if (st != SEC_E_OK)
        return d.fail(error, tls_error(st));
    return true;
}

bool TlsConnection::send(std::string_view data, std::wstring* error)
{
    Impl& d = *impl_;
    if (!d.has_ctx)
        return d.fail(error, L"non connesso");
    while (!data.empty()) {
        const size_t n = std::min<size_t>(data.size(), d.sizes.cbMaximumMessage);
        std::string buffer(d.sizes.cbHeader + n + d.sizes.cbTrailer, '\0');
        std::memcpy(buffer.data() + d.sizes.cbHeader, data.data(), n);
        SecBuffer b[4] = { { d.sizes.cbHeader, SECBUFFER_STREAM_HEADER, buffer.data() },
                           { static_cast<unsigned long>(n), SECBUFFER_DATA, buffer.data() + d.sizes.cbHeader },
                           { d.sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, buffer.data() + d.sizes.cbHeader + n },
                           { 0, SECBUFFER_EMPTY, nullptr } };
        SecBufferDesc desc{ SECBUFFER_VERSION, 4, b };
        const SECURITY_STATUS st = EncryptMessage(&d.ctx, 0, &desc, 0);
        if (st != SEC_E_OK)
            return d.fail(error, tls_error(st));
        if (!d.raw_send(buffer.data(), b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer, error))
            return false;
        data.remove_prefix(n);
    }
    return true;
}

bool TlsConnection::receive(std::string& out, std::wstring* error)
{
    Impl& d = *impl_;
    if (!d.has_ctx)
        return d.fail(error, L"non connesso");
    for (;;) {
        if (!d.incoming.empty()) {
            SecBuffer b[4] = { { static_cast<unsigned long>(d.incoming.size()), SECBUFFER_DATA, d.incoming.data() },
                               { 0, SECBUFFER_EMPTY, nullptr },
                               { 0, SECBUFFER_EMPTY, nullptr },
                               { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc desc{ SECBUFFER_VERSION, 4, b };
            const SECURITY_STATUS st = DecryptMessage(&d.ctx, &desc, 0, nullptr);
            if (st == SEC_E_OK || st == SEC_I_RENEGOTIATE || st == SEC_I_CONTEXT_EXPIRED) {
                bool got = false;
                std::string extra;
                for (const SecBuffer& x : b) {
                    if (x.BufferType == SECBUFFER_DATA && x.cbBuffer > 0) {
                        out.append(static_cast<const char*>(x.pvBuffer), x.cbBuffer);
                        got = true;
                    } else if (x.BufferType == SECBUFFER_EXTRA && x.cbBuffer > 0) {
                        extra.assign(static_cast<const char*>(x.pvBuffer), x.cbBuffer);
                    }
                }
                d.incoming = std::move(extra);
                if (st == SEC_I_CONTEXT_EXPIRED)
                    return got || d.fail(error, L"il server ha chiuso la connessione");
                if (st == SEC_I_RENEGOTIATE && !d.handshake_loop(false, error))
                    return false;
                if (got)
                    return true;
                continue;
            }
            if (st != SEC_E_INCOMPLETE_MESSAGE)
                return d.fail(error, tls_error(st));
        }
        if (!d.raw_receive(d.incoming, error))
            return false;
    }
}

void TlsConnection::close()
{
    Impl& d = *impl_;
    if (d.has_ctx) {
        DeleteSecurityContext(&d.ctx);
        d.has_ctx = false;
    }
    if (d.has_cred) {
        FreeCredentialsHandle(&d.cred);
        d.has_cred = false;
    }
    if (d.sock != INVALID_SOCKET) {
        closesocket(d.sock);
        d.sock = INVALID_SOCKET;
    }
    if (d.wsa) {
        WSACleanup();
        d.wsa = false;
    }
    d.incoming.clear();
}

} // namespace md
