import Foundation

@main
struct PerformanceTests {
    static func main() throws {
        // The kit lives in Audio & MIDI whenever the beat sidebar is absent.
        precondition(StageLayout(size: CGSize(width: 375, height: 812)) == .compact)
        precondition(StageLayout(size: CGSize(width: 812, height: 375)) == .shortLandscape)
        precondition(StageLayout(size: CGSize(width: 932, height: 430)) == .shortLandscape)
        precondition(StageLayout(size: CGSize(width: 810, height: 1080)) == .sidebar)
        precondition(StageLayout(size: CGSize(width: 834, height: 1194)) == .sidebar)
        precondition(StageLayout(size: CGSize(width: 900, height: 700)) == .sidebar)
        precondition(StageLayout(size: CGSize(width: 600, height: 1024)) == .compact)

        // Check the colors after unpacking the engine's ARGB values for SwiftUI.
        precondition(rgbComponents(0xfff2c14e) == rgbComponents(0xf2c14e))
        precondition(rgbComponents(0xff6fc3b2) == (111.0 / 255, 195.0 / 255, 178.0 / 255))
        precondition(rgbComponents(0xffc9d6e2) == rgbComponents(0xc9d6e2))

        for width: CGFloat in [720, 768, 810, 834, 1024, 1194] {
            let available = width - 48
            let pads = PadLayout(width: available, layout: .sidebar, hasBreak: false)
            let split = PadLayout(width: available, layout: .sidebar, hasBreak: true)
            precondition(pads.sidebar >= 220 && pads.auxiliary == pads.sidebar)
            precondition(abs(pads.main + pads.gap + pads.sidebar - available) < 0.001)
            precondition(split.main == pads.main && split.sidebar == pads.sidebar)
            precondition(abs(2 * split.auxiliary + split.gap - split.sidebar) < 0.001)
        }

        // Landscape iPads put the dial between equally wide controls and library.
        for size in [CGSize(width: 1024, height: 768), CGSize(width: 1080, height: 810),
                     CGSize(width: 1194, height: 834), CGSize(width: 1366, height: 1024)] {
            let layout = StageLayout(size: size)
            precondition(layout == .wide && layout.hasSidebar)
            let width = size.width - 48
            let pads = PadLayout(width: width, layout: layout, hasBreak: false)
            let split = PadLayout(width: width, layout: layout, hasBreak: true)
            let dial = pads.main - pads.gap - pads.sidebar
            precondition(pads.sidebar >= 244 && dial >= width * 0.46)
            precondition(abs(2 * (pads.sidebar + pads.gap) + dial - width) < 0.001)
            precondition(split.main == pads.main && split.sidebar == pads.sidebar)
        }

        precondition(Feel.value(at: 0) == -1 && Feel.value(at: 1) == 1 && Feel.value(at: 1.2) == 1)
        precondition(Feel.value(at: 0.52) == 0 && Feel.value(at: 0.75) == 0.5)
        var feel = Feel()
        precondition(feel.isDefault && Feel.controls.map(\.low) == ["Simpler", "Softer", "Looser"])
        feel[keyPath: Feel.controls[2].value] = -0.4
        precondition(feel.tightness == -0.4 && !feel.isDefault)
        precondition(Feel.description(of: feel.tightness, Feel.controls[2]) == "Looser, 40%")
        precondition(Feel.description(of: 0, Feel.controls[0]) == "Default")

        let added = "Hollow hits will be added", removed = "Faint hits will drop out"
        precondition(Feel.hint("busyness", value: 0.5, change: 0.1, state: 2) == added)
        precondition(Feel.hint("busyness", value: 0.5, change: -0.1, state: 2) == removed)
        precondition(Feel.hint("busyness", value: 0.5, change: -0.1, state: 0) == added)
        precondition(Feel.hint("busyness", value: -0.5, change: 0.1, state: 0) == removed)
        precondition(Feel.hint("tightness", value: -0.5, change: 0.1, state: 2) == "Arcs show timing variation")
        precondition(Feel.hint("tightness", value: 0.5, change: 0.1, state: 2) == nil)
        precondition(Feel.hint("intensity", value: 0.5, change: 0.1, state: 2) == nil)
        precondition(Feel.hint("busyness", value: 0.5, change: 0.1, state: 3) == nil)

        precondition(beatTitle("Rock 6-8") == "Rock 6/8")
        precondition(beatTitle("Hip-Hop") == "Hip-Hop")

        let drag = TempoDrag(start: 132, dx: 40, dy: 0)
        precondition(drag.bpm == 142)
        precondition(TempoDrag(start: drag.start, dx: 0, dy: 0).bpm == 132)
        precondition(TempoDrag(start: 132, dx: -40, dy: 0).bpm == 122)
        precondition(TempoDrag(start: 132, dx: 0, dy: 40).bpm == 122)
        precondition(TempoDrag(start: 132, dx: 0, dy: -40).bpm == 142)
        precondition(TempoDrag(start: 132, dx: 8, dy: -8).bpm == 136)
        precondition(TempoDrag(start: 21, dx: -40, dy: 40).bpm == 20)
        precondition(TempoDrag(start: 299, dx: 40, dy: -40).bpm == 300)

        var taps = TapTempo()
        precondition(taps.record(0, numerator: 6, denominator: 8) == nil)
        precondition(taps.record(4.5, numerator: 6, denominator: 8) == 20)
        precondition(taps.record(9.1, numerator: 6, denominator: 8) == nil)
        precondition(taps.record(10.1, numerator: 6, denominator: 8) == 90)
        precondition(taps.record(11.1, numerator: 9, denominator: 8) == 90)
        precondition(taps.record(12.1, numerator: 12, denominator: 8) == 90)
        precondition(taps.record(12.5, numerator: 3, denominator: 8) == nil)
        precondition(taps.record(13, numerator: 3, denominator: 8) == 60)

        taps = TapTempo()
        precondition(taps.record(0, numerator: 4, denominator: 4) == nil)
        precondition(taps.record(3, numerator: 4, denominator: 4) == nil)
        precondition(taps.record(3.5, numerator: 4, denominator: 4) == 120)
        for i in 1...5 { _ = taps.record(3.5 + Double(i) / 4, numerator: 4, denominator: 4) }
        precondition(taps.record(5, numerator: 4, denominator: 4) == 240)

        let pedal = PedalInput(controller: true, number: 64, channel: 2)
        var bindings = PedalMap()
        precondition(bindings.action(for: pedal) == .main)
        bindings.assign(.accent, input: pedal)
        precondition(bindings.mappings[.main] == nil)
        precondition(bindings.action(for: pedal) == .accent)
        precondition(bindings.action(for: PedalInput(controller: true, number: 64, channel: 1)) == nil)
        let saved = try JSONEncoder().encode(bindings)
        var restored = try JSONDecoder().decode(PedalMap.self, from: saved)
        precondition(restored.action(for: pedal) == .accent)
        restored.assign(.accent, input: nil)
        precondition(restored.action(for: pedal) == nil)

        // An expression pedal over a part of a slider, in the other direction, and over all of it
        precondition(SliderRange(from: -20, to: 60).position(of: 0) == -0.2)
        precondition(SliderRange(from: -20, to: 60).position(of: 127) == 0.6)
        precondition(SliderRange(from: 100, to: 0).position(of: 0) == 1)
        precondition(SliderRange().position(of: 63) == 0 && SliderRange().position(of: 64) == 0)
        precondition(SliderRange().position(of: 65) > 0 && SliderRange().position(of: 62) < 0)
        precondition(PedalAction.intensity.slider?.id == "intensity" && PedalAction.tap.slider == nil)
        precondition(PedalInput(controller: true, number: 123, channel: 0).isCommand)
        precondition(!PedalInput(controller: false, number: 123, channel: 0).isCommand)
        restored = try JSONDecoder().decode(PedalMap.self, from: saved) // From before the ranges
        precondition(restored.range(.intensity) == SliderRange())
        restored.setRange(.intensity, SliderRange(from: -20, to: 60))
        restored = try JSONDecoder().decode(PedalMap.self, from: JSONEncoder().encode(restored))
        precondition(restored.range(.intensity).to == 60 && restored.action(for: pedal) == .accent)
    }
}
