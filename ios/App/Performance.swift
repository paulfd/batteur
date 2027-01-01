import Foundation

// The engine supplies opaque ARGB colors, while the app also uses 24-bit RGB.
func rgbComponents(_ value: UInt32) -> (red: Double, green: Double, blue: Double) {
    (Double((value >> 16) & 255) / 255,
     Double((value >> 8) & 255) / 255,
     Double(value & 255) / 255)
}

struct PadLayout {
    let columns: Bool
    let gap, main, auxiliary, sidebar: CGFloat

    init(width: CGFloat, layout: StageLayout, hasBreak: Bool) {
        columns = layout.hasSidebar
        gap = columns ? 14 : 12
        if columns {
            // Keep the kit and dial stationary when Accent shares its column with Break.
            // In landscape, equal side columns leave half the stage for the dial.
            sidebar = layout == .wide ? max(244, (width - 2 * gap) / 4) : max(220, (width - gap) / 3.4)
            main = width - gap - sidebar
            auxiliary = hasBreak ? (sidebar - gap) / 2 : sidebar
        } else {
            let count: CGFloat = hasBreak ? 2 : 1
            auxiliary = (width - gap * count) / (2.4 + count)
            main = width - (gap + auxiliary) * count
            sidebar = 0
        }
    }
}

enum StageLayout {
    case compact, shortLandscape, sidebar, wide

    var hasSidebar: Bool { self == .sidebar || self == .wide }

    init(size: CGSize) {
        // A landscape iPhone can be wider than a portrait iPad.
        if size.width > size.height && size.height <= 512 {
            self = .shortLandscape
        } else if size.width >= 980 && size.width >= 1.25 * size.height {
            self = .wide
        } else if size.width >= 720 {
            self = .sidebar
        } else {
            self = .compact
        }
    }
}

// How the beat is played, from -1 to 1, and 0 by default.
struct Feel: Equatable {
    struct Control {
        let id: String
        let low, high: String
        let value: WritableKeyPath<Feel, Double>
    }

    static let controls = [
        Control(id: "busyness", low: "Simpler", high: "Busier", value: \.busyness),
        Control(id: "intensity", low: "Softer", high: "Harder", value: \.intensity),
        Control(id: "tightness", low: "Looser", high: "Tighter", value: \.tightness)
    ]
    static let snap = 0.06 // Around the middle, to find it again

    var busyness = 0.0
    var intensity = 0.0
    var tightness = 0.0
    var isDefault: Bool { self == Feel() }

    // The position goes from 0 to 1 over the slider.
    static func value(at position: Double) -> Double {
        let value = min(1, max(-1, 2 * position - 1))
        return abs(value) < snap ? 0 : value
    }

    static func description(of value: Double, _ control: Control) -> String {
        let percentage = Int((100 * abs(value)).rounded())
        return percentage == 0 ? "Default" : "\(value < 0 ? control.low : control.high), \(percentage)%"
    }
}

extension Feel {
    // What the dial shows of a slider while it moves, instead of the status. What the
    // drummer is about to do comes first. The states are the ones of the engine.
    static func hint(_ id: String, value: Double, change: Double, state: Int) -> String? {
        guard state < 3 else { return nil }
        switch id {
        case "busyness":
            // Once stopped, the dial compares with the written beat. While playing, with the last bar.
            let direction = state == 0 ? value : change
            if direction == 0 { return nil }
            return direction > 0 ? "Hollow hits will be added" : "Faint hits will drop out"
        case "tightness":
            return value < 0.2 ? "Arcs show timing variation" : nil // The written timing is at 0.2
        default:
            return nil
        }
    }
}

func beatTitle(_ name: String) -> String {
    name.replacingOccurrences(of: #"([0-9])-([0-9])$"#, with: "$1/$2", options: .regularExpression)
}

struct TapTempo {
    private var times: [TimeInterval] = []
    private var lastQuarters: Double?

    static func quartersPerTap(numerator: Int, denominator: Int) -> Double {
        denominator == 8 && numerator >= 6 && numerator.isMultiple(of: 3) ? 1.5 : 4 / Double(denominator)
    }

    mutating func record(_ time: TimeInterval, numerator: Int, denominator: Int) -> Double? {
        guard denominator > 0 else { return nil }
        let quarters = Self.quartersPerTap(numerator: numerator, denominator: denominator)
        // Allow dotted-quarter taps down to 20 BPM.
        let timeout = quarters == 1.5 ? 4.5 : 2
        if let last = times.last, quarters != lastQuarters || time - last > timeout || time <= last {
            times.removeAll()
        }
        lastQuarters = quarters
        times.append(time)
        if times.count > 5 { times.removeFirst() }
        guard times.count > 1 else { return nil }
        let bpm = 60 * Double(times.count - 1) / (time - times[0]) * quarters
        return min(300, max(20, bpm.rounded()))
    }
}

enum PedalAction: String, CaseIterable, Codable {
    case main = "Main switch", accent = "Accent switch", pause = "Break switch", tap = "Tap tempo"
    case busyness = "Simpler to busier", intensity = "Softer to harder", tightness = "Looser to tighter"

    var key: UInt8? {
        switch self {
        case .main: return 12
        case .accent: return 18
        case .pause: return 16
        case .tap, .busyness, .intensity, .tightness: return nil
        }
    }

    // The slider it moves, with a controller only.
    var slider: Feel.Control? {
        switch self {
        case .busyness: return Feel.controls[0]
        case .intensity: return Feel.controls[1]
        case .tightness: return Feel.controls[2]
        case .main, .accent, .pause, .tap: return nil
        }
    }
}

// The positions of a slider at both ends of its controller, in percent. The first can be the highest.
struct SliderRange: Codable, Equatable {
    var from = -100
    var to = 100

    func position(of value: UInt8) -> Double {
        let position = (Double(from) + Double(to - from) * Double(value) / 127) / 100
        // No value is right in the middle of 0 and 127, so the closest ones stand for it.
        return abs(position) < abs(Double(to - from)) / 127 / 100 ? 0 : position
    }
}

struct PedalInput: Codable, Equatable {
    let controller: Bool
    let number: UInt8
    let channel: UInt8?

    // The controllers from 120 are commands, such as "all notes off".
    var isCommand: Bool { controller && number >= 120 }

    func matches(_ other: PedalInput) -> Bool {
        controller == other.controller && number == other.number &&
            (channel == nil || other.channel == nil || channel == other.channel)
    }

    var description: String {
        let control = controller ? "CC \(number)" : "Note \(number)"
        return control + (channel.map { " · Ch \($0 + 1)" } ?? " · All channels")
    }
}

struct PedalMap: Codable {
    private(set) var mappings: [PedalAction: PedalInput] = [
        .main: PedalInput(controller: true, number: 64, channel: nil)
    ]
    private var ranges: [PedalAction: SliderRange]? // Missing from what older versions saved

    mutating func assign(_ action: PedalAction, input: PedalInput?) {
        if let input { mappings = mappings.filter { !$0.value.matches(input) } }
        mappings[action] = input
    }

    func range(_ action: PedalAction) -> SliderRange { ranges?[action] ?? SliderRange() }

    mutating func setRange(_ action: PedalAction, _ range: SliderRange) {
        ranges = (ranges ?? [:]).merging([action: range]) { $1 }
    }

    func action(for input: PedalInput) -> PedalAction? {
        mappings.first { $0.value.matches(input) }?.key
    }
}

struct TempoDrag {
    let start: Double
    let bpm: Double

    // Screen y increases downwards. Measure from the initial BPM, never from
    // a previous update, so returning to the starting point restores the tempo.
    init(start: Double, dx: Double, dy: Double) {
        self.start = start
        let steps = ((dx - dy) / 4).rounded()
        bpm = min(300, max(20, start + steps))
    }
}
