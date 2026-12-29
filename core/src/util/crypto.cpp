#include "framebird/util/crypto.hpp"

#include <stdexcept>

#if defined(_WIN32)
#include <windows.h>

#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#include <stdlib.h>
#else
#error "framebird::crypto needs an implementation for this platform"
#endif

namespace framebird::crypto {

#if defined(_WIN32)

Sha256 sha256(std::span<const uint8_t> data) {
    Sha256 digest{};
    const NTSTATUS status =
        BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data.data()),
                   static_cast<ULONG>(data.size()), digest.data(), static_cast<ULONG>(digest.size()));
    if (status != 0) {
        throw std::runtime_error("SHA-256 failed");
    }
    return digest;
}

std::vector<uint8_t> random_bytes(size_t count) {
    std::vector<uint8_t> bytes(count);
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(count), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        throw std::runtime_error("the system random generator failed");
    }
    return bytes;
}

#elif defined(__APPLE__)

Sha256 sha256(std::span<const uint8_t> data) {
    Sha256 digest{};
    CC_SHA256(data.data(), static_cast<CC_LONG>(data.size()), digest.data());
    return digest;
}

std::vector<uint8_t> random_bytes(size_t count) {
    std::vector<uint8_t> bytes(count);
    arc4random_buf(bytes.data(), count);
    return bytes;
}

#endif

} // namespace framebird::crypto
