import Foundation

/// Framebird wire protocol v1. Mirrors core/include/framebird/protocol (C++) and docs/protocol.md.
enum Wire {
    static let magic: UInt32 = 0x4642_5244 // "FBRD"
    static let version: UInt8 = 1
    static let port: UInt16 = 47390
    static let headerSize = 12
    static let maxPayloadSize = 8 * 1024 * 1024
    static let bonjourType = "_framebird._tcp"
}

enum WireError: Error {
    case truncated
    case badMagic
    case unsupportedVersion(UInt8)
    case payloadTooLarge(Int)
    case invalidValue
}

/// Appends big-endian values to a byte buffer.
struct ByteWriter {
    private(set) var data = Data()

    init(capacity: Int = 64) {
        data.reserveCapacity(capacity)
    }

    mutating func u8(_ value: UInt8) { data.append(value) }
    mutating func u16(_ value: UInt16) { withUnsafeBytes(of: value.bigEndian) { data.append(contentsOf: $0) } }
    mutating func u32(_ value: UInt32) { withUnsafeBytes(of: value.bigEndian) { data.append(contentsOf: $0) } }
    mutating func u64(_ value: UInt64) { withUnsafeBytes(of: value.bigEndian) { data.append(contentsOf: $0) } }
    mutating func i32(_ value: Int32) { u32(UInt32(bitPattern: value)) }
    mutating func bool(_ value: Bool) { u8(value ? 1 : 0) }
    mutating func bytes(_ value: Data) { data.append(value) }

    mutating func string(_ value: String) {
        let utf8 = Data(value.utf8.prefix(Int(UInt16.max)))
        u16(UInt16(utf8.count))
        data.append(utf8)
    }

    mutating func blob(_ value: Data) {
        u32(UInt32(value.count))
        data.append(value)
    }
}

/// Reads big-endian values; throws `WireError.truncated` on overrun.
struct ByteReader {
    private let data: Data
    private var offset: Data.Index

    init(_ data: Data) {
        self.data = data
        offset = data.startIndex
    }

    var remaining: Int { data.endIndex - offset }

    mutating func bytes(_ count: Int) throws -> Data {
        guard remaining >= count else { throw WireError.truncated }
        defer { offset += count }
        return data[offset ..< offset + count]
    }

    mutating func u8() throws -> UInt8 { try bytes(1).first! }
    mutating func u16() throws -> UInt16 { try integer() }
    mutating func u32() throws -> UInt32 { try integer() }
    mutating func u64() throws -> UInt64 { try integer() }
    mutating func i32() throws -> Int32 { Int32(bitPattern: try u32()) }

    mutating func bool() throws -> Bool {
        switch try u8() {
        case 0: return false
        case 1: return true
        default: throw WireError.invalidValue
        }
    }

    mutating func string() throws -> String {
        let raw = try bytes(Int(try u16()))
        return String(decoding: raw, as: UTF8.self)
    }

    mutating func blob() throws -> Data { try bytes(Int(try u32())) }
    mutating func rest() throws -> Data { try bytes(remaining) }

    private mutating func integer<T: FixedWidthInteger>() throws -> T {
        try bytes(MemoryLayout<T>.size).reduce(T(0)) { ($0 << 8) | T($1) }
    }
}

/// Reassembles whole packets from an arbitrary chunked byte stream.
struct PacketFramer {
    private var buffer = Data()

    mutating func append(_ chunk: Data) {
        buffer.append(chunk)
    }

    /// Returns the next complete packet, or nil if more bytes are needed.
    mutating func nextPacket() throws -> (type: UInt8, payload: Data)? {
        guard buffer.count >= Wire.headerSize else { return nil }
        var header = ByteReader(buffer.prefix(Wire.headerSize))
        guard try header.u32() == Wire.magic else { throw WireError.badMagic }
        let version = try header.u8()
        guard version == Wire.version else { throw WireError.unsupportedVersion(version) }
        let type = try header.u8()
        _ = try header.u16() // reserved
        let length = Int(try header.u32())
        guard length <= Wire.maxPayloadSize else { throw WireError.payloadTooLarge(length) }

        guard buffer.count >= Wire.headerSize + length else { return nil }
        let start = buffer.startIndex + Wire.headerSize
        let payload = Data(buffer[start ..< start + length])
        buffer.removeFirst(Wire.headerSize + length)
        return (type, payload)
    }

    static func frame(type: UInt8, payload: Data) -> Data {
        var writer = ByteWriter(capacity: Wire.headerSize + payload.count)
        writer.u32(Wire.magic)
        writer.u8(Wire.version)
        writer.u8(type)
        writer.u16(0)
        writer.u32(UInt32(payload.count))
        writer.bytes(payload)
        return writer.data
    }
}
