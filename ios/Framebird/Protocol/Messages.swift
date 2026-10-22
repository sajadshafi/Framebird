import Foundation

enum CameraPosition: UInt8, CaseIterable {
    case back = 0
    case front = 1
}

enum QualityPreset: UInt8, CaseIterable {
    case auto = 0
    case hd720p30 = 1
    case hd1080p30 = 2
    case hd1080p60 = 3
}

enum ThermalLevel: UInt8 {
    case nominal = 0, fair, serious, critical
}

enum RemoteErrorCode: UInt16 {
    case unknown = 0
    case unsupportedVersion = 1
    case cameraUnavailable = 2
    case permissionDenied = 3
    case busy = 4
    case thermalLimit = 5
}

/// Every message of protocol v1. Case order matches the wire type numbers.
enum Message {
    case hello(protocolVersion: UInt16, clientName: String, clientID: String)
    case helloAck(protocolVersion: UInt16, deviceName: String, deviceModel: String,
                  cameras: [CameraPosition], presets: [QualityPreset])
    case startStream(camera: CameraPosition, quality: QualityPreset)
    case stopStream
    case streamFormat(width: UInt16, height: UInt16, fps: UInt16, sps: Data, pps: Data)
    case videoFrame(ptsMicros: UInt64, keyframe: Bool, avcc: Data)
    case requestKeyframe
    case setCamera(CameraPosition)
    case setQuality(QualityPreset)
    case ping(nonce: UInt64, sentMicros: UInt64)
    case pong(nonce: UInt64, sentMicros: UInt64)
    case deviceStatus(batteryPercent: UInt8, charging: Bool, thermal: ThermalLevel)
    case error(RemoteErrorCode, String)
    case bye(reason: String)

    private static let h264Codec: UInt8 = 1
    private static let keyframeFlag: UInt8 = 0x01

    var typeCode: UInt8 {
        switch self {
        case .hello: return 1
        case .helloAck: return 2
        case .startStream: return 3
        case .stopStream: return 4
        case .streamFormat: return 5
        case .videoFrame: return 6
        case .requestKeyframe: return 7
        case .setCamera: return 8
        case .setQuality: return 9
        case .ping: return 10
        case .pong: return 11
        case .deviceStatus: return 12
        case .error: return 13
        case .bye: return 14
        }
    }

    /// The framed packet, ready to write to the socket.
    func encoded() -> Data {
        var w = ByteWriter()
        switch self {
        case let .hello(version, name, id):
            w.u16(version); w.string(name); w.string(id)
        case let .helloAck(version, name, model, cameras, presets):
            w.u16(version); w.string(name); w.string(model)
            w.u8(UInt8(cameras.count)); cameras.forEach { w.u8($0.rawValue) }
            w.u8(UInt8(presets.count)); presets.forEach { w.u8($0.rawValue) }
        case let .startStream(camera, quality):
            w.u8(camera.rawValue); w.u8(quality.rawValue)
        case let .streamFormat(width, height, fps, sps, pps):
            w.u8(Self.h264Codec); w.u16(width); w.u16(height); w.u16(fps); w.blob(sps); w.blob(pps)
        case let .videoFrame(pts, keyframe, avcc):
            w.u64(pts); w.u8(keyframe ? Self.keyframeFlag : 0); w.bytes(avcc)
        case let .setCamera(camera):
            w.u8(camera.rawValue)
        case let .setQuality(quality):
            w.u8(quality.rawValue)
        case let .ping(nonce, sent), let .pong(nonce, sent):
            w.u64(nonce); w.u64(sent)
        case let .deviceStatus(battery, charging, thermal):
            w.u8(battery); w.bool(charging); w.u8(thermal.rawValue)
        case let .error(code, message):
            w.u16(code.rawValue); w.string(message)
        case let .bye(reason):
            w.string(reason)
        case .stopStream, .requestKeyframe:
            break
        }
        return PacketFramer.frame(type: typeCode, payload: w.data)
    }

    /// Decodes a payload. Returns nil for unknown types so newer peers stay compatible.
    static func decode(type: UInt8, payload: Data) throws -> Message? {
        var r = ByteReader(payload)

        func camera() throws -> CameraPosition {
            guard let value = CameraPosition(rawValue: try r.u8()) else { throw WireError.invalidValue }
            return value
        }
        func quality() throws -> QualityPreset {
            guard let value = QualityPreset(rawValue: try r.u8()) else { throw WireError.invalidValue }
            return value
        }

        switch type {
        case 1: return .hello(protocolVersion: try r.u16(), clientName: try r.string(), clientID: try r.string())
        case 2:
            let version = try r.u16(), name = try r.string(), model = try r.string()
            let cameras = try (0 ..< Int(try r.u8())).map { _ in try camera() }
            let presets = try (0 ..< Int(try r.u8())).map { _ in try quality() }
            return .helloAck(protocolVersion: version, deviceName: name, deviceModel: model,
                             cameras: cameras, presets: presets)
        case 3: return .startStream(camera: try camera(), quality: try quality())
        case 4: return .stopStream
        case 5:
            _ = try r.u8()
            return .streamFormat(width: try r.u16(), height: try r.u16(), fps: try r.u16(),
                                 sps: try r.blob(), pps: try r.blob())
        case 6:
            let pts = try r.u64(), flags = try r.u8()
            return .videoFrame(ptsMicros: pts, keyframe: flags & keyframeFlag != 0, avcc: try r.rest())
        case 7: return .requestKeyframe
        case 8: return .setCamera(try camera())
        case 9: return .setQuality(try quality())
        case 10: return .ping(nonce: try r.u64(), sentMicros: try r.u64())
        case 11: return .pong(nonce: try r.u64(), sentMicros: try r.u64())
        case 12:
            let battery = try r.u8(), charging = try r.bool()
            return .deviceStatus(batteryPercent: battery, charging: charging,
                                 thermal: ThermalLevel(rawValue: try r.u8()) ?? .nominal)
        case 13: return .error(RemoteErrorCode(rawValue: try r.u16()) ?? .unknown, try r.string())
        case 14: return .bye(reason: try r.string())
        default: return nil
        }
    }
}
