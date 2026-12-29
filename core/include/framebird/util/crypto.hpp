#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

// Thin wrappers over the operating system's cryptography.
namespace framebird::crypto {

using Sha256 = std::array<uint8_t, 32>;

Sha256 sha256(std::span<const uint8_t> data);

// Bytes from the system's cryptographic random generator.
std::vector<uint8_t> random_bytes(size_t count);

} // namespace framebird::crypto
