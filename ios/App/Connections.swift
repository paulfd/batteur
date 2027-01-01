import AVKit
import CoreAudioKit
import CoreMIDI
import CoreTransferable
import SwiftUI
import UniformTypeIdentifiers

struct RoutePicker: UIViewRepresentable {
    func makeUIView(context: Context) -> AVRoutePickerView {
        let picker = AVRoutePickerView()
        picker.tintColor = .white
        picker.activeTintColor = .systemYellow
        picker.accessibilityLabel = "Audio output"
        return picker
    }
    func updateUIView(_ uiView: AVRoutePickerView, context: Context) {}
}

struct BluetoothBrowser: UIViewControllerRepresentable {
    func makeUIViewController(context: Context) -> UINavigationController {
        UINavigationController(rootViewController: CABTMIDICentralViewController())
    }
    func updateUIViewController(_ uiViewController: UINavigationController, context: Context) {}
}

private struct BuiltInKits: Transferable {
    static var transferRepresentation: some TransferRepresentation {
        DataRepresentation(exportedContentType: .zip) { (_: BuiltInKits) in
            try await Task.detached(priority: .userInitiated) {
                guard let root = Bundle.main.resourceURL else { throw CocoaError(.fileReadNoSuchFile) }
                return try builtInKitArchive(resourceRoot: root)
            }.value
        }
    }
}

// Keep the exporter on a persistent view after the drum kit menu closes.
private struct KitExporter: ViewModifier {
    @Binding var presented: Bool
    @State private var failure: String?

    func body(content: Content) -> some View {
        content
            .fileExporter(isPresented: $presented, item: BuiltInKits(), contentTypes: [.zip],
                          defaultFilename: "Batteur Tiny Kits") { result in
                if case .failure(let error) = result { failure = error.localizedDescription }
            }
            .alert("Couldn’t export drum kits", isPresented: Binding(
                get: { failure != nil }, set: { if !$0 { failure = nil } }
            )) {
                Button("OK") { failure = nil }
            } message: { Text(failure ?? "") }
    }
}

struct DrumKitPicker: View {
    @Bindable var session: Session
    @State private var importing = false
    @State private var exporting = false
    @State private var folder = false
    @State private var removing: ImportedKit?

    private func option(_ title: String, id: String) -> some View {
        Button {
            session.chooseKit(id)
        } label: {
            if id == session.kit {
                Label(title, systemImage: "checkmark")
            } else {
                Text(title)
            }
        }
    }

    var body: some View {
        let inactive = session.importedKits.filter { $0.id.uuidString != session.kit }
        VStack(alignment: .leading, spacing: 8) {
            Text("Drum kit").foregroundStyle(Color.soft)
            Menu {
                ForEach(session.kits, id: \.self) { kit in
                    option("Tiny \(kit)", id: kit)
                }
                if !session.importedKits.isEmpty {
                    Section("Imported") {
                        ForEach(session.importedKits) { kit in
                            option(kit.name, id: kit.id.uuidString)
                        }
                    }
                }
                Divider()
                Button("Import SFZ File…", systemImage: "doc.badge.plus") {
                    folder = false
                    importing = true
                }
                Button("Import SFZ Folder…", systemImage: "folder.badge.plus") {
                    folder = true
                    importing = true
                }
                Button("Export Built-In Kits…", systemImage: "square.and.arrow.up") {
                    exporting = true
                }
                if !inactive.isEmpty {
                    Menu("Remove Imported Kit", systemImage: "trash") {
                        ForEach(inactive) { kit in
                            Button(kit.name) { removing = kit }
                        }
                    }
                }
            } label: {
                HStack(spacing: 4) {
                    Text(session.kitLabel)
                        .lineLimit(1).minimumScaleFactor(0.75)
                    Spacer(minLength: 0)
                    if session.loading {
                        ProgressView().accessibilityLabel("Loading drums")
                    } else {
                        Image(systemName: "chevron.down").font(.caption)
                    }
                }
                .padding(.horizontal, 12).frame(minHeight: 46)
                .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(Color.edge))
                .contentShape(Rectangle())
            }
            .disabled(session.loading)
            .accessibilityLabel("Drum kit")
            .accessibilityValue(session.loading ? "Loading" : session.kitLabel)
        }
        .font(.instrument(17, strong: true))
        .modifier(KitExporter(presented: $exporting))
        .fileImporter(isPresented: $importing, allowedContentTypes: folder ? [.folder] :
            [UTType(filenameExtension: "sfz") ?? .data]) { result in
            switch result {
            case .success(let url): session.openSFZ(SFZSource(url: url, isFolder: folder))
            case .failure(let error): session.kitError = error.localizedDescription
            }
        }
        .sheet(item: $session.instrumentChoices) { choices in
            NavigationStack {
                List(choices.files, id: \.self) { file in
                    Button(file) {
                        session.instrumentChoices = nil
                        session.importSFZ(choices.source, file: file)
                    }
                }
                .navigationTitle("Choose an SFZ")
                .toolbar {
                    ToolbarItem(placement: .cancellationAction) {
                        Button("Cancel") { session.instrumentChoices = nil }
                    }
                }
            }
        }
        .alert("Couldn’t load drum kit", isPresented: Binding(
            get: { session.kitError != nil }, set: { if !$0 { session.kitError = nil } }
        )) {
            Button("OK") { session.kitError = nil }
        } message: { Text(session.kitError ?? "") }
        .confirmationDialog("Remove \(removing?.name ?? "kit") from Batteur?", isPresented: Binding(
            get: { removing != nil }, set: { if !$0 { removing = nil } }
        ), titleVisibility: .visible, presenting: removing) { kit in
            Button("Remove", role: .destructive) { session.removeKit(kit) }
        } message: { _ in
            Text("The original files will stay in Files.")
        }
    }
}

struct Connections: View {
    @Bindable var session: Session
    let showsKit: Bool
    @Environment(\.dismiss) private var dismiss
    @State private var pairing = false
    @State private var exporting = false

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 16) {
                    if showsKit {
                        DrumKitPicker(session: session)
                        Divider()
                    }
                    audioOutput
                    Divider()
                    midi
                    Divider()
                    assignments
                    Divider()
                    NavigationLink("About and credits") {
                        ScrollView { credits.padding() }.navigationTitle("About and credits")
                    }
                }
                .padding(20)
            }
            #if targetEnvironment(simulator)
            .defaultScrollAnchor(ProcessInfo.processInfo.arguments.contains("showMIDISliders") ? .bottom : nil)
            #endif
            .background(Color.navy.ignoresSafeArea())
            .navigationTitle("Audio & MIDI")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { Button("Done") { dismiss() } }
            .sheet(isPresented: $pairing, onDismiss: session.refreshMIDI) {
                BluetoothBrowser().presentationDragIndicator(.visible)
            }
        }
    }

    private var audioOutput: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Audio output").font(.instrument(20, strong: true)).accessibilityAddTraits(.isHeader)
            HStack {
                Label(session.route.isEmpty ? "Choose output" : session.route, systemImage: "speaker.wave.2")
                Spacer()
                RoutePicker().frame(width: 44, height: 44)
            }
            .padding(.leading, 14).padding(.trailing, 4)
            .background(Color.band, in: RoundedRectangle(cornerRadius: 12))
            Text("Pair Bluetooth speakers or headphones in Settings first. Use a wired output for the lowest latency.")
                .foregroundStyle(Color.soft)
            Button("Restart audio") { session.restartAudio() }.frame(minHeight: 44)
        }
    }

    private var midi: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text("MIDI").font(.instrument(20, strong: true)).accessibilityAddTraits(.isHeader)
                Spacer()
                Button("Pair Bluetooth MIDI") { pairing = true }.buttonStyle(Outline())
            }
            VStack(spacing: 0) {
                LabeledContent("Input") {
                    Picker("Input", selection: $session.input) {
                        Text("Off").tag(MIDIEndpointRef(0))
                        ForEach(session.inputs) { Text($0.name).tag($0.id) }
                    }.labelsHidden()
                }.frame(minHeight: 48)
                Divider()
                LabeledContent("Output") {
                    Picker("Output", selection: $session.output) {
                        Text("Off").tag(MIDIEndpointRef(0))
                        ForEach(session.outputs) { Text($0.name).tag($0.id) }
                    }.labelsHidden()
                }.frame(minHeight: 48)
            }
            .padding(.horizontal, 14)
            .background(Color.band, in: RoundedRectangle(cornerRadius: 12))
            Button("Refresh devices") { session.refreshMIDI() }.frame(minHeight: 44)
        }
    }

    private var assignments: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("MIDI assignments").font(.instrument(20, strong: true)).accessibilityAddTraits(.isHeader)
            Text(session.input == 0 ? "Choose a MIDI input above to receive notes and pedals." :
                    (session.lastMessage.isEmpty ? "Waiting for a message." : "Last message: " + session.lastMessage))
            ForEach(PedalAction.allCases, id: \.self) { action in
                Divider()
                mappingRow(action)
            }
            Text("A slider follows an expression pedal, a wheel or a knob between the two positions you choose.")
                .foregroundStyle(Color.soft)
            Text("Use a momentary pedal so it sends both press and release. Drum output uses channel 10.")
                .foregroundStyle(Color.soft)
            Text("MIDI notes 12–20 have built-in shortcuts. For example, 12 operates the main switch and 20 stops playback immediately. Assigning a note overrides its shortcut on that channel.")
                .foregroundStyle(Color.soft)
        }
        .onDisappear { session.learning = nil }
    }

    private func learnPrompt(_ action: PedalAction) -> String {
        if session.input != 0 {
            return action.slider == nil ? "Press your pedal or key…" : "Move your pedal, wheel or knob…"
        }
        return session.inputs.isEmpty ? "Connect a device, then refresh devices above." : "Select an input above to continue."
    }

    private func mappingRow(_ action: PedalAction) -> some View {
        let active = session.learning == action
        let input = session.pedalMap.mappings[action]
        return VStack(alignment: .leading, spacing: 4) {
            assignment(action, active: active, input: input)
            if action.slider != nil && !active && input != nil { range(action) }
        }
    }

    // The positions of the slider at both ends of its controller.
    private func range(_ action: PedalAction) -> some View {
        let range = session.pedalMap.range(action)
        return HStack(spacing: 4) {
            Text("From").accessibilityHidden(true)
            percentage("\(action.rawValue), from", value: range.from) {
                session.setRange(action, SliderRange(from: $0, to: range.to))
            }
            Text("to").accessibilityHidden(true)
            percentage("\(action.rawValue), to", value: range.to) {
                session.setRange(action, SliderRange(from: range.from, to: $0))
            }
        }
        .font(.instrument(14)).foregroundStyle(Color.soft)
    }

    private func percentage(_ label: String, value: Int, set: @escaping (Int) -> Void) -> some View {
        Picker(label, selection: Binding(get: { value }, set: set)) {
            ForEach(Array(stride(from: -100, through: 100, by: 10)), id: \.self) { value in
                Text(value == 0 ? "0%" : "\(value < 0 ? "−" : "+")\(abs(value))%").tag(value)
            }
        }
        .pickerStyle(.menu).labelsHidden().fixedSize().frame(minHeight: 44)
    }

    private func assignment(_ action: PedalAction, active: Bool, input: PedalInput?) -> some View {
        HStack {
            VStack(alignment: .leading, spacing: 4) {
                Text(action.rawValue).font(.instrument(16, strong: true))
                Text(active ? learnPrompt(action) : input?.description ?? "Not set")
                    .font(.instrument(14)).foregroundStyle(active ? Color.gold : .soft)
            }
            Spacer()
            Button(active ? "Cancel" : "Learn") {
                session.learning = active ? nil : action
            }
            if !active && input != nil {
                Button("Clear") { session.map(action, to: nil) }
            }
        }.buttonStyle(Outline(inset: 10))
    }

    private var credits: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text("A drummer that follows your lead.").font(.instrument(22, strong: true))
            Text("Batteur by Paul Ferrand and contributors · sfizz by the SFZTools contributors")
            Link("Privacy policy", destination: URL(string: "https://paulfd.github.io/batteur/ios/privacy.html")!)
            Link("Support", destination: URL(string: "https://paulfd.github.io/batteur/ios/support.html")!)
            if !session.credit.isEmpty { Text(session.credit) }
            Link("AVL Drumkits by Glen MacArthur · CC BY-SA 3.0",
                 destination: URL(string: "https://creativecommons.org/licenses/by-sa/3.0/")!)
            Text("Balanced editions with adjusted mixes, reduced sample sets and FLAC encoding.")
            Button("Export Built-In Kits…", systemImage: "square.and.arrow.up") { exporting = true }
                .modifier(KitExporter(presented: $exporting))
            Text("Save all four SFZ kits, their samples and license notices as a ZIP in Files.")
                .font(.footnote).foregroundStyle(Color.soft)
            Link("Funk 95 B · Groove MIDI Dataset, Drummer 8 · Google LLC",
                 destination: URL(string: "https://magenta.tensorflow.org/datasets/groove")!)
            Text("Adapted for Funk with timing edits, three parts, intro, fills and ending.")
            Link("Creative Commons Attribution 4.0",
                 destination: URL(string: "https://creativecommons.org/licenses/by/4.0/")!)
            NavigationLink("Licenses") { Notices() }
        }
    }
}

struct Notices: View {
    var body: some View {
        ScrollView {
            ForEach(["Batteur.txt", "sfizz.txt", "kits/README.md", "kits/LICENSE-AVL-Drumkits.txt",
                     "OFL-instrument-sans.txt", "ThirdParty.txt"], id: \.self) { file in
                if let url = Bundle.main.resourceURL?.appendingPathComponent(file),
                   let notice = try? String(contentsOf: url, encoding: .utf8) {
                    Text(verbatim: notice).font(.footnote).padding()
                }
            }
        }.navigationTitle("Licenses")
    }
}
