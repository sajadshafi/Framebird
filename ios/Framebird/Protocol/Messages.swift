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

enum Orientation: UInt8 {
    case landscape = 0
    case portrait = 1
}

/// Manual camera adjustments. Value units match docs/protocol.md: ISO, hundredths of an EV,
/// Kelvin, lens position in percent, hundredths of the zoom factor, light level.
enum CameraControl: UInt8, CaseIterable {
    case brightness = 0
    case iso = 1
    case exposureBias = 2
    case whiteBalance = 3
    case focus = 4
    case zoom = 5
    case light = 6
    case exposureTime = 7 // microseconds
    case tint = 8         // negative = green, positive = magenta
    case mirror = 9       // 1 = mirrored left-right
    case flip = 10        // 1 = upside down
}

/// A capture size (landscape) and its highest frame rate.
struct ModeCapability: Equatable {
    var width: UInt16
    var height: UInt16
    var maxFPS: UInt16
}

struct ControlRange: Equatable {
    static let hasAuto: UInt8 = 0x01
    static let opticalZoom: UInt8 = 0x02
    static let logScale: UInt8 = 0x04

    var control: CameraControl
    var flags: UInt8
    var min: Int32
    var max: Int32
    var step: Int32
    var defaultValue: Int32
}

/// What one camera offers. Controls it can't adjust are left out.
struct CameraCapabilities: Equatable {
    var camera: CameraPosition
    var modes: [ModeCapability]
    var controls: [ControlRange]
}

struct ControlValue: Equatable {
    var control: CameraControl
    var automatic: Bool
    var value: Int32
}

/// The capture mode the desktop asks for. Width and height are landscape; portrait swaps them.
/// `adaptive` means part of it was Auto, so heat may step it down.
struct VideoModeRequest: Equatable {
    var width: UInt16
    var height: UInt16
    var fps: UInt16
    var orientation: Orientation
    var adaptive: Bool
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
                  cameras: [CameraPosition], presets: [QualityPreset], capabilities: [CameraCapabilities],
                  appVersion: String)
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
    case setVideoMode(VideoModeRequest)
    case setControl(camera: CameraPosition, setting: ControlValue)
    case cameraState(camera: CameraPosition, controls: [ControlValue])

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
        case .setVideoMode: return 15
        case .setControl: return 16
        case .cameraState: return 17
        }
    }

    /// The framed packet, ready to write to the socket.
    func encoded() -> Data {
        var w = ByteWriter()
        switch self {
        case let .hello(version, name, id):
            w.u16(version); w.string(name); w.string(id)
        case let .helloAck(version, name, model, cameras, presets, capabilities, appVersion):
            w.u16(version); w.string(name); w.string(model)
            w.u8(UInt8(cameras.count)); cameras.forEach { w.u8($0.rawValue) }
            w.u8(UInt8(presets.count)); presets.forEach { w.u8($0.rawValue) }
            w.u8(UInt8(capabilities.count))
            for camera in capabilities {
                w.u8(camera.camera.rawValue)
                w.u8(UInt8(camera.modes.count))
                camera.modes.forEach { w.u16($0.width); w.u16($0.height); w.u16($0.maxFPS) }
                w.u8(UInt8(camera.controls.count))
                for range in camera.controls {
                    w.u8(range.control.rawValue); w.u8(range.flags)
                    w.i32(range.min); w.i32(range.max); w.i32(range.step); w.i32(range.defaultValue)
                }
            }
            w.string(appVersion)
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
        case let .setVideoMode(mode):
            w.u16(mode.width); w.u16(mode.height); w.u16(mode.fps)
            w.u8(mode.orientation.rawValue); w.bool(mode.adaptive)
        case let .setControl(camera, setting):
            w.u8(camera.rawValue); Self.write(setting, to: &w)
        case let .cameraState(camera, controls):
            w.u8(camera.rawValue)
            w.u8(UInt8(controls.count)); controls.forEach { Self.write($0, to: &w) }
        case .stopStream, .requestKeyframe:
            break
        }
        return PacketFramer.frame(type: typeCode, payload: w.data)
    }

    private static func write(_ value: ControlValue, to w: inout ByteWriter) {
        w.u8(value.control.rawValue); w.bool(value.automatic); w.i32(value.value)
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
        func control() throws -> CameraControl {
            guard let value = CameraControl(rawValue: try r.u8()) else { throw WireError.invalidValue }
            return value
        }
        func controlValue() throws -> ControlValue {
            ControlValue(control: try control(), automatic: try r.bool(), value: try r.i32())
        }

        switch type {
        case 1: return .hello(protocolVersion: try r.u16(), clientName: try r.string(), clientID: try r.string())
        case 2:
            let version = try r.u16(), name = try r.string(), model = try r.string()
            let cameras = try (0 ..< Int(try r.u8())).map { _ in try camera() }
            let presets = try (0 ..< Int(try r.u8())).map { _ in try quality() }
            // The phone never receives HelloAck, so capabilities and version aren't decoded here.
            return .helloAck(protocolVersion: version, deviceName: name, deviceModel: model,
                             cameras: cameras, presets: presets, capabilities: [], appVersion: "")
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
        case 15:
            let width = try r.u16(), height = try r.u16(), fps = try r.u16()
            guard let orientation = Orientation(rawValue: try r.u8()) else { throw WireError.invalidValue }
            return .setVideoMode(VideoModeRequest(width: width, height: height, fps: fps,
                                                  orientation: orientation, adaptive: try r.bool()))
        case 16: return .setControl(camera: try camera(), setting: try controlValue())
        case 17:
            let position = try camera()
            return .cameraState(camera: position, controls: try (0 ..< Int(try r.u8())).map { _ in try controlValue() })
        default: return nil
        }
    }
}
