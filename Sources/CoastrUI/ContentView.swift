import SwiftUI
import AppKit
import UniformTypeIdentifiers

public struct ContentView: View {
    @StateObject private var model = AppModel()
    @State private var dropTargeted = false

    public init() {}

    public var body: some View {
        VStack(spacing: 0) {
            if model.updater.showBanner, let v = model.updater.availableVersion {
                updateBanner(version: v)
                Divider()
            }
            HStack(spacing: 0) {
                ZStack {
                    if model.inkImage == nil {
                        emptyState
                    } else {
                        PreviewView(model: model.model, baseTopMM: model.settings.baseMM, emboss: model.emboss, shade: !model.handle)
                        if model.busy {
                            ProgressView().controlSize(.large).padding(16)
                                .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 10))
                        }
                        if let e = model.errorText {
                            Text(e).padding(12).background(.regularMaterial, in: RoundedRectangle(cornerRadius: 10)).padding()
                        }
                    }
                    if dropTargeted {
                        RoundedRectangle(cornerRadius: 12).stroke(Color.accentColor, lineWidth: 3).padding(8)
                    }
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .onDrop(of: [UTType.fileURL], isTargeted: $dropTargeted) { providers in
                    guard let p = providers.first else { return false }
                    _ = p.loadObject(ofClass: URL.self) { url, _ in
                        if let url = url { DispatchQueue.main.async { model.load(url: url) } }
                    }
                    return true
                }
                Divider()
                ScrollView {
                    inspector.padding(16)
                }
                .frame(width: 330)
            }
        }
        .focusedSceneObject(model)
        .alert("Export", isPresented: Binding(get: { model.exportMessage != nil }, set: { if !$0 { model.exportMessage = nil } })) {
            Button("OK") { model.exportMessage = nil }
        } message: { Text(model.exportMessage ?? "") }
        .alert("Updates", isPresented: Binding(get: { model.updateCheckMessage != nil }, set: { if !$0 { model.updateCheckMessage = nil } })) {
            if let v = model.updater.availableVersion {
                Button("Download") { model.updater.openDownloadPage() }
                Button("Dismiss") { model.updateCheckMessage = nil }
            } else {
                Button("OK") { model.updateCheckMessage = nil }
            }
        } message: { Text(model.updateCheckMessage ?? "") }
    }

    private func updateBanner(version: AppVersion) -> some View {
        HStack(spacing: 10) {
            Text("Coastr \(version.description) is available.")
                .font(.callout)
            Button("Download") { model.updater.openDownloadPage() }
                .buttonStyle(.borderedProminent)
                .controlSize(.small)
            Button("Skip this version") { model.updater.skipVersion() }
                .buttonStyle(.borderless)
                .controlSize(.small)
                .foregroundStyle(.secondary)
            Spacer()
            Button {
                model.updater.dismissBanner()
            } label: {
                Image(systemName: "xmark")
                    .font(.caption)
            }
            .buttonStyle(.borderless)
            .foregroundStyle(.secondary)
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 7)
        .background(Color(nsColor: .controlBackgroundColor))
    }

    private var emptyState: some View {
        VStack(spacing: 14) {
            Image(systemName: "photo.badge.plus").font(.system(size: 54)).foregroundStyle(.secondary)
            Text("Drop a picture here").font(.title2)
            Text("Dark artwork on a light background works best.\nTransparent PNGs work too.")
                .multilineTextAlignment(.center).foregroundStyle(.secondary)
            Button("Choose Picture...") { model.chooseFile() }.controlSize(.large)
            if let e = model.loadError { Text(e).foregroundStyle(.red) }
        }
    }

    private var step: Double { model.units == .inch ? 0.005 : 0.1 }

    private func field(_ title: String, _ value: Binding<Double>, range: ClosedRange<Double> = 0.001...1000) -> some View {
        HStack {
            Text(title)
            Spacer()
            TextField("", value: value, format: .number.precision(.fractionLength(0...3)))
                .textFieldStyle(.roundedBorder).frame(width: 70).multilineTextAlignment(.trailing)
            Stepper("", value: value, in: range, step: step).labelsHidden()
            Text(model.units.rawValue.lowercased()).foregroundStyle(.secondary).frame(width: 24, alignment: .leading)
        }
    }

    private func nudgeButton(_ symbol: String, dx: Double, dy: Double) -> some View {
        Button { model.nudge(dx: dx, dy: dy) } label: { Image(systemName: symbol).frame(width: 22, height: 18) }
            .disabled(model.inkImage == nil)
    }

    private var inspector: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack {
                Text("Coastr").font(.title2).bold()
                Spacer()
                Picker("", selection: $model.units) {
                    ForEach(UnitSystem.allCases) { Text($0.rawValue).tag($0) }
                }.pickerStyle(.segmented).frame(width: 90).labelsHidden()
            }
            HStack {
                Button(model.inkImage == nil ? "Choose Picture..." : "Change Picture...") { model.chooseFile() }
                Spacer()
                Button("Open...") { model.openProjectPanel() }.keyboardShortcut("o")
                Button("Save...") { model.saveProject() }.keyboardShortcut("s").disabled(model.inkImage == nil)
            }
            if let e = model.loadError { Text(e).font(.caption).foregroundStyle(.red) }

            GroupBox("Plate") {
                VStack(alignment: .leading, spacing: 8) {
                    Picker("Shape", selection: $model.shape) {
                        ForEach(PlateShape.allCases) { Text($0.label).tag($0) }
                    }
                    Menu("Size presets") {
                        ForEach(model.presets) { p in Button(p.name) { model.applyPreset(p) } }
                    }
                    field(model.shape == .circle ? "Diameter" : "Width", $model.width)
                    if model.shape == .rectangle { field("Height", $model.height) }
                    if model.shape == .rounded { field("Corner radius", $model.corner) }
                    field("Base thickness", $model.base)
                    field("Edge margin", $model.margin)
                    Toggle("Round over edge", isOn: $model.roundOver)
                    if model.roundOver { field("Round-over radius", $model.bevel) }
                }.padding(.top, 4)
            }

            GroupBox("Artwork") {
                VStack(alignment: .leading, spacing: 8) {
                    Picker("Style", selection: $model.emboss) {
                        Text("Emboss (raised)").tag(true)
                        Text("Deboss (cut in)").tag(false)
                    }.pickerStyle(.segmented)
                    field(model.emboss ? "Raised height" : "Cut depth", $model.relief)
                    Toggle("Mirror image", isOn: $model.mirror)
                    Toggle("Invert dark and light", isOn: $model.invert)
                    VStack(alignment: .leading) {
                        HStack {
                            Text("Threshold")
                            Spacer()
                            Text(String(format: "%.2f", model.threshold)).foregroundStyle(.secondary)
                        }
                        Slider(value: $model.threshold, in: 0.05...0.95)
                        Text("Decides which shades count as artwork. Raise it to keep only the darkest parts, lower it to include lighter grays.")
                            .font(.caption).foregroundStyle(.secondary)
                    }
                }.padding(.top, 4)
            }

            GroupBox("Artwork position") {
                VStack(spacing: 6) {
                    HStack {
                        Spacer()
                        nudgeButton("arrow.up", dx: 0, dy: 1)
                        Spacer()
                    }
                    HStack {
                        nudgeButton("arrow.left", dx: -1, dy: 0)
                        Button("Center") { model.centerArtwork() }
                        nudgeButton("arrow.right", dx: 1, dy: 0)
                    }
                    HStack {
                        Spacer()
                        nudgeButton("arrow.down", dx: 0, dy: -1)
                        Spacer()
                    }
                    field("Step per click", $model.nudgeStep)
                }.padding(.top, 4)
            }

            GroupBox("Stamp handle") {
                VStack(alignment: .leading, spacing: 8) {
                    Toggle("Add handle", isOn: $model.handle)
                    if model.handle {
                        field("Handle diameter", $model.handleDiameter)
                        field("Handle height", $model.handleHeight)
                        Text("The model is flipped for printing: artwork on the bed, handle pointing up.")
                            .font(.caption).foregroundStyle(.secondary)
                    }
                }.padding(.top, 4)
            }

            GroupBox("Printer") {
                HStack {
                    Text("Nozzle")
                    Spacer()
                    Picker("", selection: $model.nozzle) {
                        Text("0.2 mm").tag(0.2)
                        Text("0.4 mm").tag(0.4)
                        Text("0.6 mm").tag(0.6)
                        Text("0.8 mm").tag(0.8)
                    }.labelsHidden().frame(width: 100)
                }.padding(.top, 4)
            }

            if let m = model.model {
                let i = m.info
                let u = model.units
                Text("Finished size: \(u.fromMM(i.sizeX), specifier: "%.2f") x \(u.fromMM(i.sizeY), specifier: "%.2f") x \(u.fromMM(i.sizeZ), specifier: "%.2f") \(u.rawValue.lowercased())")
                    .font(.caption).foregroundStyle(.secondary)
            }
            ForEach(model.warnings, id: \.self) { w in
                Label(w, systemImage: "exclamationmark.triangle.fill").font(.callout).foregroundStyle(.orange)
            }

            HStack {
                ForEach(ExportFormat.allCases) { f in
                    Button("Export \(f.rawValue)") { model.export(f) }
                        .disabled(model.model == nil)
                }
            }
        }
    }
}
