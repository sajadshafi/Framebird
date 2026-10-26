#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace framebird {

// Raised when incoming bytes don't form a valid value (truncated or malformed).
class DecodeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Appends big-endian values to a growable buffer.
class ByteWriter {
public:
    ByteWriter() = default;
    explicit ByteWriter(size_t reserve) { buffer_.reserve(reserve); }

    void u8(uint8_t value);
    void u16(uint16_t value);
    void u32(uint32_t value);
    void u64(uint64_t value);
    void i32(int32_t value) { u32(static_cast<uint32_t>(value)); } // two's complement
    void boolean(bool value) { u8(value ? 1 : 0); }

    // Raw bytes with no length prefix.
    void bytes(std::span<const uint8_t> data);
    // u16 length followed by UTF-8 bytes.
    void string(std::string_view text);
    // u32 length followed by raw bytes.
    void blob(std::span<const uint8_t> data);

    [[nodiscard]] const std::vector<uint8_t>& data() const { return buffer_; }
    [[nodiscard]] std::vector<uint8_t> take() { return std::move(buffer_); }

private:
    std::vector<uint8_t> buffer_;
};

// Reads big-endian values from a borrowed buffer. Throws DecodeError on overrun.
class ByteReader {
public:
    explicit ByteReader(std::span<const uint8_t> data) : data_(data) {}

    uint8_t u8();
    uint16_t u16();
    uint32_t u32();
    uint64_t u64();
    int32_t i32() { return static_cast<int32_t>(u32()); }
    bool boolean();

    std::span<const uint8_t> bytes(size_t count);
    std::string string();
    std::vector<uint8_t> blob();
    // Everything not yet consumed.
    std::span<const uint8_t> rest();

    [[nodiscard]] size_t remaining() const { return data_.size() - offset_; }

private:
    void require(size_t count) const;

    std::span<const uint8_t> data_;
    size_t offset_ = 0;
};

} // namespace framebird
