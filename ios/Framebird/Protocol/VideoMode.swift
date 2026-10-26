import Foundation

/// A concrete capture and encode mode. Mirrors core/session/quality.
/// Width and height are as encoded, so portrait modes are taller than wide.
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

    /// The mode for a desktop's SetVideoMode. A warm phone steps an adaptive request
    /// down to 720p at 30 fps, and any request once it's critical. The desktop sees
    /// the change in the next StreamFormat and tells the user.
    static func resolve(_ request: VideoModeRequest, thermal: ThermalLevel) -> VideoMode {
        var mode = VideoMode(width: Int32(request.width), height: Int32(request.height), fps: Int32(request.fps))
        let hot = thermal == .critical || (request.adaptive && thermal.rawValue >= ThermalLevel.serious.rawValue)
        if hot && (mode.height > 720 || mode.fps > 30) {
            mode = .hd720p30
        }
        return request.orientation == .portrait ? mode.rotated : mode
    }

    var isPortrait: Bool { height > width }
    var rotated: VideoMode { VideoMode(width: height, height: width, fps: fps) }
    /// The landscape size, which is how camera formats are listed.
    var landscape: VideoMode { isPortrait ? rotated : self }

    /// "720p", "1080p" or "4K".
    var label: String {
        let lines = min(width, height)
        return lines >= 2160 ? "4K" : "\(lines)p"
    }

    /// Target bitrate in bits per second (~0.07 bits per pixel per frame).
    var bitrate: Int {
        Int(Double(width) * Double(height) * Double(fps) * 0.07)
    }
}
