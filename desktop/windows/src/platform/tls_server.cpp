#include "platform/tls_server.h"

#include <framebird/util/log.hpp>

#define SECURITY_WIN32
#include <ncrypt.h>
#include <schannel.h>
#include <security.h>

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <vector>

namespace framebird::win {

using namespace std::chrono_literals;

namespace {

constexpr wchar_t kRegistryRoot[] = L"Software\\BirdsCode\\Framebird\\";
constexpr wchar_t kCertificateValue[] = L"Certificate";
constexpr wchar_t kKeyPrefix[] = L"Framebird ";
constexpr WORD kValidYears = 50; // identified by fingerprint, so there's nothing to gain from expiry

constexpr auto kHandshakeTimeout = 5s;
constexpr auto kPoll = 200ms;
constexpr size_t kReadChunk = 32 * 1024;
// A TLS record plus overhead. More buffered input than this without a complete record is nonsense.
constexpr size_t kMaxBuffered = 128 * 1024;

[[noreturn]] void fail(std::string_view what, long status) {
    throw net::NetError(std::format("{} (0x{:08X})", what, static_cast<unsigned long>(status)));
}

struct CertDeleter {
    void operator()(const CERT_CONTEXT* cert) const { CertFreeCertificateContext(cert); }
};
using CertPtr = std::unique_ptr<const CERT_CONTEXT, CertDeleter>;

pairing::Fingerprint fingerprint_of(const CERT_CONTEXT& cert) {
    return crypto::sha256({cert.pbCertEncoded, cert.cbCertEncoded});
}

// ---- This computer's certificate --------------------------------------------

// Where one profile keeps its certificate and key.
struct Storage {
    explicit Storage(const std::wstring& profile) : registry_key(kRegistryRoot + profile), container(kKeyPrefix + profile) {}
    std::wstring registry_key;
    std::wstring container;
};

CRYPT_KEY_PROV_INFO key_info(const Storage& storage) {
    CRYPT_KEY_PROV_INFO info{};
    info.pwszContainerName = const_cast<wchar_t*>(storage.container.c_str());
    info.pwszProvName = const_cast<wchar_t*>(MS_KEY_STORAGE_PROVIDER);
    info.dwFlags = CRYPT_SILENT;
    return info;
}

CertPtr load_certificate(const Storage& storage) {
    std::vector<BYTE> der(8192);
    DWORD size = static_cast<DWORD>(der.size());
    if (RegGetValueW(HKEY_CURRENT_USER, storage.registry_key.c_str(), kCertificateValue, RRF_RT_REG_BINARY, nullptr, der.data(),
                     &size) != ERROR_SUCCESS) {
        return nullptr;
    }
    CertPtr cert(CertCreateCertificateContext(X509_ASN_ENCODING, der.data(), size));
    CRYPT_KEY_PROV_INFO info = key_info(storage);
    if (!cert || !CertSetCertificateContextProperty(cert.get(), CERT_KEY_PROV_INFO_PROP_ID, 0, &info)) {
        return nullptr;
    }
    // Only usable with its private key, which must match the certificate.
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE key = 0;
    DWORD spec = 0;
    BOOL owned = FALSE;
    if (!CryptAcquireCertificatePrivateKey(cert.get(),
                                           CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG | CRYPT_ACQUIRE_COMPARE_KEY_FLAG |
                                               CRYPT_ACQUIRE_SILENT_FLAG,
                                           nullptr, &key, &spec, &owned)) {
        return nullptr;
    }
    if (owned) {
        NCryptFreeObject(key);
    }
    return cert;
}

CertPtr create_certificate(const Storage& storage) {
    const auto check = [](SECURITY_STATUS status, const char* what) {
        if (status != ERROR_SUCCESS) {
            throw std::runtime_error(std::format("{} (0x{:08X})", what, static_cast<unsigned long>(status)));
        }
    };

    NCRYPT_PROV_HANDLE provider = 0;
    check(NCryptOpenStorageProvider(&provider, MS_KEY_STORAGE_PROVIDER, 0), "open the Windows key store");
    NCRYPT_KEY_HANDLE key = 0;
    SECURITY_STATUS status = NCryptCreatePersistedKey(provider, &key, NCRYPT_ECDSA_P256_ALGORITHM,
                                                      storage.container.c_str(), 0, NCRYPT_OVERWRITE_KEY_FLAG);
    if (status == ERROR_SUCCESS) {
        status = NCryptFinalizeKey(key, NCRYPT_SILENT_FLAG);
    }
    NCryptFreeObject(provider);
    if (status != ERROR_SUCCESS) {
        if (key) {
            NCryptFreeObject(key);
        }
        check(status, "create the receiver's key");
    }

    std::array<BYTE, 128> name{};
    DWORD name_size = static_cast<DWORD>(name.size());
    CertStrToNameW(X509_ASN_ENCODING, L"CN=Framebird receiver", CERT_X500_NAME_STR, nullptr, name.data(), &name_size,
                   nullptr);
    CERT_NAME_BLOB subject{name_size, name.data()};
    CRYPT_KEY_PROV_INFO info = key_info(storage);
    CRYPT_ALGORITHM_IDENTIFIER algorithm{};
    algorithm.pszObjId = const_cast<char*>(szOID_ECDSA_SHA256);

    // Backdated a day, so a phone whose clock runs behind doesn't see a future date.
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER ticks{{now.dwLowDateTime, now.dwHighDateTime}};
    ticks.QuadPart -= 24ull * 3600 * 10'000'000;
    const FILETIME yesterday{ticks.LowPart, ticks.HighPart};
    SYSTEMTIME start{};
    FileTimeToSystemTime(&yesterday, &start);
    SYSTEMTIME end = start;
    end.wYear = static_cast<WORD>(end.wYear + kValidYears);
    end.wDay = std::min<WORD>(end.wDay, 28);

    CertPtr cert(CertCreateSelfSignCertificate(key, &subject, 0, &info, &algorithm, &start, &end, nullptr));
    const DWORD error = GetLastError();
    NCryptFreeObject(key);
    if (!cert) {
        check(static_cast<SECURITY_STATUS>(error), "create the receiver's certificate");
    }

    HKEY registry = nullptr;
    LSTATUS saved = RegCreateKeyExW(HKEY_CURRENT_USER, storage.registry_key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &registry,
                                    nullptr);
    if (saved == ERROR_SUCCESS) {
        saved = RegSetValueExW(registry, kCertificateValue, 0, REG_BINARY, cert->pbCertEncoded, cert->cbCertEncoded);
        RegCloseKey(registry);
    }
    check(saved, "save the receiver's certificate");
    log_info("receiver: created this computer's certificate");
    return cert;
}

// ---- The encrypted stream -----------------------------------------------------

struct SecurityContext {
    CtxtHandle handle{};
    bool valid = false;

    SecurityContext() = default;
    SecurityContext(const SecurityContext&) = delete;
    SecurityContext& operator=(const SecurityContext&) = delete;
    ~SecurityContext() {
        if (valid) {
            DeleteSecurityContext(&handle);
        }
    }
};

// Schannel allows one thread to encrypt while another decrypts on the same
// context, which is exactly the Stream contract.
class TlsStream final : public net::Stream {
public:
    TlsStream(net::Socket socket, std::unique_ptr<SecurityContext> context, std::vector<uint8_t> leftover)
        : socket_(std::move(socket)), context_(std::move(context)), encrypted_(std::move(leftover)) {
        const SECURITY_STATUS status =
            QueryContextAttributesW(&context_->handle, SECPKG_ATTR_STREAM_SIZES, &sizes_);
        if (status != SEC_E_OK) {
            fail("TLS stream sizes", status);
        }
    }

    void write_all(std::span<const uint8_t> data) override {
        std::vector<uint8_t> record;
        while (!data.empty()) {
            const size_t size = std::min<size_t>(data.size(), sizes_.cbMaximumMessage);
            record.resize(sizes_.cbHeader + size + sizes_.cbTrailer);
            std::ranges::copy(data.first(size), record.begin() + sizes_.cbHeader);

            std::array<SecBuffer, 4> buffers{{
                {sizes_.cbHeader, SECBUFFER_STREAM_HEADER, record.data()},
                {static_cast<ULONG>(size), SECBUFFER_DATA, record.data() + sizes_.cbHeader},
                {sizes_.cbTrailer, SECBUFFER_STREAM_TRAILER, record.data() + sizes_.cbHeader + size},
                {0, SECBUFFER_EMPTY, nullptr},
            }};
            SecBufferDesc message{SECBUFFER_VERSION, static_cast<ULONG>(buffers.size()), buffers.data()};
            const SECURITY_STATUS status = EncryptMessage(&context_->handle, 0, &message, 0);
            if (status != SEC_E_OK) {
                fail("TLS encrypt", status);
            }
            socket_.write_all({record.data(), size_t{buffers[0].cbBuffer} + buffers[1].cbBuffer + buffers[2].cbBuffer});
            data = data.subspan(size);
        }
    }

    bool wait_readable(std::chrono::milliseconds timeout) override {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (plain_offset_ == plain_.size()) {
            if (decrypt_buffered()) {
                continue; // may have been an empty record
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            if (!socket_.wait_readable(std::max(left, 0ms))) {
                return false;
            }
            receive_more();
        }
        return true;
    }

    void read_exact(std::span<uint8_t> buffer, std::optional<std::chrono::milliseconds> stall_timeout) override {
        while (!buffer.empty()) {
            if (!wait_readable(stall_timeout.value_or(std::chrono::hours(1)))) {
                if (!stall_timeout) {
                    continue;
                }
                throw net::NetError("connection stalled");
            }
            const size_t count = std::min(buffer.size(), plain_.size() - plain_offset_);
            std::copy_n(plain_.begin() + static_cast<ptrdiff_t>(plain_offset_), count, buffer.begin());
            plain_offset_ += count;
            buffer = buffer.subspan(count);
        }
    }

    void shutdown() override { socket_.shutdown(); }

private:
    void receive_more() {
        if (encrypted_.size() > kMaxBuffered) {
            throw net::NetError("TLS record too large");
        }
        const size_t old = encrypted_.size();
        encrypted_.resize(old + kReadChunk);
        size_t received = 0;
        try {
            received = socket_.read_some({encrypted_.data() + old, kReadChunk});
        } catch (...) {
            encrypted_.resize(old);
            throw;
        }
        encrypted_.resize(old + received);
    }

    // Decrypts one record into plain_. Returns false if a complete one hasn't arrived yet.
    bool decrypt_buffered() {
        if (encrypted_.empty()) {
            return false;
        }
        std::array<SecBuffer, 4> buffers{};
        buffers[0] = {static_cast<ULONG>(encrypted_.size()), SECBUFFER_DATA, encrypted_.data()};
        SecBufferDesc message{SECBUFFER_VERSION, static_cast<ULONG>(buffers.size()), buffers.data()};
        const SECURITY_STATUS status = DecryptMessage(&context_->handle, &message, 0, nullptr);
        if (status == SEC_E_INCOMPLETE_MESSAGE) {
            return false;
        }
        if (status == SEC_I_CONTEXT_EXPIRED) {
            throw net::NetError("connection closed by peer");
        }
        if (status != SEC_E_OK) { // includes renegotiation, which Framebird never asks for
            fail("TLS decrypt", status);
        }

        plain_.clear();
        plain_offset_ = 0;
        size_t extra = 0;
        for (const SecBuffer& buffer : buffers) {
            if (buffer.BufferType == SECBUFFER_DATA && buffer.cbBuffer) {
                const auto* bytes = static_cast<const uint8_t*>(buffer.pvBuffer);
                plain_.assign(bytes, bytes + buffer.cbBuffer);
            } else if (buffer.BufferType == SECBUFFER_EXTRA) {
                extra = buffer.cbBuffer;
            }
        }
        encrypted_.erase(encrypted_.begin(), encrypted_.end() - static_cast<ptrdiff_t>(extra));
        return true;
    }

    net::Socket socket_;
    std::unique_ptr<SecurityContext> context_;
    SecPkgContext_StreamSizes sizes_{};
    std::vector<uint8_t> encrypted_; // received, not decrypted yet
    std::vector<uint8_t> plain_;     // decrypted, not read yet
    size_t plain_offset_ = 0;
};

} // namespace

struct TlsServer::Credentials {
    CertPtr certificate;
    CredHandle handle{};

    ~Credentials() { FreeCredentialsHandle(&handle); }
};

TlsServer::TlsServer(const std::wstring& profile) {
    const Storage storage(profile);
    CertPtr certificate = load_certificate(storage);
    if (!certificate) {
        certificate = create_certificate(storage);
    }

    const CERT_CONTEXT* certificates[] = {certificate.get()};
    SCHANNEL_CRED request{};
    request.dwVersion = SCHANNEL_CRED_VERSION;
    request.cCreds = 1;
    request.paCred = certificates;
    request.grbitEnabledProtocols = SP_PROT_TLS1_2_SERVER;
    // Phones are checked against the paired fingerprints, not a certificate authority. Without
    // session reuse, every connection proves its identity from scratch.
    request.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_SYSTEM_MAPPER | SCH_CRED_DISABLE_RECONNECTS |
                      SCH_USE_STRONG_CRYPTO;

    CredHandle handle{};
    const SECURITY_STATUS status =
        AcquireCredentialsHandleW(nullptr, const_cast<wchar_t*>(UNISP_NAME_W), SECPKG_CRED_INBOUND, nullptr, &request,
                                  nullptr, nullptr, &handle, nullptr);
    if (status != SEC_E_OK) {
        throw std::runtime_error(
            std::format("Windows can't provide secure connections (0x{:08X})", static_cast<unsigned long>(status)));
    }
    fingerprint_ = fingerprint_of(*certificate);
    credentials_ = std::make_unique<Credentials>();
    credentials_->certificate = std::move(certificate);
    credentials_->handle = handle;
}

TlsServer::~TlsServer() = default;

SecureLink TlsServer::accept(net::Socket socket, std::stop_token stop) {
    constexpr ULONG kFlags = ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT | ASC_REQ_CONFIDENTIALITY |
                             ASC_REQ_EXTENDED_ERROR | ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_STREAM | ASC_REQ_MUTUAL_AUTH;

    const auto deadline = std::chrono::steady_clock::now() + kHandshakeTimeout;
    auto context = std::make_unique<SecurityContext>();
    std::vector<uint8_t> input;
    bool need_input = true;

    for (;;) {
        if (need_input) {
            if (stop.stop_requested() || std::chrono::steady_clock::now() >= deadline || input.size() > kMaxBuffered) {
                throw net::NetError("TLS handshake timed out");
            }
            if (!socket.wait_readable(kPoll)) {
                continue;
            }
            const size_t old = input.size();
            input.resize(old + kReadChunk);
            input.resize(old + socket.read_some({input.data() + old, kReadChunk}));
        }

        std::array<SecBuffer, 2> in{{
            {static_cast<ULONG>(input.size()), SECBUFFER_TOKEN, input.data()},
            {0, SECBUFFER_EMPTY, nullptr},
        }};
        SecBufferDesc in_desc{SECBUFFER_VERSION, static_cast<ULONG>(in.size()), in.data()};
        std::array<SecBuffer, 2> out{{{0, SECBUFFER_TOKEN, nullptr}, {0, SECBUFFER_ALERT, nullptr}}};
        SecBufferDesc out_desc{SECBUFFER_VERSION, static_cast<ULONG>(out.size()), out.data()};
        ULONG attributes = 0;

        const SECURITY_STATUS status =
            AcceptSecurityContext(&credentials_->handle, context->valid ? &context->handle : nullptr, &in_desc, kFlags,
                                  0, context->valid ? nullptr : &context->handle, &out_desc, &attributes, nullptr);
        if (status == SEC_E_OK || status == SEC_I_CONTINUE_NEEDED) {
            context->valid = true;
        }

        std::vector<uint8_t> token;
        for (const SecBuffer& buffer : out) {
            if (buffer.pvBuffer) {
                const auto* bytes = static_cast<const uint8_t*>(buffer.pvBuffer);
                token.insert(token.end(), bytes, bytes + buffer.cbBuffer);
                FreeContextBuffer(buffer.pvBuffer);
            }
        }

        if (status == SEC_E_INCOMPLETE_MESSAGE) {
            need_input = true;
            continue;
        }
        if (!token.empty()) {
            socket.write_all(token); // on failure this is the alert that tells the peer why
        }
        if (status != SEC_E_OK && status != SEC_I_CONTINUE_NEEDED) {
            fail("TLS handshake failed", status);
        }

        // Keep whatever belongs to the next step.
        const size_t extra = in[1].BufferType == SECBUFFER_EXTRA ? in[1].cbBuffer : 0;
        input.erase(input.begin(), input.end() - static_cast<ptrdiff_t>(extra));
        if (status == SEC_E_OK) {
            break;
        }
        need_input = input.empty();
    }

    const CERT_CONTEXT* raw_peer = nullptr;
    const SECURITY_STATUS status = QueryContextAttributesW(&context->handle, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &raw_peer);
    const CertPtr peer(raw_peer);
    if (status != SEC_E_OK || !peer) {
        throw net::NetError("the phone sent no certificate");
    }

    SecureLink link;
    link.peer = fingerprint_of(*peer);
    link.stream = std::make_unique<TlsStream>(std::move(socket), std::move(context), std::move(input));
    return link;
}

} // namespace framebird::win
