import Foundation
import AppKit
import CoastrCore

public struct GenerateSettings: Equatable, Sendable {
    public var shape: PlateShape = .circle
    public var widthMM: Double = 101.6
    public var heightMM: Double = 101.6
    public var cornerMM: Double = 10.16
    public var baseMM: Double = 2.54
    public var reliefMM: Double = 2.54
    public var emboss: Bool = true
    public var mirror: Bool = false
    public var invert: Bool = false
    public var threshold: Double = 0.5
    public var marginMM: Double = 2.54
    public var handle: Bool = false
    public var handleDiameterMM: Double = 30
    public var handleHeightMM: Double = 12.7
    public var nozzleMM: Double = 0.4
    public var offsetXMM: Double = 0
    public var offsetYMM: Double = 0
    public var bevelMM: Double = 0   // 0 = no round-over
    public init() {}
}

public struct PlateInfo {
    public var sizeX = 0.0, sizeY = 0.0, sizeZ = 0.0
    public var marginUsed = 0.0, reliefUsed = 0.0, handleDiameterUsed = 0.0
    public var thinArtPct = -1.0, thinGapPct = -1.0
    public var triangles = 0
    public var bevelUsed = 0.0
    public var artworkClipped = false
}

public enum EngineError: Error, LocalizedError, Equatable {
    case noArtwork, badParams, internalFailure
    public var errorDescription: String? {
        switch self {
        case .noArtwork: return "No artwork found. Try a different threshold or turn on Invert."
        case .badParams: return "These settings do not fit together. Check size, margin and heights."
        case .internalFailure: return "The model could not be built from this picture."
        }
    }
}

/// Owns a native result and frees it when released.
public final class PlateModel: @unchecked Sendable {
    let handle: OpaquePointer
    public let info: PlateInfo

    init(handle: OpaquePointer, info: PlateInfo) {
        self.handle = handle
        self.info = info
    }
    deinit { coastr_result_free(handle) }

    /// Flat (per-triangle) positions and normals, 9 floats per triangle each.
    public func flatBuffers() -> (positions: [Float], normals: [Float]) {
        let n = info.triangles * 9
        var p = [Float](repeating: 0, count: n)
        var nm = [Float](repeating: 0, count: n)
        coastr_result_flat_buffers(handle, &p, &nm)
        return (p, nm)
    }

    public func write(to url: URL, format: ExportFormat) -> Bool {
        let path = url.path
        switch format {
        case .stl: return coastr_write_stl(handle, path) == 0
        case .obj: return coastr_write_obj(handle, path) == 0
        case .threeMF: return coastr_write_3mf(handle, path) == 0
        }
    }
}

/// Picture converted to the "ink" field the engine consumes.
public struct InkImage: Sendable {
    public let width: Int
    public let height: Int
    public let ink: [Float]

    public init(width: Int, height: Int, ink: [Float]) {
        self.width = width
        self.height = height
        self.ink = ink
    }

    public init?(image: NSImage) {
        // Pixel size: use the real bitmap size when there is one, otherwise (SVG, PDF) scale the point size up.
        var w = 0, h = 0
        for rep in image.representations {
            if rep.pixelsWide > 0 && rep.pixelsHigh > 0 {
                w = max(w, rep.pixelsWide)
                h = max(h, rep.pixelsHigh)
            }
        }
        if w <= 0 || h <= 0 {
            w = Int(image.size.width.rounded())
            h = Int(image.size.height.rounded())
        }
        if w <= 0 || h <= 0 { return nil }
        let isBitmap = image.representations.contains { $0 is NSBitmapImageRep }
        let target = isBitmap ? 2400 : 2000
        if !isBitmap || max(w, h) > target {
            let s = Double(target) / Double(max(w, h))
            w = max(1, Int(Double(w) * s))
            h = max(1, Int(Double(h) * s))
        }
        var rgba = [UInt8](repeating: 0, count: w * h * 4)
        let space = CGColorSpaceCreateDeviceRGB()
        let bitmapInfo = CGImageAlphaInfo.premultipliedLast.rawValue
        let ok: Bool = rgba.withUnsafeMutableBytes { buf in
            guard let ctx = CGContext(data: buf.baseAddress, width: w, height: h, bitsPerComponent: 8,
                                      bytesPerRow: w * 4, space: space, bitmapInfo: bitmapInfo) else { return false }
            ctx.interpolationQuality = .high
            NSGraphicsContext.saveGraphicsState()
            NSGraphicsContext.current = NSGraphicsContext(cgContext: ctx, flipped: false)
            image.draw(in: NSRect(x: 0, y: 0, width: w, height: h), from: .zero, operation: .copy, fraction: 1.0)
            NSGraphicsContext.restoreGraphicsState()
            return true
        }
        if !ok { return nil }
        // Un-premultiply so colors are true; fully transparent pixels become white.
        var i = 0
        while i < rgba.count {
            let a = Int(rgba[i + 3])
            if a == 0 {
                rgba[i] = 255; rgba[i + 1] = 255; rgba[i + 2] = 255
            } else if a < 255 {
                rgba[i] = UInt8(min(255, Int(rgba[i]) * 255 / a))
                rgba[i + 1] = UInt8(min(255, Int(rgba[i + 1]) * 255 / a))
                rgba[i + 2] = UInt8(min(255, Int(rgba[i + 2]) * 255 / a))
            }
            i += 4
        }
        var ink = [Float](repeating: 0, count: w * h)
        let status = coastr_ink_from_rgba(rgba, Int32(w), Int32(h), &ink)
        if status != 0 { return nil }
        self.width = w
        self.height = h
        self.ink = ink
    }
}

public enum Engine {
    public static func generate(_ ink: InkImage, _ s: GenerateSettings, analyze: Bool) -> Result<PlateModel, EngineError> {
        var p = CoastrParams()
        coastr_default_params(&p)
        p.shape = Int32(s.shape.rawValue)
        p.width = s.widthMM
        p.height = s.heightMM
        p.corner_radius = s.cornerMM
        p.base = s.baseMM
        p.relief = s.reliefMM
        p.emboss = s.emboss ? 1 : 0
        p.mirror = s.mirror ? 1 : 0
        p.invert = s.invert ? 1 : 0
        p.threshold = s.threshold
        p.margin = s.marginMM
        p.handle = s.handle ? 1 : 0
        p.handle_diameter = s.handleDiameterMM
        p.handle_height = s.handleHeightMM
        p.nozzle = s.nozzleMM
        p.analyze = analyze ? 1 : 0
        p.offset_x = s.offsetXMM
        p.offset_y = s.offsetYMM
        p.bevel = s.bevelMM

        var result: OpaquePointer? = nil
        let status = coastr_generate(ink.ink, Int32(ink.width), Int32(ink.height), &p, &result)
        switch status {
        case 0: break
        case 1: return .failure(.noArtwork)
        case 2: return .failure(.badParams)
        default: return .failure(.internalFailure)
        }
        guard let r = result else { return .failure(.internalFailure) }
        var ci = CoastrInfo()
        coastr_result_info(r, &ci)
        var info = PlateInfo()
        info.sizeX = ci.size_x; info.sizeY = ci.size_y; info.sizeZ = ci.size_z
        info.marginUsed = ci.margin_used; info.reliefUsed = ci.relief_used
        info.handleDiameterUsed = ci.handle_diameter_used
        info.thinArtPct = ci.thin_art_pct; info.thinGapPct = ci.thin_gap_pct
        info.triangles = Int(ci.triangle_count)
        info.bevelUsed = ci.bevel_used
        info.artworkClipped = ci.artwork_clipped != 0
        return .success(PlateModel(handle: r, info: info))
    }
}
