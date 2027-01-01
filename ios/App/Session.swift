import AVFoundation
import CoreMIDI
import SwiftUI

struct Beat: Identifiable {
    let id, name, family: String
    let bpm, numerator, denominator: Int
    init(_ beat: BTBeat) {
        id = String(cString: beat.id)
        name = beatTitle(String(cString: beat.name))
        family = String(cString: beat.family)
        bpm = Int(beat.bpm)
        numerator = Int(beat.numerator)
        denominator = Int(beat.denominator)
    }
}

// What the dial draws, computed by the engine as for the plug-ins.
struct Dot: Equatable {
    let phase, radius, opacity, flash: Double
    let reach: ClosedRange<Double>
    let ring: Int
    let hollow: Bool
    init(_ dot: BTDot) {
        phase = Double(dot.phase)
        radius = Double(dot.radius)
        opacity = Double(dot.opacity)
        flash = Double(dot.flash)
        reach = Double(dot.reachStart)...Double(max(dot.reachStart, dot.reachEnd))
        ring = Int(dot.ring)
        hollow = dot.hollow
    }
}

// Captured by the audio node and the serial loader so neither can outlive it.
final class Player: @unchecked Sendable {
    let handle: OpaquePointer
    init() {
        guard let handle = btCreate() else { fatalError("Missing bundled default beat") }
        self.handle = handle
    }
    deinit { btDestroy(handle) }

    // The render callback must stay outside the main actor.
    func source(format: AVAudioFormat) -> AVAudioSourceNode {
        AVAudioSourceNode(format: format) { [self] _, _, count, list in
            let buffers = UnsafeMutableAudioBufferListPointer(list)
            guard buffers.count == 2,
                  let l = buffers[0].mData, let r = buffers[1].mData else { return -50 }
            btRender(handle, l.assumingMemoryBound(to: Float.self),
                     r.assumingMemoryBound(to: Float.self), Int32(count))
            return noErr
        }
    }
}

struct Endpoint: Identifiable {
    let id: MIDIEndpointRef
    let name: String
    init(_ endpoint: MIDIEndpointRef) {
        id = endpoint
        var value: Unmanaged<CFString>?
        MIDIObjectGetStringProperty(endpoint, kMIDIPropertyDisplayName, &value)
        name = value.map { $0.takeRetainedValue() as String } ?? "MIDI \(endpoint)"
    }
}

// Copy the borrowed strings before the next engine poll.
struct SwitchFeedback: Equatable {
    let held, canMove: Bool
    let coming: Int?
    let sweep: CGFloat
    let tierColor, sweepColor: Color
    let releaseTitle, hint, holdLegend: String?

    init(_ view: BTSwitchFeedback) {
        held = view.held
        canMove = view.canMove
        coming = view.comingPart < 0 ? nil : Int(view.comingPart)
        sweep = CGFloat(view.sweep)
        tierColor = Color(rgb: view.tierColor)
        sweepColor = Color(rgb: view.sweepColor)
        releaseTitle = view.releaseTitle.map { String(cString: $0) }
        hint = view.hint.map { String(cString: $0) }
        holdLegend = view.holdLegend.map { String(cString: $0) }
    }
}

@MainActor @Observable final class Session {
    let beats = (0..<btCount()).map { Beat(btBeat($0)) }
    let kits = ["Black Pearl", "Red Zeppelin", "Blonde Bop", "Buskman"]
    var kit = ""
    var kitError: String?
    var instrumentChoices: InstrumentChoices?
    private(set) var importedKits = UserDefaults.standard.data(forKey: "importedKits").flatMap {
        try? JSONDecoder().decode([ImportedKit].self, from: $0)
    } ?? [] {
        didSet { UserDefaults.standard.set(try? JSONEncoder().encode(importedKits), forKey: "importedKits") }
    }
    var kitLabel: String {
        if kit.isEmpty { return "Choose kit" }
        return importedKits.first { $0.id.uuidString == kit }?.name ?? "Tiny \(kit)"
    }
    var feedback = SwitchFeedback(BTSwitchFeedback())
    var pendingTitle: String {
        beats.first(where: { $0.id == pending })?.name ??
            beatTitle(URL(fileURLWithPath: pending).deletingPathExtension().lastPathComponent)
    }
    var barDuration: Double { Double(numerator) * 240 / Double(denominator) / max(20, tempo) }
    var fillCount = ""
    var tempoCustomized = false
    var loading = false
    var error: String?
    var title = ""
    var id = ""
    var pending = ""
    var credit = ""
    var parts: [String] = []
    var part = 0
    var state = 0
    var numerator = 4
    var denominator = 4
    var hasBreak = false
    var tempo = 120.0
    var feel = Feel() {
        didSet { btFeel(player.handle, Float(feel.busyness), Float(feel.intensity), Float(feel.tightness)) }
    }
    var movingSlider: (id: String, change: Double)?
    var feelHint: String? {
        guard let moving = movingSlider, feedback.releaseTitle == nil,
              let control = Feel.controls.first(where: { $0.id == moving.id }) else { return nil }
        return Feel.hint(moving.id, value: feel[keyPath: control.value], change: moving.change, state: state)
    }
    var phase = 0.0
    var status = "Ready"
    var dots: [Dot] = []
    var route = ""
    var inputs: [Endpoint] = []
    var outputs: [Endpoint] = []
    var learning: PedalAction?
    var lastMessage = ""
    var pedalMap = UserDefaults.standard.data(forKey: "pedalMap").flatMap {
        try? JSONDecoder().decode(PedalMap.self, from: $0)
    } ?? PedalMap()
    private var held: Set<PedalAction> = []
    private var hintTimer: Timer?
    var input: MIDIEndpointRef = 0 {
        didSet {
            guard input != oldValue else { return }
            lastMessage = ""
            if oldValue != 0 {
                MIDIPortDisconnectSource(inPort, oldValue)
                releasePedals()
                learning = nil
            }
            if input != 0 && MIDIPortConnectSource(inPort, input, nil) != noErr {
                learning = nil
                error = "Couldn’t connect the MIDI input."
                input = 0
            }
        }
    }
    var output: MIDIEndpointRef = 0 {
        willSet { if output != 0 && newValue != output { btSilence(outPort, output) } }
        didSet { scheduleUpdates() }
    }
    private let player = Player()
    private let audio = AVAudioEngine()
    private let loader = DispatchQueue(label: "Batteur.loader", qos: .userInitiated)
    private var client: MIDIClientRef = 0
    private var inPort: MIDIPortRef = 0
    private var outPort: MIDIPortRef = 0
    private var interrupted = false
    private var taps = TapTempo()
    private var lastFrame = 0.0
    private var observers: [NSObjectProtocol] = []
    private var timer: Timer?
    private var lastState = -1

    init() {
        let format = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 2)!
        let node = player.source(format: format)
        audio.attach(node)
        audio.connect(node, to: audio.mainMixerNode, format: format)
        // Keep the original kit headroom. The system controls playback volume.
        audio.mainMixerNode.outputVolume = 0.8
        let saved = UserDefaults.standard.string(forKey: "beat")
        update()
        if let saved, saved != id, beats.contains(where: { $0.id == saved }) { select(saved) }
        configureMIDI()
        observeAudio()
        let preferredKit = UserDefaults.standard.string(forKey: "kit") ?? ""
        let available = kits.contains(preferredKit) || importedKits.contains { $0.id.uuidString == preferredKit }
        chooseKit(available ? preferredKit : kits[0])
        scheduleUpdates()
    }

    private func scheduleUpdates() {
        timer?.invalidate()
        let clock = Timer(timeInterval: output == 0 ? 1.0 / 60 : 1.0 / 240, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
        timer = clock
        RunLoop.main.add(clock, forMode: .common)
    }

    func restartAudio() {
        audio.stop()
        startAudio()
    }

    func startAudio() {
        guard !interrupted else { return }
        let session = AVAudioSession.sharedInstance()
        do {
            if !audio.isRunning {
                // Playback automatically supports high-quality Bluetooth A2DP.
                try session.setCategory(.playback, mode: .default)
                try session.setPreferredIOBufferDuration(0.005)
                try session.setActive(true)
                try audio.start()
            }
            route = session.currentRoute.outputs.map(\.portName).joined(separator: ", ")
        } catch { self.error = error.localizedDescription }
    }

    private func observeAudio() {
        let center = NotificationCenter.default
        for name in [AVAudioSession.routeChangeNotification, .AVAudioEngineConfigurationChange,
                     AVAudioSession.interruptionNotification] {
            observers.append(center.addObserver(forName: name, object: nil, queue: .main) {
                [weak self] event in
                MainActor.assumeIsolated {
                    guard let self else { return }
                    if name == AVAudioSession.interruptionNotification {
                        let kind = event.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt
                        self.interrupted = kind == AVAudioSession.InterruptionType.began.rawValue
                        if self.interrupted { self.press(20); self.audio.pause(); return }
                    }
                    if event.userInfo?[AVAudioSessionRouteChangeReasonKey] as? UInt ==
                        AVAudioSession.RouteChangeReason.oldDeviceUnavailable.rawValue {
                        self.press(20)
                    }
                    self.startAudio()
                }
            })
        }
    }

    private func configureMIDI() {
        guard MIDIClientCreateWithBlock("Batteur" as CFString, &client, { [weak self] _ in
            DispatchQueue.main.async { self?.refreshMIDI() }
        }) == noErr,
        btInput(client, &inPort, { [weak self] status, key, value in
            DispatchQueue.main.async { self?.receive(status, key, value) }
        }) == noErr,
        MIDIOutputPortCreate(client, "Batteur Out" as CFString, &outPort) == noErr else {
            error = "Core MIDI is unavailable. Local playback is still available."
            return
        }
        refreshMIDI()
    }

    func map(_ action: PedalAction, to message: PedalInput?) {
        releasePedals()
        pedalMap.assign(action, input: message)
        learning = nil
        savePedalMap()
    }

    func setRange(_ action: PedalAction, _ range: SliderRange) {
        pedalMap.setRange(action, range)
        savePedalMap()
    }

    private func savePedalMap() {
        UserDefaults.standard.set(try? JSONEncoder().encode(pedalMap), forKey: "pedalMap")
    }

    // Without a finger on the slider, what it does stays on the dial for a moment.
    private func slide(_ control: Feel.Control, to position: Double) {
        let change = position - feel[keyPath: control.value]
        guard change != 0 else { return }
        feel[keyPath: control.value] = position
        movingSlider = (control.id, change)
        hintTimer?.invalidate()
        hintTimer = Timer.scheduledTimer(withTimeInterval: 1.5, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.movingSlider = nil }
        }
    }

    private func releasePedals() {
        for action in held {
            if let key = action.key { note(key, 0) }
        }
        held.removeAll()
    }

    private func receive(_ status: UInt8, _ number: UInt8, _ value: UInt8) {
        guard input != 0 else { return }
        let message = PedalInput(controller: status >> 4 == 11, number: number, channel: status & 15)
        guard !message.isCommand else { return }
        let down = message.controller ? value >= 64 : value > 0
        if down || message.controller { lastMessage = message.description }
        if let learning {
            if learning.slider != nil {
                if message.controller { map(learning, to: message) }
            } else if down {
                map(learning, to: message)
                return
            }
        }
        guard let action = pedalMap.action(for: message) else {
            if !message.controller { note(number, value) }
            return
        }
        if let slider = action.slider {
            slide(slider, to: pedalMap.range(action).position(of: value))
            return
        }
        guard down != held.contains(action) else { return }
        if down { held.insert(action) } else { held.remove(action) }
        if let key = action.key {
            if action != .pause || hasBreak { note(key, down ? 110 : 0) }
        } else if down { tap() }
    }

    func refreshMIDI() {
        inputs = (0..<MIDIGetNumberOfSources()).map { Endpoint(MIDIGetSource($0)) }
        outputs = (0..<MIDIGetNumberOfDestinations()).map { Endpoint(MIDIGetDestination($0)) }
        if input != 0 && !inputs.contains(where: { $0.id == input }) {
            input = 0
            press(20)
        }
        if !outputs.contains(where: { $0.id == output }) { output = 0 }
    }

    private func kitTask<T: Sendable>(fallback: Bool = false, _ work: @escaping @Sendable (Player) throws -> T,
                                      then finish: @escaping @MainActor (T) -> Void) {
        guard !loading else { return }
        loading = true
        loader.async { [player, weak self] in
            let result = Result { try work(player) }
            DispatchQueue.main.async {
                guard let self else { return }
                self.loading = false
                switch result {
                case .success(let value):
                    finish(value)
                case .failure(let error):
                    self.kitError = error.localizedDescription
                    if fallback && self.kit.isEmpty {
                        self.chooseKit(self.kits[0])
                    }
                }
            }
        }
    }

    private func activateKit(_ id: String) {
        kit = id
        UserDefaults.standard.set(id, forKey: "kit")
    }

    func chooseKit(_ id: String) {
        let saved = importedKits.first { $0.id.uuidString == id }
        kitTask(fallback: saved != nil) { player in
            if let saved {
                guard btImportedKit(player.handle, saved.directory.path, saved.file, nil, nil) else {
                    throw ImportError("Couldn’t open \(saved.name). Import it again from Files.")
                }
            } else {
                let file = "Tiny_" + id.replacingOccurrences(of: " ", with: "_") + "_Balanced"
                guard let path = Bundle.main.path(forResource: file, ofType: "sfz", inDirectory: "kits"),
                      btKit(player.handle, path) else {
                    throw ImportError("Couldn’t load \(id). Check the app’s kits folder.")
                }
            }
        } then: { self.activateKit(id) }
    }

    func openSFZ(_ source: SFZSource) {
        kitTask { _ in
            try source.withAccess { try source.instruments() }
        } then: { files in
            if files.count == 1 { self.importSFZ(source, file: files[0]) }
            else { self.instrumentChoices = InstrumentChoices(source: source, files: files) }
        }
    }

    func importSFZ(_ source: SFZSource, file: String) {
        kitTask { player in
            let job = SFZImport(source: source, file: file)
            return try job.run {
                btImportedKit(player.handle, job.kit.directory.path, file, { context, name in
                    guard let context, let name else { return false }
                    let job = Unmanaged<SFZImport>.fromOpaque(context).takeUnretainedValue()
                    return job.copyFile(String(cString: name))
                }, Unmanaged.passUnretained(job).toOpaque())
            }
        } then: { saved in
            self.importedKits.append(saved)
            self.activateKit(saved.id.uuidString)
        }
    }

    func removeKit(_ saved: ImportedKit) {
        guard saved.id.uuidString != kit else { return }
        kitTask { _ in
            if FileManager.default.fileExists(atPath: saved.directory.path) {
                try FileManager.default.removeItem(at: saved.directory)
            }
        } then: { self.importedKits.removeAll { $0.id == saved.id } }
    }

    func select(_ path: String, external: URL? = nil) {
        let cancel = path == id || path == pending
        loader.async { [weak self, player] in
            if cancel { btCancel(player.handle); return }
            let access = external?.startAccessingSecurityScopedResource() ?? false
            defer { if access { external?.stopAccessingSecurityScopedResource() } }
            if !btLoad(player.handle, path, external != nil) {
                DispatchQueue.main.async { self?.error = "Couldn’t read the selected beat." }
            }
        }
    }

    func note(_ key: UInt8, _ value: UInt8) { btNote(player.handle, key, value) }
    func press(_ key: UInt8) { note(key, 110); note(key, 0) }
    func setTempo(_ value: Double) {
        btTempo(player.handle, Float(min(300, max(20, value.rounded()))))
    }
    func resetTempo() {
        taps = TapTempo()
        btTempo(player.handle, 0)
    }
    func tap() {
        if let bpm = taps.record(ProcessInfo.processInfo.systemUptime, numerator: numerator, denominator: denominator) {
            setTempo(bpm)
        }
    }

    private func tick() {
        var note = BTNote()
        while btOutput(player.handle, &note) {
            if output != 0 && btSend(outPort, output, note) != noErr {
                output = 0
                error = "MIDI output disconnected."
            }
        }
        let now = ProcessInfo.processInfo.systemUptime
        let interval = state == 0 ? 1.0 / 30 : 1.0 / 60
        if now - lastFrame >= interval { lastFrame = now; update() }
    }

    private func update() {
        let p = player.handle
        let s = btPoll(p)
        let nextID = String(cString: s.id)
        lastState = Int(s.state)
        if state != lastState {
            state = lastState
            status = ["Ready", "Intro", "Playing", "Fill", "Moving on", "Ending"][state]
        }
        if part != Int(s.part) { part = Int(s.part) }
        let nextFeedback = SwitchFeedback(s.feedback)
        if feedback != nextFeedback { feedback = nextFeedback }
        if tempo != Double(s.tempo) { tempo = Double(s.tempo) }
        if tempoCustomized != s.tempoCustomized { tempoCustomized = s.tempoCustomized }
        if phase != Double(s.phase) { phase = Double(s.phase) }
        let count = state == 3 && s.fill >= 0 && s.fills > 0 ? "\(s.fill + 1) of \(s.fills)" : ""
        if fillCount != count { fillCount = count }
        let queued = String(cString: s.pending)
        if pending != queued { pending = queued }
        let changed = id != nextID
        if changed {
            if !id.isEmpty && beats.contains(where: { $0.id == nextID }) {
                UserDefaults.standard.set(nextID, forKey: "beat")
            }
            if state == 0 { taps = TapTempo() }
            id = nextID
            title = beatTitle(String(cString: s.name))
            credit = [String(cString: s.author), String(cString: s.license)]
                .filter { !$0.isEmpty }.joined(separator: " · ")
            numerator = Int(s.numerator)
            denominator = Int(s.denominator)
            hasBreak = s.hasBreak
            parts = (0..<s.count).map { String(cString: btPart(p, $0)) }
        }
        var dot = BTDot()
        var nextDots: [Dot] = []
        while btDot(p, Int32(nextDots.count), &dot) { nextDots.append(Dot(dot)) }
        if dots != nextDots { dots = nextDots }
    }
}
