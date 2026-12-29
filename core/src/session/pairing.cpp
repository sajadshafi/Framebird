#include "framebird/session/pairing.hpp"

#include <format>

namespace framebird::pairing {
namespace {

constexpr std::string_view kCommitLabel = "framebird-commit-v1";
constexpr std::string_view kCodeLabel = "framebird-pair-v1";
constexpr uint32_t kCodeRange = 1'000'000;

void append(std::vector<uint8_t>& out, std::span<const uint8_t> bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

} // namespace

std::vector<uint8_t> commitment(std::span<const uint8_t> phone_nonce) {
    std::vector<uint8_t> input(kCommitLabel.begin(), kCommitLabel.end());
    append(input, phone_nonce);
    const auto digest = crypto::sha256(input);
    return {digest.begin(), digest.end()};
}

std::string code(const Fingerprint& desktop, const Fingerprint& phone, std::span<const uint8_t> desktop_nonce,
                 std::span<const uint8_t> phone_nonce) {
    std::vector<uint8_t> input(kCodeLabel.begin(), kCodeLabel.end());
    append(input, desktop);
    append(input, phone);
    append(input, desktop_nonce);
    append(input, phone_nonce);
    const auto digest = crypto::sha256(input);
    const uint32_t number = (uint32_t{digest[0]} << 24) | (uint32_t{digest[1]} << 16) | (uint32_t{digest[2]} << 8) |
                            uint32_t{digest[3]};
    return std::format("{:06}", number % kCodeRange);
}

std::string to_hex(std::span<const uint8_t> bytes) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const uint8_t byte : bytes) {
        out += std::format("{:02x}", byte);
    }
    return out;
}

std::vector<uint8_t> from_hex(std::string_view text) {
    if (text.size() % 2 != 0) {
        return {};
    }
    std::vector<uint8_t> out;
    out.reserve(text.size() / 2);
    for (size_t i = 0; i < text.size(); i += 2) {
        const int high = hex_digit(text[i]);
        const int low = hex_digit(text[i + 1]);
        if (high < 0 || low < 0) {
            return {};
        }
        out.push_back(static_cast<uint8_t>(high << 4 | low));
    }
    return out;
}

} // namespace framebird::pairing
