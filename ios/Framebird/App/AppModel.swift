import SwiftUI
import UIKit

/// UI-facing state for the iPhone app.
@MainActor
final class AppModel: ObservableObject {
    @Published private(set) var status: StreamController.Status = .waiting
    @Published private(set) var cameraAllowed = true

    let controller = StreamController()

    func start() async {
        UIDeviceName.current = UIDevice.current.name
        cameraAllowed = await CameraCapture.requestAccess()

        controller.onStatus = { [weak self] status in
            self?.status = status
            // Keep the phone awake only while it's actually streaming.
            if case .streaming = status {
                UIApplication.shared.isIdleTimerDisabled = true
            } else {
                UIApplication.shared.isIdleTimerDisabled = false
            }
        }
        controller.start(deviceName: UIDeviceName.current)
    }

    func openSettings() {
        if let url = URL(string: UIApplication.openSettingsURLString) {
            UIApplication.shared.open(url)
        }
    }
}
