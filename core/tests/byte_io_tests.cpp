#include "test.hpp"

#include "framebird/util/byte_io.hpp"

using namespace framebird;

TEST_CASE("byte_io: integers round-trip big-endian") {
    ByteWriter writer;
    writer.u8(0xAB);
    writer.u16(0x1234);
    writer.u32(0xDEADBEEF);
    writer.u64(0x0102030405060708ULL);

    const auto& bytes = writer.data();
    CHECK(bytes.size() == 15);
    CHECK(bytes[1] == 0x12 && bytes[2] == 0x34);

    ByteReader reader(bytes);
    CHECK(reader.u8() == 0xAB);
    CHECK(reader.u16() == 0x1234);
    CHECK(reader.u32() == 0xDEADBEEF);
    CHECK(reader.u64() == 0x0102030405060708ULL);
    CHECK(reader.remaining() == 0);
}

TEST_CASE("byte_io: strings and blobs carry their length") {
    ByteWriter writer;
    writer.string("Framebird");
    writer.blob(std::vector<uint8_t>{1, 2, 3});

    ByteReader reader(writer.data());
    CHECK(reader.string() == "Framebird");
    CHECK((reader.blob() == std::vector<uint8_t>{1, 2, 3}));
}

TEST_CASE("byte_io: reading past the end throws") {
    const std::vector<uint8_t> bytes{0x00, 0x05, 'a'};
    ByteReader reader(bytes);
    CHECK_THROWS(reader.string());
}
