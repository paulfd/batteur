import SwiftUI

private enum Panel: String, Identifiable {
    case beats, connections
    var id: String { rawValue }
}

struct Stage: View {
    let session: Session
    @Environment(\.scenePhase) private var scene
    @State private var panel: Panel?
    @State private var feelOpen = false
    @FocusState private var keyboard: Bool
    @State private var keys: Set<KeyEquivalent> = []

    var body: some View {
        GeometryReader { proxy in
            let layout = StageLayout(size: proxy.size)
            let sidebar = layout.hasSidebar
            let landscape = layout == .shortLandscape
            let inset: CGFloat = sidebar ? 24 : 16
            let available = proxy.size.width - 2 * inset
            let width = landscape ? max(288, (available - 20) * 0.55) : available
            // Without enough height for both, the sliders share the place of the dial
            let small = landscape || (layout == .compact && proxy.size.height < 640)
            // And of the header
            let covers = small && !landscape && feelOpen
            let pads = PadLayout(width: width, layout: layout, hasBreak: session.hasBreak)
            VStack(spacing: sidebar ? 16 : 10) {
                header(sidebar: sidebar, narrow: proxy.size.width < 380)
                    .frame(height: small ? 44 : nil)
                    .opacity(covers ? 0 : 1)
                    .disabled(covers)
                    .accessibilityHidden(covers)
                switch layout {
                case .shortLandscape:
                    HStack(spacing: 20) {
                        sharedDial
                        VStack(spacing: 10) {
                            controls(narrow: width < 328)
                            Switches(session: session, pads: pads, height: 0)
                        }
                        .frame(width: width)
                    }
                case .sidebar, .wide:
                    HStack(alignment: .bottom, spacing: pads.gap) {
                        if layout == .wide {
                            controls(large: true, narrow: pads.sidebar < 278, stacked: true, feel: .stacked)
                                .frame(width: pads.sidebar)
                            Dial(session: session)
                                .overlay(alignment: .bottomTrailing) { StopButton(session: session) }
                        } else {
                            VStack(spacing: 16) {
                                Dial(session: session)
                                controls(large: true, feel: .rows)
                            }
                            .frame(width: pads.main)
                        }
                        VStack(alignment: .leading, spacing: 16) {
                            Library(session: session, sidebar: true) {}
                            Divider()
                            DrumKitPicker(session: session)
                        }
                        .frame(width: pads.sidebar)
                    }
                    Switches(session: session, pads: pads, height: proxy.size.height < 720 ? 88 : 110)
                case .compact:
                    if small {
                        sharedDial.padding(.top, covers ? -54 : 0)
                    } else {
                        Dial(session: session)
                    }
                    controls(narrow: width < 328, feel: small ? nil : .rows)
                    Switches(session: session, pads: pads, height: proxy.size.height < 720 ? 110 : 128)
                }
            }
            .padding(.horizontal, inset)
            .padding(.top, sidebar ? 20 : (landscape ? 16 : 12))
            .padding(.bottom, sidebar ? 20 : (landscape ? 4 : 12))
            .frame(width: proxy.size.width, height: proxy.size.height)
            .sheet(item: $panel) { item in
                switch item {
                case .beats:
                    Library(session: session) { panel = nil }
                case .connections:
                    Connections(session: session, showsKit: !sidebar)
                }
            }
        }
        .background(Color.navy.ignoresSafeArea())
        .focusable()
        .focused($keyboard)
        .focusEffectDisabled()
        .onKeyPress(keys: [.space, "a", "b", "t", .escape], phases: [.down, .up]) { event in
            guard panel == nil, !session.kit.isEmpty, event.modifiers.isEmpty else { return .ignored }
            let down = event.phase == .down
            if down { keys.insert(event.key) } else { keys.remove(event.key) }
            switch event.key {
            case .space: session.note(12, down ? 110 : 0)
            case "a": session.note(18, down ? 110 : 0)
            case "b": if down && session.hasBreak { session.press(16) }
            case "t": if down { session.tap() }
            case .escape: if down { session.press(20) }
            default: return .ignored
            }
            return .handled
        }
        .onAppear {
            #if targetEnvironment(simulator)
            if ProcessInfo.processInfo.arguments.contains("landscape") {
                let window = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first
                window?.requestGeometryUpdate(.iOS(interfaceOrientations: .landscapeRight))
            }
            if ProcessInfo.processInfo.arguments.contains("showAudioMIDI") {
                panel = .connections
            }
            if ProcessInfo.processInfo.arguments.contains("showMIDISliders") {
                session.pedalMap.assign(.busyness, input: PedalInput(controller: true, number: 1, channel: 0))
                session.pedalMap.assign(.intensity, input: PedalInput(controller: true, number: 11, channel: 0))
                session.pedalMap.setRange(.intensity, SliderRange(from: -20, to: 60))
                panel = .connections
            }
            if ProcessInfo.processInfo.arguments.contains("showFeel") {
                feelOpen = true
                session.feel = Feel(busyness: 0.7, intensity: 0.4, tightness: -0.6)
            }
            #endif
            keyboard = panel == nil
        }
        #if targetEnvironment(simulator)
        .task {
            if ProcessInfo.processInfo.arguments.contains("captureStore") {
                await captureStoreScreens()
            }
        }
        #endif
        .onChange(of: panel) { _, value in keyboard = value == nil }
        .onChange(of: keyboard) { _, active in
            if !active {
                if keys.contains(.space) { session.note(12, 0) }
                if keys.contains("a") { session.note(18, 0) }
                keys.removeAll()
            }
        }
        .onChange(of: scene) { _, phase in
            if phase == .active { session.startAudio() }
        }
        .onChange(of: scene == .active && session.state != 0, initial: true) { _, playing in
            UIApplication.shared.isIdleTimerDisabled = playing
        }
        .onDisappear { UIApplication.shared.isIdleTimerDisabled = false }
    }

    private var sharedDial: some View {
        VStack(spacing: 4) {
            Dial(session: session, statusBeside: feelOpen)
            if feelOpen { FeelSliders(session: session, arrangement: .panel) }
        }
    }

    // The large screens always show the sliders. In the others, they only take room from the
    // dial, so that the buttons stay in place.
    private func controls(large: Bool = false, narrow: Bool = false, stacked: Bool = false,
                          feel: FeelLayout? = nil) -> some View {
        VStack(alignment: .leading, spacing: large ? 14 : 6) {
            if let feel, feelOpen, !large { FeelSliders(session: session, arrangement: feel) }
            BeatTitle(session: session, large: large, feelOpen: $feelOpen)
            if let feel, large { FeelSliders(session: session, arrangement: feel) }
            Tempo(session: session, large: large, narrow: narrow, separateStop: stacked)
            PartList(session: session, large: large, vertical: stacked)
        }
    }

    private func header(sidebar: Bool, narrow: Bool) -> some View {
        HStack(alignment: sidebar ? .top : .center, spacing: narrow ? 5 : 8) {
            VStack(alignment: .leading, spacing: 2) {
                Text("batteur").font(.instrument(sidebar ? 24 : 18, strong: true)).foregroundStyle(Color.ink)
                if sidebar {
                    Text("A drummer that follows your lead.")
                }
            }
            .font(.instrument(15)).foregroundStyle(Color.soft)
            .lineLimit(1).minimumScaleFactor(0.8)
            Spacer(minLength: 0)
            if !sidebar {
                Button("Beats") { panel = .beats }
            }
            Button { panel = .connections } label: {
                HStack(spacing: 5) {
                    if session.input != 0 || session.output != 0 {
                        Circle().fill(Color.mintDrum).frame(width: 9, height: 9)
                    }
                    Text("Audio & MIDI")
                }
            }
        }
        .buttonStyle(Outline(inset: narrow ? 8 : 12))
    }
}

private struct BeatTitle: View {
    let session: Session
    let large: Bool
    @Binding var feelOpen: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            if large { next } // The title stays in place below it
            HStack(spacing: 4) {
                Text(session.title).font(.instrument(large ? 28 : 20, strong: true))
                    .lineLimit(1).minimumScaleFactor(0.7)
                    .contentShape(Rectangle())
                    .contextMenu {
                        if session.state == 0 {
                            Button("Skip intro") { session.press(14) }
                        } else {
                            if session.parts.count > 1 { Button("Next part") { session.press(17) } }
                            Button("Ending") { session.press(19) }
                        }
                    }
                if !large { FeelButton(session: session, open: $feelOpen) }
                Spacer(minLength: 0)
                if !large { next }
                // Keeps its place while hidden, so that the title doesn't move.
                Button("Reset") { session.feel = Feel() }
                    .font(.instrument(16)).foregroundStyle(Color.soft).underline()
                    .fixedSize().frame(minHeight: 44).contentShape(Rectangle())
                    .accessibilityHint("Back to the default feel")
                    .opacity(session.feel.isDefault ? 0 : 1)
                    .disabled(session.feel.isDefault)
                    .accessibilityHidden(session.feel.isDefault)
            }
            .padding(.vertical, -6) // The buttons are taller than the title
        }
    }

    @ViewBuilder private var next: some View {
        if !session.pending.isEmpty {
            Button { session.select(session.id) } label: {
                Text("Next: \(session.pendingTitle)").foregroundStyle(Color.gold)
                    .font(.instrument(16, strong: true)).lineLimit(large ? 2 : 1)
                    .minimumScaleFactor(0.8)
            }.accessibilityHint("Cancel the queued beat")
        }
    }
}

private struct PartList: View {
    let session: Session
    let large: Bool
    let vertical: Bool

    var body: some View {
        let layout = vertical ? AnyLayout(VStackLayout(alignment: .leading, spacing: 2))
                              : AnyLayout(HStackLayout(spacing: 2))
        ScrollViewReader { reader in
            ScrollView(vertical ? .vertical : .horizontal, showsIndicators: false) {
                layout {
                    ForEach(session.parts.indices, id: \.self) { i in
                        let current = i == session.part
                        let coming = i == session.feedback.coming
                        Text(session.parts[i])
                            .font(.instrument(large ? 18 : 15, strong: current))
                            .foregroundStyle(current || coming ? Color.ink : .soft)
                            .padding(.horizontal, large ? 10 : 7)
                            .lineLimit(1)
                            .frame(maxWidth: vertical ? .infinity : nil,
                                   minHeight: large ? 30 : 23, alignment: .leading)
                            .background(current ? Color.raised : .clear, in: RoundedRectangle(cornerRadius: 6))
                            .overlay(RoundedRectangle(cornerRadius: 6)
                                .strokeBorder(coming ? session.feedback.tierColor : .clear, lineWidth: 1.5))
                            .accessibilityAddTraits(current ? .isSelected : [])
                            .id(i)
                    }
                }
            }
            .frame(height: vertical ? CGFloat(min(4, session.parts.count)) * 32 : (large ? 32 : 25))
            .onChange(of: session.feedback.coming ?? session.part) { _, target in
                reader.scrollTo(target)
            }
        }
    }
}

private struct StopButton: View {
    let session: Session
    var inset: CGFloat = 10

    var body: some View {
        Button("Stop") { session.press(20) }
            .buttonStyle(Outline(inset: inset, minHeight: 46))
            .accessibilityHint("Stop immediately")
            .opacity(session.state == 0 ? 0 : 1)
            .disabled(session.state == 0)
            .accessibilityHidden(session.state == 0)
    }
}

private struct Tempo: View {
    let session: Session
    let large: Bool
    let narrow: Bool
    var separateStop = false
    @State private var editing = false
    @State private var bpm = ""
    @GestureState private var adjustment: TempoDrag?

    var body: some View {
        let quarters = TapTempo.quartersPerTap(numerator: session.numerator, denominator: session.denominator)
        HStack(spacing: large && !narrow ? 6 : 2) {
            HStack(spacing: 0) {
                step(-1)
                value
                step(1)
            }
            .overlay {
                RoundedRectangle(cornerRadius: 8)
                    .strokeBorder(adjustment == nil ? Color.edge : .gold)
                    .allowsHitTesting(false)
            }
            reset.frame(maxWidth: separateStop ? .infinity : nil, alignment: .leading)
            Button("Tap") { session.tap() }.buttonStyle(Outline(inset: narrow ? 6 : 10, minHeight: 46))
                .frame(minWidth: narrow ? 44 : 54)
                .accessibilityHint(quarters == 1.5 ? "Tap every third count starting on 1" : "Tap once per number on the dial")
            if !separateStop {
                Spacer(minLength: 0)
                StopButton(session: session, inset: narrow ? 6 : 10)
            }
        }
        .alert("Tempo", isPresented: $editing) {
            TextField("20–300", text: $bpm).keyboardType(.numberPad)
            Button("Cancel", role: .cancel) {}
            Button("Set") { if let value = Int(bpm) { session.setTempo(Double(value)) } }
        } message: { Text("Quarter notes per minute, 20–300") }
    }

    private var value: some View {
        let displayed = adjustment?.bpm ?? session.tempo
        return HStack(spacing: 3) {
            Image(systemName: "music.note").foregroundStyle(adjustment == nil ? Color.soft : .gold)
            Text("\(Int(displayed.rounded()))")
                .font(.instrument(large ? 23 : 22, strong: true))
                .monospacedDigit().lineLimit(1).minimumScaleFactor(0.75)
        }
        .frame(width: narrow ? 60 : (large ? 80 : 72), height: 46)
        .foregroundStyle(adjustment == nil ? Color.ink : .gold)
        .contentShape(Rectangle())
        .gesture(scrub.exclusively(before: TapGesture().onEnded { edit() }))
        .onChange(of: adjustment?.bpm) { _, value in
            if let value, value != session.tempo { session.setTempo(value) }
        }
        .sensoryFeedback(.selection, trigger: adjustment != nil) { _, active in active }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Tempo")
        .accessibilityValue("\(Int(displayed)) quarter notes per minute")
        .accessibilityHint("Double tap to enter a number")
        .accessibilityAction { edit() }
        .accessibilityAdjustableAction { direction in
            session.setTempo(session.tempo + (direction == .increment ? 1 : -1))
        }
    }

    private var scrub: some Gesture {
        // A few points distinguish a swipe from a tap without a hold timer.
        DragGesture(minimumDistance: 3, coordinateSpace: .global)
            .updating($adjustment) { drag, state, _ in
                let offset = drag.translation
                state = TempoDrag(start: state?.start ?? session.tempo,
                                  dx: Double(offset.width), dy: Double(offset.height))
            }
    }

    private func edit() {
        bpm = String(Int(session.tempo.rounded()))
        editing = true
    }

    private var reset: some View {
        Button { session.resetTempo() } label: {
            Image(systemName: "arrow.counterclockwise")
                .frame(width: 44, height: 44).contentShape(Rectangle())
        }
        .accessibilityLabel("Reset tempo")
        .foregroundStyle(Color.soft)
        .opacity(session.tempoCustomized ? 1 : 0)
        .disabled(!session.tempoCustomized)
        .accessibilityHidden(!session.tempoCustomized)
    }

    private func step(_ delta: Int) -> some View {
        Button {
            session.setTempo(session.tempo + Double(delta))
        } label: {
            Image(systemName: delta < 0 ? "minus" : "plus")
                .frame(width: narrow && !large ? 40 : 44, height: 46)
                .contentShape(Rectangle())
        }
        .foregroundStyle(Color.soft)
        .accessibilityLabel(delta < 0 ? "Slower" : "Faster")
        .buttonRepeatBehavior(.enabled)
    }
}

#if targetEnvironment(simulator)
// Exercise the real player and sheets. Capture the native window on the frame
// we want, especially the brief "Release for" state between hold tiers.
private extension Stage {
    @MainActor func captureStoreScreens() async {
        let folder = FileManager.default.temporaryDirectory
        @MainActor func waitFor(_ description: String, _ ready: () -> Bool) async throws {
            for _ in 0..<600 {
                if let error = session.error ?? session.kitError {
                    throw CaptureError(message: error)
                }
                if ready() { return }
                try await Task.sleep(for: .milliseconds(50))
            }
            throw CaptureError(message: "Timed out waiting for " + description)
        }
        do {
            try await waitFor("the drum kit") { !session.kit.isEmpty && !session.loading }
            try await Task.sleep(for: .seconds(1))
            guard let scene = UIApplication.shared.connectedScenes.compactMap({ $0 as? UIWindowScene })
                    .first(where: { $0.activationState == .foregroundActive }),
                  let window = scene.keyWindow else {
                throw CaptureError(message: "Missing foreground window")
            }
            @MainActor func save(_ name: String) throws {
                let format = UIGraphicsImageRendererFormat()
                format.scale = window.screen.scale
                format.opaque = true
                format.preferredRange = .standard
                let renderer = UIGraphicsImageRenderer(bounds: window.bounds, format: format)
                var complete = false
                let png = renderer.pngData { _ in
                    complete = window.drawHierarchy(in: window.bounds, afterScreenUpdates: true)
                }
                guard complete else { throw CaptureError(message: "Incomplete capture of " + name) }
                try png.write(to: folder.appendingPathComponent(name + ".png"), options: .atomic)
            }
            try save("03-Ready")
            if UIDevice.current.userInterfaceIdiom == .phone {
                panel = .beats
                try await Task.sleep(for: .seconds(1))
                try save("04-Beats")
                panel = nil
                try await Task.sleep(for: .seconds(1))
            }
            panel = .connections
            try await Task.sleep(for: .seconds(1))
            try save("05-Audio-MIDI")
            panel = nil
            try await Task.sleep(for: .seconds(1))

            session.press(14) // Start without intro.
            try await waitFor("playback") { session.state == 2 && !session.dots.isEmpty }
            try await Task.sleep(for: .seconds(session.barDuration))
            try await waitFor("the playhead") { (0.59...0.68).contains(session.phase) }
            try save("01-Playing")
            session.note(12, 110)
            try await waitFor("a part choice") { session.feedback.releaseTitle != nil }
            try await Task.sleep(for: .milliseconds(100))
            try save("02-Pick-Part")
            session.note(12, 0)

            scene.requestGeometryUpdate(.iOS(interfaceOrientations: .landscapeRight))
            try await waitFor("landscape") { window.bounds.width > window.bounds.height }
            try await Task.sleep(for: .seconds(1))
            try await waitFor("the next part") { session.state == 2 && session.part == 1 }
            try save("06-Landscape")
            session.press(20)
        } catch {
            try? String(describing: error).write(to: folder.appendingPathComponent("capture-error.txt"),
                                                 atomically: true, encoding: .utf8)
        }
    }

    struct CaptureError: Error {
        let message: String
    }
}
#endif
