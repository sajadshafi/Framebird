import AVFoundation
import Foundation
import UIKit

/// The phone side of a Framebird session: answers the desktop, drives the camera and
/// encoder, applies camera adjustments, and forwards encoded frames.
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
    private var request: VideoModeRequest? // from SetVideoMode; replaces `quality` once received
    private var controls: [CameraPosition: [CameraControl: ControlValue]] = [:] // per camera, as the desktop set them
    private var mode = VideoMode.hd720p30
    private var restartPending = false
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

    private var resolvedMode: VideoMode {
        if let request {
            return VideoMode.resolve(request, thermal: monitor.thermal)
        }
        return VideoMode.resolve(quality, overUSB: overUSB, thermal: monitor.thermal)
    }

    private func desiredControls(_ camera: CameraPosition) -> [ControlValue] {
        Array(controls[camera, default: [:]].values)
    }

    private func startCapture() {
        mode = resolvedMode
        formatSent = false
        awaitingKeyframe = true

        let mode = self.mode
        let position = self.position
        camera.videoQueue.async { [encoder] in try? encoder.configure(mode: mode) }
        camera.start(camera: position, mode: mode, controls: desiredControls(position)) { [weak self] result in
            guard let self else { return }
            self.queue.async {
                switch result {
                case let .success(state):
                    self.server.send(.cameraState(camera: position, controls: state))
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

    /// Changes often arrive together (a camera and its mode), so capture restarts once for all of them.
    private func scheduleRestart() {
        guard streaming, !restartPending else { return }
        restartPending = true
        queue.async { [weak self] in
            guard let self else { return }
            self.restartPending = false
            if self.streaming { self.startCapture() }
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
        if streaming, resolvedMode != mode {
            startCapture()
        }
    }

    private func publish(_ status: Status) {
        DispatchQueue.main.async { self.onStatus?(status) }
    }

    private static var availableCameras: [CameraPosition] {
        [CameraPosition.back, .front].filter { CameraCapture.device(for: $0) != nil }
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
            request = nil
            controls = [:]
            let cameras = Self.availableCameras
            server.send(.helloAck(protocolVersion: UInt16(Wire.version), deviceName: UIDeviceName.current,
                                  deviceModel: DeviceMonitor.modelIdentifier, cameras: cameras,
                                  presets: QualityPreset.allCases,
                                  capabilities: cameras.compactMap { CameraCapture.capabilities(for: $0) },
                                  appVersion: AppInfo.summary))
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
            scheduleRestart()

        case let .setQuality(quality):
            self.quality = quality
            scheduleRestart()

        case let .setVideoMode(request):
            self.request = request
            if resolvedMode != mode { scheduleRestart() }

        case let .setControl(camera, setting):
            controls[camera, default: [:]][setting.control] = setting
            // Adjustments apply live; the stream keeps running.
            if streaming && camera == position {
                self.camera.apply(desiredControls(camera)) { [weak self] state in
                    self?.server.send(.cameraState(camera: camera, controls: state))
                }
            }

        case .requestKeyframe:
            camera.videoQueue.async { [encoder] in encoder.requestKeyframe() }

        case let .ping(nonce, sent):
            server.send(.pong(nonce: nonce, sentMicros: sent))

        case .bye, .pong, .helloAck, .streamFormat, .videoFrame, .deviceStatus, .error, .cameraState:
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
