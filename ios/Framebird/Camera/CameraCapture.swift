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

    /// Sizes offered to the desktop, landscape. It decides which of them the whole path carries.
    /// A size without a native format (1440p on most iPhones) is captured from a larger one and
    /// scaled down by the encoder.
    private static let offeredSizes: [(width: Int32, height: Int32)] =
        [(1280, 720), (1920, 1080), (2560, 1440), (3840, 2160)]
    private static let maxOfferedFPS = 60.0
    private static let maxZoom: CGFloat = 10
    private static let lightLevels: Int32 = 3
    private static let whiteBalanceRange: ClosedRange<Int32> = 2500 ... 8000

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
                    Self.apply(controls, to: device)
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
            Self.apply(controls, to: device)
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

        if let connection = output.connection(with: .video) {
            if connection.isVideoStabilizationSupported {
                connection.preferredVideoStabilizationMode = .off // stabilization adds latency
            }
            Self.rotate(connection, portrait: mode.isPortrait)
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

    /// Rotates frames upright for portrait output; landscape keeps the sensor's orientation.
    private static func rotate(_ connection: AVCaptureConnection, portrait: Bool) {
        if #available(iOS 17.0, *) {
            let angle: CGFloat = portrait ? 90 : 0
            if connection.isVideoRotationAngleSupported(angle) {
                connection.videoRotationAngle = angle
            }
        } else if connection.isVideoOrientationSupported {
            connection.videoOrientation = portrait ? .portrait : .landscapeRight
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
        return CameraCapabilities(camera: camera, modes: modes, controls: controls)
    }

    // MARK: - Adjustments

    private static func apply(_ controls: [ControlValue], to device: AVCaptureDevice) {
        guard (try? device.lockForConfiguration()) != nil else { return }
        defer { device.unlockForConfiguration() }

        for setting in controls {
            switch setting.control {
            case .iso:
                if setting.automatic {
                    if device.isExposureModeSupported(.continuousAutoExposure) {
                        device.exposureMode = .continuousAutoExposure
                    }
                } else if device.isExposureModeSupported(.custom) {
                    let format = device.activeFormat
                    let iso = min(max(Float(setting.value), format.minISO), format.maxISO)
                    device.setExposureModeCustom(duration: AVCaptureDevice.currentExposureDuration, iso: iso,
                                                 completionHandler: nil)
                }
            case .exposureBias:
                let bias = min(max(Float(setting.value) / 100, device.minExposureTargetBias), device.maxExposureTargetBias)
                device.setExposureTargetBias(bias, completionHandler: nil)
            case .whiteBalance:
                if setting.automatic {
                    if device.isWhiteBalanceModeSupported(.continuousAutoWhiteBalance) {
                        device.whiteBalanceMode = .continuousAutoWhiteBalance
                    }
                } else if device.isLockingWhiteBalanceWithCustomDeviceGainsSupported {
                    let kelvin = Float(min(max(setting.value, whiteBalanceRange.lowerBound), whiteBalanceRange.upperBound))
                    let gains = device.deviceWhiteBalanceGains(
                        for: AVCaptureDevice.WhiteBalanceTemperatureAndTintValues(temperature: kelvin, tint: 0))
                    device.setWhiteBalanceModeLocked(with: clamped(gains, for: device), completionHandler: nil)
                }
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
                                             min(device.maxAvailableVideoZoomFactor, maxZoom))
            case .light:
                guard device.hasTorch else { break }
                if setting.value <= 0 {
                    device.torchMode = .off
                } else {
                    // The phone caps the torch when it's warm; use what it allows.
                    let level = min(Float(setting.value) / Float(lightLevels), AVCaptureDevice.maxAvailableTorchLevel)
                    if level > 0 {
                        try? device.setTorchModeOn(level: level)
                    } else {
                        device.torchMode = .off
                    }
                }
            case .brightness:
                break // no separate brightness control on iPhone cameras: exposure compensation covers it
            }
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
            let automatic = device.exposureMode != .custom && manual[.iso] == nil
            values.append(ControlValue(control: .iso, automatic: automatic,
                                       value: manual[.iso] ?? Int32(device.iso.rounded())))
        }
        values.append(ControlValue(control: .exposureBias, automatic: false,
                                   value: Int32((device.exposureTargetBias * 100).rounded())))
        if device.isLockingWhiteBalanceWithCustomDeviceGainsSupported {
            let current = device.temperatureAndTintValues(for: device.deviceWhiteBalanceGains).temperature
            values.append(ControlValue(control: .whiteBalance, automatic: manual[.whiteBalance] == nil,
                                       value: manual[.whiteBalance] ?? Int32(current.rounded())))
        }
        if device.isLockingFocusWithCustomLensPositionSupported {
            values.append(ControlValue(control: .focus, automatic: manual[.focus] == nil,
                                       value: manual[.focus] ?? Int32((device.lensPosition * 100).rounded())))
        }
        values.append(ControlValue(control: .zoom, automatic: false, value: Int32((device.videoZoomFactor * 100).rounded())))
        if device.hasTorch {
            values.append(ControlValue(control: .light, automatic: false, value: manual[.light] ?? 0))
        }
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
