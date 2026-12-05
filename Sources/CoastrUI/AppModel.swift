import SwiftUI
import AppKit
import UniformTypeIdentifiers

/// Everything stored in a .coastr project file: the picture itself plus every setting.
struct ProjectFile: Codable {
    var version: Int = 1
    var name: String
    var image: Data
    var units: String
    var shape: Int
    var width: Double
    var height: Double
    var corner: Double
    var base: Double
    var relief: Double
    var margin: Double
    var handleDiameter: Double
    var handleHeight: Double
    var nozzle: Double
    var threshold: Double
    var emboss: Bool
    var mirror: Bool
    var invert: Bool
    var handle: Bool
    var offsetX: Double
    var offsetY: Double
    var nudgeStep: Double
    var roundOver: Bool
    var bevel: Double
}

/// Settings remembered between launches. Picture-specific values (threshold, invert, artwork position) are left out.
struct SavedSettings: Codable {
    var units: String
    var shape: Int
    var width: Double
    var height: Double
    var corner: Double
    var base: Double
    var relief: Double
    var margin: Double
    var handleDiameter: Double
    var handleHeight: Double
    var nozzle: Double
    var emboss: Bool
    var mirror: Bool
    var handle: Bool
    var nudgeStep: Double
    var roundOver: Bool
    var bevel: Double
}

@MainActor
public final class AppModel: ObservableObject {
    private static let savedKey = "coastr.lastSettings.v1"

    // Update checker
    public let updater = UpdateChecker()
    @Published public var updateCheckMessage: String? = nil

    public func checkForUpdatesManual() {
        Task {
            let msg = await updater.checkManual()
            updateCheckMessage = msg
        }
    }

    // Picture
    @Published public var inkImage: InkImage?
    @Published public var fileName: String = ""
    @Published public var loadError: String?
    private var sourceData: Data?       // original file bytes, kept for saving a project
    private var sourceImage: NSImage?

    // User-facing settings, kept in the displayed unit
    @Published public var units: UnitSystem = .inch { didSet { if oldValue != units { unitsChanged(from: oldValue) } } }
    @Published public var shape: PlateShape = .circle { didSet { schedule() } }
    @Published public var width: Double = 4.0 { didSet { schedule() } }
    @Published public var height: Double = 4.0 { didSet { schedule() } }
    @Published public var corner: Double = 0.4 { didSet { schedule() } }
    @Published public var base: Double = 0.1 { didSet { schedule() } }
    @Published public var relief: Double = 0.1 { didSet { schedule() } }
    @Published public var margin: Double = 0.1 { didSet { schedule() } }
    @Published public var handleDiameter: Double = 1.2 { didSet { schedule() } }
    @Published public var handleHeight: Double = 0.5 { didSet { schedule() } }
    @Published public var nozzle: Double = 0.4 { didSet { schedule() } }   // always mm
    @Published public var emboss = true { didSet { schedule() } }
    @Published public var mirror = false { didSet { schedule() } }
    @Published public var invert = false { didSet { schedule() } }
    @Published public var threshold: Double = 0.5 { didSet { schedule() } }
    @Published public var handle = false { didSet { schedule() } }
    @Published public var offsetX: Double = 0 { didSet { schedule() } }
    @Published public var offsetY: Double = 0 { didSet { schedule() } }
    @Published public var nudgeStep: Double = 0.02 { didSet { rememberSettings() } }    // display unit
    @Published public var roundOver = false { didSet { schedule() } }
    @Published public var bevel: Double = 0.05 { didSet { schedule() } }

    // Output
    @Published public var model: PlateModel?
    @Published public var busy = false
    @Published public var errorText: String?
    @Published public var exportMessage: String?

    private var task: Task<Void, Never>?
    private var generation = 0
    private var suppressDepth = 0

    public init() {
        // Assignments inside init do not trigger the property observers, so values load without conversion.
        Task { await updater.check() }
        guard let data = UserDefaults.standard.data(forKey: AppModel.savedKey),
              let v = try? JSONDecoder().decode(SavedSettings.self, from: data) else { return }
        units = UnitSystem(rawValue: v.units) ?? .inch
        shape = PlateShape(rawValue: v.shape) ?? .circle
        width = v.width; height = v.height; corner = v.corner
        base = v.base; relief = v.relief; margin = v.margin
        handleDiameter = v.handleDiameter; handleHeight = v.handleHeight
        nozzle = v.nozzle; emboss = v.emboss; mirror = v.mirror; handle = v.handle
        nudgeStep = v.nudgeStep; roundOver = v.roundOver; bevel = v.bevel
    }

    private func rememberSettings() {
        let v = SavedSettings(units: units.rawValue, shape: shape.rawValue, width: width, height: height,
                              corner: corner, base: base, relief: relief, margin: margin,
                              handleDiameter: handleDiameter, handleHeight: handleHeight, nozzle: nozzle,
                              emboss: emboss, mirror: mirror, handle: handle, nudgeStep: nudgeStep,
                              roundOver: roundOver, bevel: bevel)
        if let data = try? JSONEncoder().encode(v) { UserDefaults.standard.set(data, forKey: AppModel.savedKey) }
    }

    public var settings: GenerateSettings {
        var s = GenerateSettings()
        s.shape = shape
        s.widthMM = units.toMM(width)
        s.heightMM = units.toMM(height)
        s.cornerMM = units.toMM(corner)
        s.baseMM = units.toMM(base)
        s.reliefMM = units.toMM(relief)
        s.emboss = emboss
        s.mirror = mirror
        s.invert = invert
        s.threshold = threshold
        s.marginMM = units.toMM(margin)
        s.handle = handle
        s.handleDiameterMM = units.toMM(handleDiameter)
        s.handleHeightMM = units.toMM(handleHeight)
        s.nozzleMM = nozzle
        s.offsetXMM = units.toMM(offsetX)
        s.offsetYMM = units.toMM(offsetY)
        s.bevelMM = roundOver ? units.toMM(bevel) : 0
        return s
    }

    private var tidyStep: Double { units == .inch ? 0.005 : 0.1 }

    private func unitsChanged(from old: UnitSystem) {
        // Convert every length so the physical size stays the same, then tidy the rounding.
        suppressDepth += 1
        let step = tidyStep
        let f = { (v: Double) -> Double in
            let n = self.units.fromMM(old.toMM(v))
            return (n / step).rounded() * step
        }
        width = f(width); height = f(height); corner = f(corner)
        base = f(base); relief = f(relief); margin = f(margin)
        handleDiameter = f(handleDiameter); handleHeight = f(handleHeight)
        offsetX = f(offsetX); offsetY = f(offsetY)
        bevel = f(bevel); nudgeStep = f(nudgeStep)
        suppressDepth -= 1
        schedule()
    }

    // Presets in the current unit
    public struct SizePreset: Identifiable { public let id = UUID(); public let name: String; public let mm: Double }
    public let presets: [SizePreset] = [
        SizePreset(name: "4 in coaster", mm: 101.6),
        SizePreset(name: "3.5 in coaster", mm: 88.9),
        SizePreset(name: "3 in", mm: 76.2),
        SizePreset(name: "2 in", mm: 50.8),
        SizePreset(name: "1.5 in patch", mm: 38.1),
        SizePreset(name: "1 in stamp", mm: 25.4)
    ]
    public func applyPreset(_ p: SizePreset) {
        suppressDepth += 1
        width = (units.fromMM(p.mm) / tidyStep).rounded() * tidyStep
        height = width
        suppressDepth -= 1
        schedule()
    }

    // MARK: Artwork position
    public func nudge(dx: Double, dy: Double) {
        offsetX = ((offsetX + dx * nudgeStep) * 10000).rounded() / 10000
        offsetY = ((offsetY + dy * nudgeStep) * 10000).rounded() / 10000
    }
    public func centerArtwork() {
        suppressDepth += 1
        offsetX = 0
        offsetY = 0
        suppressDepth -= 1
        schedule()
    }

    // MARK: Loading pictures and projects
    public func load(url: URL) {
        loadError = nil
        let didAccess = url.startAccessingSecurityScopedResource()
        defer { if didAccess { url.stopAccessingSecurityScopedResource() } }
        if url.pathExtension.lowercased() == "coastr" {
            openProject(url: url)
            return
        }
        let data = try? Data(contentsOf: url)
        var image: NSImage? = nil
        if let d = data { image = NSImage(data: d) }
        var keepData = data
        if image == nil {
            image = NSImage(contentsOf: url)   // some picture types only open from a file
            keepData = nil
        }
        guard let img = image else {
            loadError = "Could not open that file. Try PNG, JPG, HEIC or SVG."
            return
        }
        guard setPicture(img, data: keepData) else { return }
        fileName = url.deletingPathExtension().lastPathComponent
        centerArtwork()
        schedule(immediate: true)
    }

    private func setPicture(_ img: NSImage, data: Data?) -> Bool {
        guard let ink = InkImage(image: img) else {
            loadError = "Could not read pixels from that picture."
            return false
        }
        inkImage = ink
        sourceImage = img
        sourceData = data
        return true
    }

    public func chooseFile() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.png, .jpeg, .heic, .tiff, .bmp, .gif, .svg, .image]
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = false
        panel.message = "Choose a picture. Dark artwork on a light background works best."
        if panel.runModal() == .OK, let url = panel.url { load(url: url) }
    }

    // MARK: Project files (.coastr)
    private static var projectType: UTType { UTType(filenameExtension: "coastr") ?? .json }

    private func pngData(from image: NSImage) -> Data? {
        guard let tiff = image.tiffRepresentation, let rep = NSBitmapImageRep(data: tiff) else { return nil }
        return rep.representation(using: .png, properties: [:])
    }

    public func saveProject() {
        guard inkImage != nil else {
            exportMessage = "Choose a picture first."
            return
        }
        var imageBytes = sourceData
        if imageBytes == nil, let img = sourceImage { imageBytes = pngData(from: img) }
        guard let bytes = imageBytes else {
            exportMessage = "Could not store this picture in a project file."
            return
        }
        let panel = NSSavePanel()
        panel.allowedContentTypes = [AppModel.projectType]
        panel.nameFieldStringValue = (fileName.isEmpty ? "Coastr" : fileName) + ".coastr"
        panel.canCreateDirectories = true
        guard panel.runModal() == .OK, let url = panel.url else { return }
        let pf = ProjectFile(name: fileName, image: bytes, units: units.rawValue, shape: shape.rawValue,
                             width: width, height: height, corner: corner, base: base, relief: relief,
                             margin: margin, handleDiameter: handleDiameter, handleHeight: handleHeight,
                             nozzle: nozzle, threshold: threshold, emboss: emboss, mirror: mirror,
                             invert: invert, handle: handle, offsetX: offsetX, offsetY: offsetY,
                             nudgeStep: nudgeStep, roundOver: roundOver, bevel: bevel)
        do {
            let enc = JSONEncoder()
            enc.outputFormatting = [.prettyPrinted, .sortedKeys]
            try enc.encode(pf).write(to: url, options: .atomic)
            exportMessage = "Saved \(url.lastPathComponent)"
        } catch {
            exportMessage = "Could not save the project: \(error.localizedDescription)"
        }
    }

    public func openProjectPanel() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [AppModel.projectType]
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = false
        if panel.runModal() == .OK, let url = panel.url { load(url: url) }
    }

    private func openProject(url: URL) {
        do {
            let data = try Data(contentsOf: url)
            let pf = try JSONDecoder().decode(ProjectFile.self, from: data)
            guard let img = NSImage(data: pf.image), let ink = InkImage(image: img) else {
                loadError = "The picture inside this project could not be read."
                return
            }
            suppressDepth += 1
            units = UnitSystem(rawValue: pf.units) ?? .inch
            shape = PlateShape(rawValue: pf.shape) ?? .circle
            width = pf.width; height = pf.height; corner = pf.corner
            base = pf.base; relief = pf.relief; margin = pf.margin
            handleDiameter = pf.handleDiameter; handleHeight = pf.handleHeight
            nozzle = pf.nozzle; threshold = pf.threshold
            emboss = pf.emboss; mirror = pf.mirror; invert = pf.invert; handle = pf.handle
            offsetX = pf.offsetX; offsetY = pf.offsetY; nudgeStep = pf.nudgeStep
            roundOver = pf.roundOver; bevel = pf.bevel
            suppressDepth -= 1
            inkImage = ink
            sourceImage = img
            sourceData = pf.image
            fileName = pf.name
            schedule(immediate: true)
        } catch {
            loadError = "Could not open that project: \(error.localizedDescription)"
        }
    }

    // MARK: Generation
    public func schedule(immediate: Bool = false) {
        if suppressDepth > 0 { return }
        rememberSettings()
        guard let ink = inkImage else { return }
        task?.cancel()
        generation += 1
        let gen = generation
        let s = settings
        busy = true
        task = Task { [weak self] in
            if !immediate { try? await Task.sleep(nanoseconds: 250_000_000) }
            if Task.isCancelled { return }
            let result = await Task.detached(priority: .userInitiated) { Engine.generate(ink, s, analyze: true) }.value
            if Task.isCancelled { return }
            guard let self = self, gen == self.generation else { return }
            self.busy = false
            switch result {
            case .success(let m):
                self.model = m
                self.errorText = nil
            case .failure(let e):
                self.model = nil
                self.errorText = e.errorDescription
            }
        }
    }

    // MARK: Warnings
    public var warnings: [String] {
        var w: [String] = []
        guard let m = model else { return w }
        let s = settings
        let fmt = { (mm: Double) -> String in
            self.units == .inch ? String(format: "%.3f in", mm / 25.4) : String(format: "%.2f mm", mm)
        }
        if m.info.marginUsed > s.marginMM + 0.001 {
            w.append("Margin raised to \(fmt(m.info.marginUsed)) so the artwork stays off the plate edge.")
        }
        if !s.emboss && m.info.reliefUsed < s.reliefMM - 0.001 {
            w.append("Cut depth limited to \(fmt(m.info.reliefUsed)) to leave a solid floor under the pockets.")
        }
        if s.handle && m.info.handleDiameterUsed < s.handleDiameterMM - 0.01 {
            w.append("Handle narrowed to \(fmt(m.info.handleDiameterUsed)) to fit the plate.")
        }
        if s.bevelMM > 0 {
            if m.info.bevelUsed < 0.05 {
                w.append("Round-over is off: there is not enough margin or thickness for it. Raise the edge margin or base thickness.")
            } else if m.info.bevelUsed < s.bevelMM - 0.001 {
                w.append("Round-over limited to \(fmt(m.info.bevelUsed)) so it stays clear of the artwork and leaves a straight wall.")
            }
        }
        if m.info.artworkClipped {
            w.append("Part of the artwork is past the edge margin and is cut off. Move it back toward the center or lower the edge margin.")
        }
        if m.info.thinArtPct >= 5 {
            w.append(String(format: "About %.0f%% of the artwork is narrower than your %.2f mm nozzle and may not print cleanly.", m.info.thinArtPct, nozzle))
        }
        if m.info.thinGapPct >= 5 {
            w.append(String(format: "About %.0f%% of the gaps are narrower than your %.2f mm nozzle and may fill in.", m.info.thinGapPct, nozzle))
        }
        if s.baseMM < 0.8 {
            w.append("A base under 0.8 mm is fragile and may warp.")
        }
        if s.emboss && s.reliefMM < 0.2 {
            w.append("Raised height under 0.2 mm is only one or two layers. It may look faint.")
        }
        return w
    }

    // MARK: Export
    public func export(_ format: ExportFormat) {
        guard let m = model else { return }
        let panel = NSSavePanel()
        panel.nameFieldStringValue = (fileName.isEmpty ? "Coastr" : fileName) + "." + format.fileExtension
        panel.canCreateDirectories = true
        if panel.runModal() == .OK, let url = panel.url {
            if m.write(to: url, format: format) {
                exportMessage = "Saved \(url.lastPathComponent)"
            } else {
                exportMessage = "Could not save the file."
            }
        }
    }
}
