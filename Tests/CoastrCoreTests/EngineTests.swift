import XCTest
@testable import CoastrUI

final class EngineTests: XCTestCase {
    func testUnits() {
        XCTAssertEqual(UnitSystem.inch.toMM(4.0), 101.6, accuracy: 1e-9)
        XCTAssertEqual(UnitSystem.millimeter.fromMM(10), 10, accuracy: 1e-9)
    }

    func testGeneratesPlateFromSquareArtwork() throws {
        let w = 200, h = 200
        var ink = [Float](repeating: 0, count: w * h)
        for r in 60..<140 { for c in 60..<140 { ink[r * w + c] = 1 } }
        var s = GenerateSettings()
        s.widthMM = 60
        let result = Engine.generate(InkImage(width: w, height: h, ink: ink), s, analyze: true)
        switch result {
        case .success(let m):
            XCTAssertGreaterThan(m.info.triangles, 12)
            XCTAssertEqual(m.info.sizeX, 60, accuracy: 0.05)
            XCTAssertEqual(m.info.sizeZ, 2.54 + 2.54, accuracy: 0.01)
        case .failure(let e):
            XCTFail("unexpected failure \(e)")
        }
    }

    func testBlankPictureReportsNoArtwork() {
        let ink = [Float](repeating: 0, count: 100 * 100)
        let result = Engine.generate(InkImage(width: 100, height: 100, ink: ink), GenerateSettings(), analyze: false)
        if case .failure(let e) = result { XCTAssertEqual(e, .noArtwork) } else { XCTFail("expected failure") }
    }

    func testRoundOverAndOffsetAreReported() {
        let w = 200, h = 200
        var ink = [Float](repeating: 0, count: w * h)
        for r in 90..<110 { for c in 40..<160 { ink[r * w + c] = 1 } }   // wide bar, room above and below
        var s = GenerateSettings()
        s.shape = .rectangle
        s.widthMM = 100
        s.heightMM = 100
        s.bevelMM = 1.0
        s.offsetYMM = 10
        let result = Engine.generate(InkImage(width: w, height: h, ink: ink), s, analyze: false)
        switch result {
        case .success(let m):
            XCTAssertEqual(m.info.bevelUsed, 1.0, accuracy: 1e-6)
            XCTAssertFalse(m.info.artworkClipped)
        case .failure(let e):
            XCTFail("unexpected failure \(e)")
        }
    }
}
