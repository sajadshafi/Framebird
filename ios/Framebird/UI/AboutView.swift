import SwiftUI

/// Which Framebird this is: version, build, commit and the features the desktop can use.
/// Lets testers confirm a sideloaded build replaced the previous one.
struct AboutView: View {
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            ZStack {
                Theme.background.ignoresSafeArea()
                VStack(alignment: .leading, spacing: 0) {
                    row("Version", AppInfo.version)
                    row("Build", AppInfo.build)
                    row("Commit", AppInfo.commit)
                    row("Branch", AppInfo.branch)
                    row("Protocol", "v\(Wire.version)")
                    row("Camera settings", "Supported")
                    row("Resolutions", "Up to 4K, 60 fps")
                    row("iPhone", DeviceMonitor.modelIdentifier)
                    Text("The computer shows this version under ⋯ → About Framebird once connected.")
                        .font(.footnote)
                        .foregroundStyle(Theme.textSecondary)
                        .padding(.top, 16)
                    Spacer()
                }
                .padding(20)
            }
            .navigationTitle("About Framebird")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
    }

    private func row(_ label: String, _ value: String) -> some View {
        HStack {
            Text(label).foregroundStyle(Theme.textSecondary)
            Spacer()
            Text(value)
                .foregroundStyle(Theme.textPrimary)
                .textSelection(.enabled)
        }
        .font(.subheadline)
        .padding(.vertical, 10)
        .overlay(alignment: .bottom) { Rectangle().fill(Theme.stroke).frame(height: 1) }
    }
}
