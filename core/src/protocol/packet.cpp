#include "framebird/protocol/packet.hpp"

#include "framebird/util/byte_io.hpp"

#include <algorithm>
#include <format>

namespace framebird::protocol {

std::array<uint8_t, kHeaderSize> encode_header(const PacketHeader& header) {
    ByteWriter writer(kHeaderSize);
    writer.u32(kMagic);
    writer.u8(kProtocolVersion);
    writer.u8(header.type);
    writer.u16(0); // reserved
    writer.u32(header.length);

    std::array<uint8_t, kHeaderSize> bytes{};
    std::ranges::copy(writer.data(), bytes.begin());
    return bytes;
}

PacketHeader decode_header(std::span<const uint8_t, kHeaderSize> bytes) {
    ByteReader reader(bytes);
    if (reader.u32() != kMagic) {
        throw DecodeError("not a Framebird packet");
    }
    if (const uint8_t version = reader.u8(); version != kProtocolVersion) {
        throw DecodeError(std::format("unsupported protocol version {}", version));
    }
    PacketHeader header;
    header.type = reader.u8();
    reader.u16(); // reserved
    header.length = reader.u32();
    if (header.length > kMaxPayloadSize) {
        throw DecodeError(std::format("packet too large ({} bytes)", header.length));
    }
    return header;
}

} // namespace framebird::protocol
