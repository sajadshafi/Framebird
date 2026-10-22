import AVFoundation
import Foundation
import UIKit

/// The phone side of a Framebird session: answers the desktop, drives the camera and
/// encoder, and forwards encoded frames.
///
/// Threading: protocol state is confined to `server.queue`; the encoder is only touched
/// on `camera.videoQueue`; `onStatus` is delivered on the main queue.
final class StreamController {
    enum Status: Equatable {
        case waiting
        case connected(computer: String)
        case streaming(computer: String, mode: VideoMode, overUSB: Bool)
        case failed(String)
    }

    var onStatus: ((Status) -> Void)?

    let camera = CameraCapture()
    private let server = StreamServer()
    private let encoder = VideoEncoder()
    private let monitor = DeviceMonitor()

    // Confined to server.queue
    private var computerName = ""
    private var overUSB = false
    private var streaming = false
    private var position = CameraPosition.back
    private var quality = QualityPreset.auto
    private var mode = VideoMode.hd720p30
    private var formatSent = false
    private var awaitingKeyframe = true

    private var queue: DispatchQueue { server.queue }

    func start(deviceName: String) {
        server.delegate = self
        encoder.onEncoded = { [weak self] frame in
            self?.queue.async { self?.forward(frame) }
        }
        camera.onFrame = { [weak self] pixelBuffer, time in
            self?.encoder.encode(pixelBuffer, presentationTime: time)
        }
        monitor.onChange = { [weak self] in
            self?.queue.async { self?.deviceConditionsChanged() }
        }
        server.start(serviceName: deviceName)
    }

    // MARK: - Streaming

    private func startCapture() {
        mode = VideoMode.resolve(quality, overUSB: overUSB, thermal: monitor.thermal)
        formatSent = false
        awaitingKeyframe = true

        let mode = self.mode
        camera.videoQueue.async { [encoder] in try? encoder.configure(mode: mode) }
        camera.start(camera: position, mode: mode) { [weak self] result in
            guard let self else { return }
            self.queue.async {
                switch result {
                case .success:
                    self.publish(.streaming(computer: self.computerName, mode: mode, overUSB: self.overUSB))
                case let .failure(error):
                    let denied = (error as? CameraError) == .permissionDenied
                    self.server.send(.error(denied ? .permissionDenied : .cameraUnavailable,
                                            denied ? "Camera access is turned off." : "The camera is unavailable."))
                    self.publish(.failed(denied ? "Allow camera access in Settings to stream."
                                                : "The camera is in use by another app."))
                }
            }
        }
    }

    private func stopCapture() {
        streaming = false
        camera.stop()
        camera.videoQueue.async { [encoder] in encoder.invalidate() }
    }

    private func forward(_ frame: EncodedFrame) {
        guard streaming else { return }

        if !formatSent {
            guard frame.isKeyframe, let sps = frame.sps, let pps = frame.pps else { return }
            server.send(.streamFormat(width: UInt16(mode.width), height: UInt16(mode.height),
                                      fps: UInt16(mode.fps), sps: sps, pps: pps))
            formatSent = true
        }

        // After a drop, everything up to the next keyframe would decode as garbage.
        if awaitingKeyframe && !frame.isKeyframe { return }

        let sent = server.sendVideo(.videoFrame(ptsMicros: frame.ptsMicros, keyframe: frame.isKeyframe,
                                                avcc: frame.avcc))
        awaitingKeyframe = !sent
        if !sent {
            camera.videoQueue.async { [encoder] in encoder.requestKeyframe() }
        }
    }

    private func deviceConditionsChanged() {
        server.send(monitor.status)
        // Step quality down (or back up) when the thermal state changes the resolved mode.
        if streaming, VideoMode.resolve(quality, overUSB: overUSB, thermal: monitor.thermal) != mode {
            startCapture()
        }
    }

    private func publish(_ status: Status) {
        DispatchQueue.main.async { self.onStatus?(status) }
    }

    private static var availableCameras: [CameraPosition] {
        [CameraPosition.back, .front].filter { position in
            AVCaptureDevice.default(.builtInWideAngleCamera, for: .video,
                                    position: position == .front ? .front : .back) != nil
        }
    }
}

extension StreamController: StreamServerDelegate {
    func serverDidStart(_ server: StreamServer) {
        publish(.waiting)
    }

    func server(_ server: StreamServer, didFailWith error: Error) {
        publish(.failed("Framebird couldn't start its connection service. Check Local Network access in Settings."))
    }

    func server(_ server: StreamServer, clientDidConnect overUSB: Bool) {
        self.overUSB = overUSB
    }

    func server(_ server: StreamServer, didReceive message: Message) {
        switch message {
        case let .hello(version, clientName, _):
            guard version == UInt16(Wire.version) else {
                server.send(.error(.unsupportedVersion, "Update Framebird on this iPhone or your computer."))
                return
            }
            computerName = clientName
            server.send(.helloAck(protocolVersion: UInt16(Wire.version), deviceName: UIDeviceName.current,
                                  deviceModel: DeviceMonitor.modelIdentifier, cameras: Self.availableCameras,
                                  presets: QualityPreset.allCases))
            server.send(monitor.status)
            publish(.connected(computer: clientName))

        case let .startStream(camera, quality):
            position = camera
            self.quality = quality
            streaming = true
            startCapture()

        case .stopStream:
            stopCapture()
            publish(.connected(computer: computerName))

        case let .setCamera(camera):
            position = camera
            if streaming { startCapture() }

        case let .setQuality(quality):
            self.quality = quality
            if streaming { startCapture() }

        case .requestKeyframe:
            camera.videoQueue.async { [encoder] in encoder.requestKeyframe() }

        case let .ping(nonce, sent):
            server.send(.pong(nonce: nonce, sentMicros: sent))

        case .bye, .pong, .helloAck, .streamFormat, .videoFrame, .deviceStatus, .error:
            break
        }
    }

    func serverClientDidDisconnect(_ server: StreamServer) {
        stopCapture()
        computerName = ""
        publish(.waiting)
    }
}

/// UIDevice must be read on the main thread; cache the name for background use.
enum UIDeviceName {
    static var current = "iPhone"
}
