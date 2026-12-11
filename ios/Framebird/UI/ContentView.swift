import SwiftUI

struct ContentView: View {
    @EnvironmentObject private var model: AppModel
    @State private var showingAbout = false

    var body: some View {
        ZStack {
            Theme.background.ignoresSafeArea()

            VStack(alignment: .leading, spacing: 20) {
                header
                if !model.cameraAllowed {
                    PermissionCard(openSettings: model.openSettings)
                } else {
                    if case .streaming = model.status {
                        CameraPreview(session: model.controller.camera.session)
                            .aspectRatio(16 / 9, contentMode: .fit)
                            .clipShape(RoundedRectangle(cornerRadius: 16))
                            .overlay(alignment: .topLeading) { LiveBadge().padding(12) }
                    }
                    StatusCard(status: model.status)
                }
                Spacer()
                footer
            }
            .padding(20)
        }
    }

    private var header: some View {
        HStack(spacing: 10) {
            LogoMark()
            Text("Framebird")
                .font(.title3.weight(.semibold))
                .foregroundStyle(Theme.textPrimary)
            Spacer()
            Button {
                showingAbout = true
            } label: {
                Image(systemName: "info.circle")
                    .font(.title3)
                    .foregroundStyle(Theme.textSecondary)
            }
            .accessibilityLabel("About Framebird")
        }
        .sheet(isPresented: $showingAbout) { AboutView() }
    }

    private var footer: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Video goes straight to your computer over USB or your local network. Nothing is uploaded.")
            Text("Version \(AppInfo.version) · build \(AppInfo.build)")
        }
        .font(.footnote)
        .foregroundStyle(Theme.textSecondary)
    }
}

private struct StatusCard: View {
    let status: StreamController.Status

    var body: some View {
        HStack(alignment: .top, spacing: 14) {
            Circle()
                .fill(color)
                .frame(width: 10, height: 10)
                .padding(.top, 7)
            VStack(alignment: .leading, spacing: 6) {
                Text(title)
                    .font(.headline)
                    .foregroundStyle(Theme.textPrimary)
                Text(detail)
                    .font(.subheadline)
                    .foregroundStyle(Theme.textSecondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
            Spacer(minLength: 0)
        }
        .padding(18)
        .background(Theme.surface, in: RoundedRectangle(cornerRadius: 14))
        .overlay(RoundedRectangle(cornerRadius: 14).stroke(Theme.stroke))
    }

    private var title: String {
        switch status {
        case .waiting: return "Waiting for your computer"
        case let .connected(computer): return "Connected to \(computer)"
        case let .streaming(computer, _, _): return "Live on \(computer)"
        case .failed: return "Can't stream right now"
        }
    }

    private var detail: String {
        switch status {
        case .waiting:
            return "Open Framebird on your computer, then connect this iPhone with a USB cable or join the same Wi-Fi network."
        case .connected:
            return "Choose Start camera on your computer to begin."
        case let .streaming(_, mode, overUSB):
            let shape = mode.isPortrait ? ", portrait" : ""
            return "\(mode.label) · \(mode.fps) fps\(shape) over \(overUSB ? "USB" : "Wi-Fi"). Keep this app open."
        case let .failed(message):
            return message
        }
    }

    private var color: Color {
        switch status {
        case .waiting: return Theme.warning
        case .connected, .streaming: return Theme.ready
        case .failed: return Theme.error
        }
    }
}

private struct PermissionCard: View {
    let openSettings: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Camera access is off")
                .font(.headline)
                .foregroundStyle(Theme.textPrimary)
            Text("Framebird needs the camera to send video to your computer.")
                .font(.subheadline)
                .foregroundStyle(Theme.textSecondary)
            Button("Open Settings", action: openSettings)
                .buttonStyle(.borderedProminent)
                .tint(Theme.accent)
                .foregroundStyle(Theme.onAccent)
        }
        .padding(18)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(Theme.surface, in: RoundedRectangle(cornerRadius: 14))
    }
}

private struct LiveBadge: View {
    var body: some View {
        HStack(spacing: 6) {
            Circle().fill(Theme.ready).frame(width: 8, height: 8)
            Text("LIVE").font(.caption.weight(.semibold)).foregroundStyle(Theme.textPrimary)
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 6)
        .background(.black.opacity(0.55), in: Capsule())
    }
}

private struct LogoMark: View {
    var body: some View {
        RoundedRectangle(cornerRadius: 7)
            .fill(Theme.accent)
            .frame(width: 26, height: 26)
            .overlay(Circle().stroke(Theme.onAccent, lineWidth: 2).frame(width: 13, height: 13))
            .overlay(Circle().fill(Theme.onAccent).frame(width: 5, height: 5))
    }
}
