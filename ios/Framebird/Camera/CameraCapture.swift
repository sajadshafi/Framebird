import AVFoundation
import Foundation

enum CameraError: Error {
    case unavailable
    case permissionDenied
}

/// Owns the AVCaptureSession: camera selection, format choice for a VideoMode, native camera
/// adjustments and frame delivery.
final class CameraCapture: NSObject {
    /// Called on `videoQueue` for every captured frame.
    var onFrame: ((CVPixelBuffer, CMTime) -> Void)?

    let session = AVCaptureSession()
    let videoQueue = DispatchQueue(label: "com.birdscode.framebird.video", qos: .userInteractive)
    private let sessionQueue = DispatchQueue(label: "com.birdscode.framebird.camera")
    private let output = AVCaptureVideoDataOutput()

    // Confined to sessionQueue
    private var device: AVCaptureDevice?
    private var portrait = false

    /// Sizes offered to the desktop, landscape. It decides which of them the whole path carries.
    /// A size without a native format (1440p on most iPhones) is captured from a larger one and
    /// scaled down by the encoder.
    private static let offeredSizes: [(width: Int32, height: Int32)] =
        [(1280, 720), (1920, 1080), (2560, 1440), (3840, 2160)]
    private static let maxOfferedFPS = 60.0
    private static let maxZoom: CGFloat = 10
    private static let lightLevels: Int32 = 4
    private static let whiteBalanceRange: ClosedRange<Int32> = 2500 ... 8000
    private static let tintRange: ClosedRange<Int32> = -150 ... 150
    /// The longest exposure offered: one frame at 30 fps. Faster modes are clamped to their frame time.
    private static let longestExposureMicros: Int32 = 33_333

    static func requestAccess() async -> Bool {
        switch AVCaptureDevice.authorizationStatus(for: .video) {
        case .authorized: return true
        case .notDetermined: return await AVCaptureDevice.requestAccess(for: .video)
        default: return false
        }
    }

    static func device(for camera: CameraPosition) -> AVCaptureDevice? {
        AVCaptureDevice.default(.builtInWideAngleCamera, for: .video, position: camera == .front ? .front : .back)
    }

    /// Reconfigures and starts capture, then applies `controls`. Completion runs on the session
    /// queue with the camera's adjustments as they now stand.
    func start(camera: CameraPosition, mode: VideoMode, controls: [ControlValue],
               completion: @escaping (Result<[ControlValue], Error>) -> Void) {
        sessionQueue.async {
            do {
                try self.configure(camera: camera, mode: mode)
                if !self.session.isRunning {
                    self.session.startRunning()
                }
                if let device = self.device {
                    self.apply(controls, to: device)
                }
                completion(.success(self.state(desired: controls)))
            } catch {
                completion(.failure(error))
            }
        }
    }

    /// Applies adjustments to the running camera without restarting it. Completion runs on the
    /// session queue with the adjustments as they now stand.
    func apply(_ controls: [ControlValue], completion: @escaping ([ControlValue]) -> Void) {
        sessionQueue.async {
            guard let device = self.device else { return }
            self.apply(controls, to: device)
            completion(self.state(desired: controls))
        }
    }

    func stop() {
        sessionQueue.async {
            if let device = self.device {
                Self.turnOffLight(device)
            }
            if self.session.isRunning {
                self.session.stopRunning()
            }
        }
    }

    private func configure(camera: CameraPosition, mode: VideoMode) throws {
        guard AVCaptureDevice.authorizationStatus(for: .video) == .authorized else { throw CameraError.permissionDenied }
        guard let device = Self.device(for: camera) else { throw CameraError.unavailable }

        session.beginConfiguration()
        defer { session.commitConfiguration() }

        // The rear camera's light would otherwise stay on after switching to the front camera.
        if let previous = self.device, previous != device {
            Self.turnOffLight(previous)
        }
        session.inputs.forEach { session.removeInput($0) }
        let input = try AVCaptureDeviceInput(device: device)
        guard session.canAddInput(input) else { throw CameraError.unavailable }
        session.addInput(input)
        self.device = device

        if session.outputs.isEmpty {
            // Video-range 4:2:0 matches what the desktop's colour conversion expects.
            output.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange]
            output.alwaysDiscardsLateVideoFrames = true
            output.setSampleBufferDelegate(self, queue: videoQueue)
            guard session.canAddOutput(output) else { throw CameraError.unavailable }
            session.addOutput(output)
        }

        session.sessionPreset = .inputPriority
        try apply(mode: mode.landscape, to: device)

        portrait = mode.isPortrait
        if let connection = output.connection(with: .video) {
            if connection.isVideoStabilizationSupported {
                connection.preferredVideoStabilizationMode = .off // stabilization adds latency
            }
            Self.orient(connection, portrait: portrait, mirror: false, flip: false)
        }
    }

    /// 16:9 formats at least as large as `width` × `height`, smallest first. An exact match
    /// is used as is; a larger one is scaled down by the encoder.
    private static func formats(of device: AVCaptureDevice, covering width: Int32,
                                _ height: Int32) -> [AVCaptureDevice.Format] {
        device.formats
            .filter { format in
                let size = CMVideoFormatDescriptionGetDimensions(format.formatDescription)
                return size.width * 9 == size.height * 16 && size.width >= width && size.height >= height
            }
            .sorted {
                CMVideoFormatDescriptionGetDimensions($0.formatDescription).width <
                    CMVideoFormatDescriptionGetDimensions($1.formatDescription).width
            }
    }

    /// Picks the smallest format that covers the mode at its frame rate.
    private func apply(mode: VideoMode, to device: AVCaptureDevice) throws {
        let candidates = Self.formats(of: device, covering: mode.width, mode.height).filter { format in
            format.videoSupportedFrameRateRanges.contains { $0.maxFrameRate >= Double(mode.fps) }
        }
        guard let format = candidates.first else { throw CameraError.unavailable }

        try device.lockForConfiguration()
        defer { device.unlockForConfiguration() }
        device.activeFormat = format
        let duration = CMTime(value: 1, timescale: mode.fps)
        device.activeVideoMinFrameDuration = duration
        device.activeVideoMaxFrameDuration = duration
    }

    /// Rotates frames upright for portrait output (landscape keeps the sensor's orientation),
    /// turns them upside down for `flip` and mirrors them for `mirror`. All of it happens in the
    /// capture pipeline, so it costs nothing extra.
    private static func orient(_ connection: AVCaptureConnection, portrait: Bool, mirror: Bool, flip: Bool) {
        if #available(iOS 17.0, *) {
            let angle: CGFloat = (portrait ? 90 : 0) + (flip ? 180 : 0)
            if connection.isVideoRotationAngleSupported(angle), connection.videoRotationAngle != angle {
                connection.videoRotationAngle = angle
            }
        } else if connection.isVideoOrientationSupported {
            let orientation: AVCaptureVideoOrientation = portrait ? (flip ? .portraitUpsideDown : .portrait)
                                                                   : (flip ? .landscapeLeft : .landscapeRight)
            if connection.videoOrientation != orientation {
                connection.videoOrientation = orientation
            }
        }
        if connection.isVideoMirroringSupported {
            connection.automaticallyAdjustsVideoMirroring = false
            if connection.isVideoMirrored != mirror {
                connection.isVideoMirrored = mirror
            }
        }
    }

    // MARK: - Capabilities

    /// What `camera` offers: the sizes it captures and the adjustments it supports natively.
    /// Anything it can't do is left out, so the desktop never shows a control that does nothing.
    static func capabilities(for camera: CameraPosition) -> CameraCapabilities? {
        guard let device = device(for: camera) else { return nil }

        let modes: [ModeCapability] = offeredSizes.compactMap { size in
            let rates = formats(of: device, covering: size.width, size.height)
                .flatMap(\.videoSupportedFrameRateRanges)
                .map { min($0.maxFrameRate, maxOfferedFPS) }
            guard let best = rates.max(), best >= 24 else { return nil }
            return ModeCapability(width: UInt16(size.width), height: UInt16(size.height), maxFPS: UInt16(best))
        }

        var controls: [ControlRange] = []
        let format = device.activeFormat
        if device.isExposureModeSupported(.custom) {
            let shortest = Int32(max(1, (CMTimeGetSeconds(format.minExposureDuration) * 1_000_000).rounded(.up)))
            controls.append(ControlRange(control: .exposureTime, flags: ControlRange.hasAuto | ControlRange.logScale,
                                         min: shortest, max: longestExposureMicros, step: 1,
                                         defaultValue: longestExposureMicros / 2))
            controls.append(ControlRange(control: .iso, flags: ControlRange.hasAuto,
                                         min: Int32(format.minISO.rounded(.up)), max: Int32(format.maxISO),
                                         step: 1, defaultValue: Int32(format.minISO.rounded(.up))))
        }
        if device.maxExposureTargetBias > device.minExposureTargetBias {
            controls.append(ControlRange(control: .exposureBias, flags: 0,
                                         min: Int32((device.minExposureTargetBias * 100).rounded()),
                                         max: Int32((device.maxExposureTargetBias * 100).rounded()),
                                         step: 10, defaultValue: 0))
        }
        if device.isLockingWhiteBalanceWithCustomDeviceGainsSupported {
            controls.append(ControlRange(control: .whiteBalance, flags: ControlRange.hasAuto,
                                         min: whiteBalanceRange.lowerBound, max: whiteBalanceRange.upperBound,
                                         step: 50, defaultValue: 5000))
            controls.append(ControlRange(control: .tint, flags: 0, min: tintRange.lowerBound,
                                         max: tintRange.upperBound, step: 1, defaultValue: 0))
        }
        if device.isLockingFocusWithCustomLensPositionSupported && device.isFocusModeSupported(.continuousAutoFocus) {
            controls.append(ControlRange(control: .focus, flags: ControlRange.hasAuto, min: 0, max: 100, step: 1,
                                         defaultValue: 50))
        }
        let zoom = min(format.videoMaxZoomFactor, maxZoom)
        if zoom > 1 {
            // A single wide-angle camera: all of its zoom is digital.
            controls.append(ControlRange(control: .zoom, flags: 0, min: 100, max: Int32(zoom * 100), step: 10,
                                         defaultValue: 100))
        }
        if device.hasTorch && device.isTorchModeSupported(.on) {
            controls.append(ControlRange(control: .light, flags: 0, min: 0, max: lightLevels, step: 1, defaultValue: 0))
        }
        controls.append(ControlRange(control: .mirror, flags: 0, min: 0, max: 1, step: 1, defaultValue: 0))
        controls.append(ControlRange(control: .flip, flags: 0, min: 0, max: 1, step: 1, defaultValue: 0))
        return CameraCapabilities(camera: camera, modes: modes, controls: controls)
    }

    // MARK: - Adjustments

    /// Applies the desired adjustments. Runs on the session queue.
    private func apply(_ controls: [ControlValue], to device: AVCaptureDevice) {
        guard (try? device.lockForConfiguration()) != nil else { return }
        defer { device.unlockForConfiguration() }
        let manual = Dictionary(controls.filter { !$0.automatic }.map { ($0.control, $0.value) },
                                uniquingKeysWith: { _, last in last })
        let all = Set(controls.map(\.control))

        // Exposure time and ISO go together: iOS has no shutter or ISO priority, so while one is
        // manual the other holds its current automatic value.
        if all.contains(.exposureTime) || all.contains(.iso) {
            if manual[.exposureTime] != nil || manual[.iso] != nil {
                if device.isExposureModeSupported(.custom) {
                    let format = device.activeFormat
                    let frame = CMTimeGetSeconds(device.activeVideoMaxFrameDuration)
                    var duration = device.exposureDuration
                    if let micros = manual[.exposureTime] {
                        let seconds = min(max(Double(micros) / 1_000_000, CMTimeGetSeconds(format.minExposureDuration)),
                                          min(frame, CMTimeGetSeconds(format.maxExposureDuration)))
                        duration = CMTime(seconds: seconds, preferredTimescale: 1_000_000)
                    }
                    let iso = min(max(manual[.iso].map { Float($0) } ?? device.iso, format.minISO), format.maxISO)
                    device.setExposureModeCustom(duration: duration, iso: iso, completionHandler: nil)
                }
            } else if device.isExposureModeSupported(.continuousAutoExposure) {
                device.exposureMode = .continuousAutoExposure
            }
        }

        // White balance and tint likewise: tint is part of a manual white balance.
        if all.contains(.whiteBalance) {
            if let kelvin = manual[.whiteBalance], device.isLockingWhiteBalanceWithCustomDeviceGainsSupported {
                let temperature = Float(min(max(kelvin, Self.whiteBalanceRange.lowerBound), Self.whiteBalanceRange.upperBound))
                let tint = Float(min(max(manual[.tint] ?? 0, Self.tintRange.lowerBound), Self.tintRange.upperBound))
                let gains = device.deviceWhiteBalanceGains(
                    for: AVCaptureDevice.WhiteBalanceTemperatureAndTintValues(temperature: temperature, tint: tint))
                device.setWhiteBalanceModeLocked(with: Self.clamped(gains, for: device), completionHandler: nil)
            } else if device.isWhiteBalanceModeSupported(.continuousAutoWhiteBalance) {
                device.whiteBalanceMode = .continuousAutoWhiteBalance
            }
        }

        for setting in controls {
            switch setting.control {
            case .exposureBias:
                let bias = min(max(Float(setting.value) / 100, device.minExposureTargetBias), device.maxExposureTargetBias)
                device.setExposureTargetBias(bias, completionHandler: nil)
            case .focus:
                if setting.automatic {
                    if device.isFocusModeSupported(.continuousAutoFocus) {
                        device.focusMode = .continuousAutoFocus
                    }
                } else if device.isLockingFocusWithCustomLensPositionSupported {
                    device.setFocusModeLocked(lensPosition: Float(min(max(setting.value, 0), 100)) / 100,
                                              completionHandler: nil)
                }
            case .zoom:
                let factor = CGFloat(setting.value) / 100
                device.videoZoomFactor = min(max(factor, device.minAvailableVideoZoomFactor),
                                             min(device.maxAvailableVideoZoomFactor, Self.maxZoom))
            case .light:
                guard device.hasTorch else { break }
                if setting.value <= 0 {
                    device.torchMode = .off
                } else {
                    // The phone caps the torch when it's warm; use what it allows.
                    let level = min(Float(setting.value) / Float(Self.lightLevels), AVCaptureDevice.maxAvailableTorchLevel)
                    if level > 0 {
                        try? device.setTorchModeOn(level: level)
                    } else {
                        device.torchMode = .off
                    }
                }
            case .exposureTime, .iso, .whiteBalance, .tint, .mirror, .flip:
                break // applied above or below
            case .brightness:
                break // iPhone cameras have no separate brightness control; exposure time and compensation cover it
            }
        }

        if (all.contains(.mirror) || all.contains(.flip)), let connection = output.connection(with: .video) {
            Self.orient(connection, portrait: portrait, mirror: (manual[.mirror] ?? 0) != 0,
                        flip: (manual[.flip] ?? 0) != 0)
        }
    }

    private static func turnOffLight(_ device: AVCaptureDevice) {
        guard device.hasTorch, device.torchMode != .off, (try? device.lockForConfiguration()) != nil else { return }
        device.torchMode = .off
        device.unlockForConfiguration()
    }

    private static func clamped(_ gains: AVCaptureDevice.WhiteBalanceGains,
                                for device: AVCaptureDevice) -> AVCaptureDevice.WhiteBalanceGains {
        let limit = device.maxWhiteBalanceGain
        return AVCaptureDevice.WhiteBalanceGains(redGain: min(max(gains.redGain, 1), limit),
                                                 greenGain: min(max(gains.greenGain, 1), limit),
                                                 blueGain: min(max(gains.blueGain, 1), limit))
    }

    /// The active camera's adjustments. Manual ones report what was asked for (the camera
    /// applies them asynchronously); automatic ones report what the camera chose just now.
    private func state(desired: [ControlValue]) -> [ControlValue] {
        guard let device else { return [] }
        let manual = Dictionary(desired.filter { !$0.automatic }.map { ($0.control, $0.value) },
                                uniquingKeysWith: { _, last in last })

        var values: [ControlValue] = []
        if device.isExposureModeSupported(.custom) {
            let micros = Int32((CMTimeGetSeconds(device.exposureDuration) * 1_000_000).rounded())
            values.append(ControlValue(control: .exposureTime, automatic: manual[.exposureTime] == nil,
                                       value: manual[.exposureTime] ?? micros))
            values.append(ControlValue(control: .iso, automatic: manual[.iso] == nil,
                                       value: manual[.iso] ?? Int32(device.iso.rounded())))
        }
        values.append(ControlValue(control: .exposureBias, automatic: false,
                                   value: Int32((device.exposureTargetBias * 100).rounded())))
        if device.isLockingWhiteBalanceWithCustomDeviceGainsSupported {
            let current = device.temperatureAndTintValues(for: device.deviceWhiteBalanceGains)
            values.append(ControlValue(control: .whiteBalance, automatic: manual[.whiteBalance] == nil,
                                       value: manual[.whiteBalance] ?? Int32(current.temperature.rounded())))
            values.append(ControlValue(control: .tint, automatic: false,
                                       value: manual[.tint] ?? Int32(current.tint.rounded())))
        }
        if device.isLockingFocusWithCustomLensPositionSupported {
            values.append(ControlValue(control: .focus, automatic: manual[.focus] == nil,
                                       value: manual[.focus] ?? Int32((device.lensPosition * 100).rounded())))
        }
        values.append(ControlValue(control: .zoom, automatic: false, value: Int32((device.videoZoomFactor * 100).rounded())))
        if device.hasTorch {
            values.append(ControlValue(control: .light, automatic: false, value: manual[.light] ?? 0))
        }
        values.append(ControlValue(control: .mirror, automatic: false, value: manual[.mirror] ?? 0))
        values.append(ControlValue(control: .flip, automatic: false, value: manual[.flip] ?? 0))
        return values
    }
}

extension CameraCapture: AVCaptureVideoDataOutputSampleBufferDelegate {
    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer,
                       from connection: AVCaptureConnection) {
        guard let pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        onFrame?(pixelBuffer, CMSampleBufferGetPresentationTimeStamp(sampleBuffer))
    }
}
