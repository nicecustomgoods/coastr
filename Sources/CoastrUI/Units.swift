import Foundation

public enum UnitSystem: String, CaseIterable, Identifiable {
    case inch = "IN"
    case millimeter = "MM"
    public var id: String { rawValue }
    /// millimeters per displayed unit
    public var mmPerUnit: Double { self == .inch ? 25.4 : 1.0 }
    public var decimals: Int { self == .inch ? 3 : 1 }
    public func toMM(_ v: Double) -> Double { v * mmPerUnit }
    public func fromMM(_ v: Double) -> Double { v / mmPerUnit }
}

public enum PlateShape: Int, CaseIterable, Identifiable {
    case circle = 0, square = 1, rounded = 2, rectangle = 3, hexagon = 4
    public var id: Int { rawValue }
    public var label: String {
        switch self {
        case .circle: return "Circle"
        case .square: return "Square"
        case .rounded: return "Rounded"
        case .rectangle: return "Rectangle"
        case .hexagon: return "Hexagon"
        }
    }
}

public enum ExportFormat: String, CaseIterable, Identifiable {
    case stl = "STL", threeMF = "3MF", obj = "OBJ"
    public var id: String { rawValue }
    public var fileExtension: String { self == .threeMF ? "3mf" : rawValue.lowercased() }
}
