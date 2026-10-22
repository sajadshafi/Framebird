import AVFoundation
import Foundation

enum CameraError: Error {
    case unavailable
    case permissionDenied
}

/// Owns the AVCaptureSession: camera selection, format choice for a VideoMode, and frame delivery.
final class CameraCapture: NSObject {
    /// Called on `videoQueue` for every captured frame.
    var onFrame: ((CVPixelBuffer, CMTime) -> Void)?

    let session = AVCaptureSession()
    let videoQueue = DispatchQueue(label: "com.birdscode.framebird.video", qos: .userInteractive)
    private let sessionQueue = DispatchQueue(label: "com.birdscode.framebird.camera")
    private let output = AVCaptureVideoDataOutput()

    static func requestAccess() async -> Bool {
        switch AVCaptureDevice.authorizationStatus(for: .video) {
        case .authorized: return true
        case .notDetermined: return await AVCaptureDevice.requestAccess(for: .video)
        default: return false
        }
    }

    /// Reconfigures and starts capture. Completion runs on the session queue.
    func start(camera: CameraPosition, mode: VideoMode, completion: @escaping (Result<Void, Error>) -> Void) {
        sessionQueue.async {
            do {
                try self.configure(camera: camera, mode: mode)
                if !self.session.isRunning {
                    self.session.startRunning()
                }
                completion(.success(()))
            } catch {
                completion(.failure(error))
            }
        }
    }

    func stop() {
        sessionQueue.async {
            if self.session.isRunning {
                self.session.stopRunning()
            }
        }
    }

    private func configure(camera: CameraPosition, mode: VideoMode) throws {
        guard AVCaptureDevice.authorizationStatus(for: .video) == .authorized else { throw CameraError.permissionDenied }
        let position: AVCaptureDevice.Position = camera == .front ? .front : .back
        guard let device = AVCaptureDevice.default(.builtInWideAngleCamera, for: .video, position: position) else {
            throw CameraError.unavailable
        }

        session.beginConfiguration()
        defer { session.commitConfiguration() }

        session.inputs.forEach { session.removeInput($0) }
        let input = try AVCaptureDeviceInput(device: device)
        guard session.canAddInput(input) else { throw CameraError.unavailable }
        session.addInput(input)

        if session.outputs.isEmpty {
            // Video-range 4:2:0 matches what the desktop's colour conversion expects.
            output.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange]
            output.alwaysDiscardsLateVideoFrames = true
            output.setSampleBufferDelegate(self, queue: videoQueue)
            guard session.canAddOutput(output) else { throw CameraError.unavailable }
            session.addOutput(output)
        }

        session.sessionPreset = .inputPriority
        try apply(mode: mode, to: device)

        if let connection = output.connection(with: .video) {
            if connection.isVideoStabilizationSupported {
                connection.preferredVideoStabilizationMode = .off // stabilization adds latency
            }
        }
    }

    /// Picks the smallest native format that covers the mode at its frame rate.
    private func apply(mode: VideoMode, to device: AVCaptureDevice) throws {
        let candidates = device.formats.filter { format in
            let size = CMVideoFormatDescriptionGetDimensions(format.formatDescription)
            let supportsRate = format.videoSupportedFrameRateRanges.contains { $0.maxFrameRate >= Double(mode.fps) }
            return size.width == mode.width && size.height == mode.height && supportsRate
        }
        guard let format = candidates.first else { throw CameraError.unavailable }

        try device.lockForConfiguration()
        defer { device.unlockForConfiguration() }
        device.activeFormat = format
        let duration = CMTime(value: 1, timescale: mode.fps)
        device.activeVideoMinFrameDuration = duration
        device.activeVideoMaxFrameDuration = duration
    }
}

extension CameraCapture: AVCaptureVideoDataOutputSampleBufferDelegate {
    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer,
                       from connection: AVCaptureConnection) {
        guard let pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        onFrame?(pixelBuffer, CMSampleBufferGetPresentationTimeStamp(sampleBuffer))
    }
}
