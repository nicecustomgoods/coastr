import XCTest
@testable import CoastrUI

// MARK: - AppVersion tests

final class AppVersionTests: XCTestCase {

    func testVersionEqual() {
        XCTAssertEqual(AppVersion("1.0.0"), AppVersion("1.0.0"))
    }

    func testVersionNewerPatch() {
        XCTAssertTrue(AppVersion("1.0.1")! > AppVersion("1.0.0")!)
    }

    func testVersionNewerMinorNumerically() {
        // 1.10.0 must beat 1.9.0 (numeric, not lexicographic)
        XCTAssertTrue(AppVersion("1.10.0")! > AppVersion("1.9.0")!)
    }

    func testVersionNewerMajor() {
        XCTAssertTrue(AppVersion("2.0.0")! > AppVersion("1.9.9")!)
    }

    func testVersionOlder() {
        XCTAssertTrue(AppVersion("1.0.0")! < AppVersion("1.0.1")!)
    }

    func testVersionVPrefix() {
        XCTAssertEqual(AppVersion("v1.2.3"), AppVersion("1.2.3"))
    }

    func testVersionDifferentLengthsEqual() {
        // 1.2 and 1.2.0 are the same
        XCTAssertEqual(AppVersion("1.2"), AppVersion("1.2.0"))
    }

    func testVersionDifferentLengthsNewer() {
        // 1.2.1 is newer than 1.2
        XCTAssertTrue(AppVersion("1.2.1")! > AppVersion("1.2")!)
    }

    func testGarbageInputIsNil() {
        XCTAssertNil(AppVersion(""))
        XCTAssertNil(AppVersion("abc"))
        XCTAssertNil(AppVersion("v"))
        XCTAssertNil(AppVersion("1.a.0"))
    }

    func testDescriptionRoundtrips() {
        XCTAssertEqual(AppVersion("1.2.3")?.description, "1.2.3")
        XCTAssertEqual(AppVersion("v2.0")?.description, "2.0")
    }
}

// MARK: - UpdateChecker tests

@MainActor
final class UpdateCheckerTests: XCTestCase {

    private func fetcher(tagName: String) -> UpdateChecker.Fetcher {
        return { _ in
            let json: [String: Any] = ["tag_name": tagName, "name": "Release \(tagName)"]
            return try JSONSerialization.data(withJSONObject: json)
        }
    }

    private func brokenFetcher() -> UpdateChecker.Fetcher {
        return { _ in throw URLError(.notConnectedToInternet) }
    }

    private func badBodyFetcher() -> UpdateChecker.Fetcher {
        return { _ in Data("not json".utf8) }
    }

    func testFindsNewerVersion() async {
        let checker = UpdateChecker(fetcher: fetcher(tagName: "v1.1.0"))
        await checker.check(currentVersionOverride: "1.0")
        XCTAssertEqual(checker.availableVersion?.description, "1.1.0")
        XCTAssertTrue(checker.showBanner)
    }

    func testSameVersionShowsNoBanner() async {
        let checker = UpdateChecker(fetcher: fetcher(tagName: "v1.0"))
        await checker.check(currentVersionOverride: "1.0")
        XCTAssertNil(checker.availableVersion)
        XCTAssertFalse(checker.showBanner)
    }

    func testOlderReleaseShowsNoBanner() async {
        let checker = UpdateChecker(fetcher: fetcher(tagName: "v0.9.9"))
        await checker.check(currentVersionOverride: "1.0")
        XCTAssertNil(checker.availableVersion)
        XCTAssertFalse(checker.showBanner)
    }

    func testNetworkFailureIsSilent() async {
        let checker = UpdateChecker(fetcher: brokenFetcher())
        await checker.check(currentVersionOverride: "1.0")
        XCTAssertNil(checker.availableVersion)
        XCTAssertFalse(checker.showBanner)
    }

    func testBadBodyIsSilent() async {
        let checker = UpdateChecker(fetcher: badBodyFetcher())
        await checker.check(currentVersionOverride: "1.0")
        XCTAssertNil(checker.availableVersion)
    }

    func testMissingCurrentVersionSkipsCheck() async {
        // No currentVersionOverride and no Info.plist in test bundle -> check() should return quietly
        let checker = UpdateChecker(fetcher: fetcher(tagName: "v9.9.9"))
        await checker.check()   // reads Info.plist, which is empty in tests
        // Result depends on test environment; just confirm no crash and no banner from garbage
        XCTAssertFalse(checker.showBanner)
    }
}
