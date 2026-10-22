#include "framebird/util/byte_io.hpp"

#include <limits>

namespace framebird {

void ByteWriter::u8(uint8_t value) {
    buffer_.push_back(value);
}

void ByteWriter::u16(uint16_t value) {
    buffer_.push_back(static_cast<uint8_t>(value >> 8));
    buffer_.push_back(static_cast<uint8_t>(value));
}

void ByteWriter::u32(uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        buffer_.push_back(static_cast<uint8_t>(value >> shift));
    }
}

void ByteWriter::u64(uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        buffer_.push_back(static_cast<uint8_t>(value >> shift));
    }
}

void ByteWriter::bytes(std::span<const uint8_t> data) {
    buffer_.insert(buffer_.end(), data.begin(), data.end());
}

void ByteWriter::string(std::string_view text) {
    if (text.size() > std::numeric_limits<uint16_t>::max()) {
        throw std::length_error("string too long for wire format");
    }
    u16(static_cast<uint16_t>(text.size()));
    bytes({reinterpret_cast<const uint8_t*>(text.data()), text.size()});
}

void ByteWriter::blob(std::span<const uint8_t> data) {
    u32(static_cast<uint32_t>(data.size()));
    bytes(data);
}

void ByteReader::require(size_t count) const {
    if (remaining() < count) {
        throw DecodeError("unexpected end of data");
    }
}

uint8_t ByteReader::u8() {
    require(1);
    return data_[offset_++];
}

uint16_t ByteReader::u16() {
    require(2);
    const auto value = static_cast<uint16_t>((data_[offset_] << 8) | data_[offset_ + 1]);
    offset_ += 2;
    return value;
}

uint32_t ByteReader::u32() {
    require(4);
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value = (value << 8) | data_[offset_++];
    }
    return value;
}

uint64_t ByteReader::u64() {
    require(8);
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | data_[offset_++];
    }
    return value;
}

bool ByteReader::boolean() {
    const uint8_t value = u8();
    if (value > 1) {
        throw DecodeError("invalid boolean");
    }
    return value == 1;
}

std::span<const uint8_t> ByteReader::bytes(size_t count) {
    require(count);
    auto view = data_.subspan(offset_, count);
    offset_ += count;
    return view;
}

std::string ByteReader::string() {
    const auto view = bytes(u16());
    return {reinterpret_cast<const char*>(view.data()), view.size()};
}

std::vector<uint8_t> ByteReader::blob() {
    const auto view = bytes(u32());
    return {view.begin(), view.end()};
}

std::span<const uint8_t> ByteReader::rest() {
    return bytes(remaining());
}

} // namespace framebird
