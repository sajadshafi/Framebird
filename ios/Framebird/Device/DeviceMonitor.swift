import Foundation
import UIKit

/// Reports battery and thermal state, so the desktop can show it and quality can adapt.
final class DeviceMonitor {
    var onChange: (() -> Void)?

    private var observers: [NSObjectProtocol] = []

    init() {
        UIDevice.current.isBatteryMonitoringEnabled = true
        let center = NotificationCenter.default
        let names: [Notification.Name] = [
            UIDevice.batteryLevelDidChangeNotification,
            UIDevice.batteryStateDidChangeNotification,
            ProcessInfo.thermalStateDidChangeNotification,
        ]
        observers = names.map { name in
            center.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in self?.onChange?() }
        }
    }

    deinit {
        observers.forEach { NotificationCenter.default.removeObserver($0) }
    }

    var thermal: ThermalLevel {
        switch ProcessInfo.processInfo.thermalState {
        case .nominal: return .nominal
        case .fair: return .fair
        case .serious: return .serious
        case .critical: return .critical
        @unknown default: return .nominal
        }
    }

    var status: Message {
        let device = UIDevice.current
        let level = device.batteryLevel
        let percent: UInt8 = level < 0 ? 255 : UInt8((level * 100).rounded())
        let charging = device.batteryState == .charging || device.batteryState == .full
        return .deviceStatus(batteryPercent: percent, charging: charging, thermal: thermal)
    }

    /// Hardware identifier such as "iPhone15,2".
    static var modelIdentifier: String {
        var info = utsname()
        uname(&info)
        return withUnsafeBytes(of: &info.machine) { buffer in
            String(decoding: buffer.prefix(while: { $0 != 0 }), as: UTF8.self)
        }
    }
}
