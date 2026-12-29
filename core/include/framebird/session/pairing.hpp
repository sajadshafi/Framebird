#pragma once

#include "framebird/util/crypto.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// First-time pairing between a phone and a desktop, by comparing a short code
// ("numeric comparison", as Bluetooth does). See docs/protocol.md.
namespace framebird::pairing {

// SHA-256 of a peer's TLS certificate (DER). TLS proves the peer holds its key.
using Fingerprint = crypto::Sha256;

// Fixes the phone's nonce before it sees the desktop's, so a machine in the
// middle can't search for nonces that make both screens show the same code.
std::vector<uint8_t> commitment(std::span<const uint8_t> phone_nonce);

// The six digits both screens show, e.g. "042917".
std::string code(const Fingerprint& desktop, const Fingerprint& phone, std::span<const uint8_t> desktop_nonce,
                 std::span<const uint8_t> phone_nonce);

std::string to_hex(std::span<const uint8_t> bytes);
// Returns an empty vector unless `text` is an even number of hex digits.
std::vector<uint8_t> from_hex(std::string_view text);

} // namespace framebird::pairing
