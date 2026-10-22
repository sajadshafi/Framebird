import SwiftUI

/// Colours from the Framebird interface concept, shared with the desktop app.
enum Theme {
    static let background = Color(hex: 0x141D26)
    static let surface = Color(hex: 0x18232C)
    static let stroke = Color(hex: 0x34434C)
    static let textPrimary = Color(hex: 0xEEF4F3)
    static let textSecondary = Color(hex: 0xA9C3BC)
    static let accent = Color(hex: 0x46C5AE)
    static let onAccent = Color(hex: 0x102B29)
    static let ready = Color(hex: 0x54D6AD)
    static let warning = Color(hex: 0xE6BD68)
    static let error = Color(hex: 0xF27770)
}

extension Color {
    init(hex: UInt32) {
        self.init(red: Double((hex >> 16) & 0xFF) / 255,
                  green: Double((hex >> 8) & 0xFF) / 255,
                  blue: Double(hex & 0xFF) / 255)
    }
}
