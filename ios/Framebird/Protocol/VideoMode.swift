import Foundation

/// A concrete capture and encode mode. Mirrors core/session/quality.
struct VideoMode: Equatable {
    let width: Int32
    let height: Int32
    let fps: Int32

    static let hd720p30 = VideoMode(width: 1280, height: 720, fps: 30)
    static let hd1080p30 = VideoMode(width: 1920, height: 1080, fps: 30)
    static let hd1080p60 = VideoMode(width: 1920, height: 1080, fps: 60)

    /// `auto` starts at 1080p over USB and 720p over Wi-Fi; heat steps it down.
    static func resolve(_ preset: QualityPreset, overUSB: Bool, thermal: ThermalLevel) -> VideoMode {
        let requested: VideoMode
        switch preset {
        case .hd720p30: requested = .hd720p30
        case .hd1080p30: requested = .hd1080p30
        case .hd1080p60: requested = .hd1080p60
        case .auto: requested = overUSB ? .hd1080p30 : .hd720p30
        }
        if thermal.rawValue >= ThermalLevel.serious.rawValue && requested != .hd720p30 {
            return .hd720p30
        }
        return requested
    }

    /// Target bitrate in bits per second (~0.07 bits per pixel per frame).
    var bitrate: Int {
        Int(Double(width) * Double(height) * Double(fps) * 0.07)
    }
}
