import Foundation

/// The app's version and the build it came from. CI stamps the build number, commit and branch
/// into Info.plist (see .github/workflows/ios.yml); local builds say "local".
enum AppInfo {
    static var version: String { value("CFBundleShortVersionString") }
    static var build: String { value("CFBundleVersion") }
    static var commit: String { value("FramebirdCommit") }
    static var branch: String { value("FramebirdBranch") }

    /// Sent to the desktop and shown in About, e.g. "0.1.0 (build 42, 1a2b3c4)".
    static var summary: String { "\(version) (build \(build), \(commit))" }

    private static func value(_ key: String) -> String {
        let text = Bundle.main.object(forInfoDictionaryKey: key) as? String ?? ""
        return text.isEmpty ? "unknown" : text
    }
}
