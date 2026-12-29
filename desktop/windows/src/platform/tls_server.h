#pragma once

#include <framebird/net/stream.hpp>
#include <framebird/session/receiver.hpp>

#include <windows.h>

#include <wincrypt.h>

#include <memory>
#include <stop_token>
#include <string>

namespace framebird::win {

// Accepts TLS 1.2 connections with Windows' own TLS (Schannel). Both sides present
// a self-signed certificate: there's no certificate authority on a home network,
// so peers recognise each other by certificate fingerprint, learned while pairing.
//
// This computer's certificate is created on first use. Its private key stays in the
// user's Windows key store and can't be exported; the certificate is kept in
// HKCU\Software\BirdsCode\Framebird\<profile>.
class TlsServer {
public:
    // Throws std::runtime_error if Windows can't provide a certificate or credentials.
    // `profile` names the key, so development tools don't share the app's identity.
    explicit TlsServer(const std::wstring& profile = L"Receiver");
    ~TlsServer();

    TlsServer(const TlsServer&) = delete;
    TlsServer& operator=(const TlsServer&) = delete;

    [[nodiscard]] const pairing::Fingerprint& fingerprint() const { return fingerprint_; }

    // Runs the handshake. Throws net::NetError if the peer fails it, sends no
    // certificate, takes too long, or `stop` is requested.
    SecureLink accept(net::Socket socket, std::stop_token stop);

private:
    struct Credentials;
    std::unique_ptr<Credentials> credentials_;
    pairing::Fingerprint fingerprint_{};
};

} // namespace framebird::win
