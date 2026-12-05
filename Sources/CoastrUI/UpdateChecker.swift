import Foundation
import AppKit

// MARK: - AppVersion

/// A parsed semantic version that supports numeric comparison by dot-separated parts.
/// A leading "v" is stripped before parsing. Returns nil for unparseable strings.
public struct AppVersion: Comparable, Equatable, CustomStringConvertible {
    public let parts: [Int]

    public init?(_ raw: String) {
        let stripped = raw.hasPrefix("v") ? String(raw.dropFirst()) : raw
        let strings = stripped.split(separator: ".")
        guard !strings.isEmpty else { return nil }
        var parsed: [Int] = []
        for s in strings {
            guard let n = Int(s) else { return nil }
            parsed.append(n)
        }
        parts = parsed
    }

    public static func == (lhs: AppVersion, rhs: AppVersion) -> Bool {
        !(lhs < rhs) && !(rhs < lhs)
    }

    public static func < (lhs: AppVersion, rhs: AppVersion) -> Bool {
        let len = max(lhs.parts.count, rhs.parts.count)
        for i in 0..<len {
            let l = i < lhs.parts.count ? lhs.parts[i] : 0
            let r = i < rhs.parts.count ? rhs.parts[i] : 0
            if l != r { return l < r }
        }
        return false
    }

    public var description: String { parts.map(String.init).joined(separator: ".") }
}

// MARK: - UpdateChecker

/// Checks the GitHub releases API for a newer version and surfaces the result to the UI.
@MainActor
public final class UpdateChecker: ObservableObject {

    /// Owner/repo on GitHub where releases are tagged.
    static let githubRepo = "nicecustomgoods/coastr"

    /// Page opened when the user clicks Download.
    static let downloadPage = "https://nicecustomgoods.com/coastr"

    /// Non-nil when a newer release was found. Drives the banner.
    @Published public var availableVersion: AppVersion? = nil

    /// Set to true when the user dismisses the banner for this launch.
    @Published public var dismissed = false

    /// True when the banner should be shown.
    public var showBanner: Bool {
        guard let v = availableVersion, !dismissed else { return false }
        return v != skippedVersion
    }

    private var skippedVersion: AppVersion? {
        get { UserDefaults.standard.string(forKey: "coastr.skippedVersion").flatMap(AppVersion.init) }
        set { UserDefaults.standard.set(newValue?.description, forKey: "coastr.skippedVersion") }
    }

    // MARK: Banner actions

    public func dismissBanner() { dismissed = true }

    public func skipVersion() {
        skippedVersion = availableVersion
        dismissed = true
    }

    public func openDownloadPage() {
        guard let url = URL(string: Self.downloadPage) else { return }
        NSWorkspace.shared.open(url)
    }

    // MARK: Networking

    public typealias Fetcher = (URL) async throws -> Data

    private let fetcher: Fetcher

    public init(fetcher: @escaping Fetcher = UpdateChecker.defaultFetch) {
        self.fetcher = fetcher
    }

    public static func defaultFetch(_ url: URL) async throws -> Data {
        var req = URLRequest(url: url, timeoutInterval: 5)
        req.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        req.setValue("2022-11-28", forHTTPHeaderField: "X-GitHub-Api-Version")
        let (data, _) = try await URLSession.shared.data(for: req)
        return data
    }

    /// Passive check run at launch. Reads version from Info.plist.
    /// Pass currentVersionOverride in tests to skip the Info.plist lookup.
    /// Does nothing silently on any failure.
    public func check(currentVersionOverride: String? = nil) async {
        let vStr: String
        if let ov = currentVersionOverride {
            vStr = ov
        } else {
            guard let cv = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String else { return }
            vStr = cv
        }
        guard let current = AppVersion(vStr) else { return }
        await runCheck(current: current)
    }

    /// Manual check triggered from the app menu. Reads version from Info.plist.
    /// Returns a short feedback string suitable for an alert.
    public func checkManual() async -> String {
        guard let vStr = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String,
              let current = AppVersion(vStr) else {
            return "You have the latest version."
        }
        await runCheck(current: current)
        if let v = availableVersion {
            return "Coastr \(v.description) is available."
        }
        return "You have the latest version."
    }

    private func runCheck(current: AppVersion) async {
        guard let url = URL(string: "https://api.github.com/repos/\(Self.githubRepo)/releases/latest") else { return }
        do {
            let data = try await fetcher(url)
            guard let json = try JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let tag = json["tag_name"] as? String,
                  let latest = AppVersion(tag) else { return }
            if latest > current {
                availableVersion = latest
                dismissed = false
            }
        } catch {
            // Fail silently: offline, timeout, bad response, rate limit, etc.
        }
    }
}
