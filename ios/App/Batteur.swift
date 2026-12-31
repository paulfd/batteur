import SwiftUI
import UniformTypeIdentifiers

@main struct BatteurApp: App {
    @State private var session = Session()

    var body: some Scene {
        WindowGroup {
            Stage(session: session)
                .preferredColorScheme(.dark)
                .tint(.ink)
                .font(.instrument(16))
                .foregroundStyle(Color.ink)
                .task { session.startAudio() }
                .alert("Batteur", isPresented: Binding(get: { session.error != nil },
                    set: { if !$0 { session.error = nil } })) {
                    Button("OK") { session.error = nil }
                } message: { Text(session.error ?? "") }
        }
    }
}

extension Color {
    init(rgb: UInt32) {
        let components = rgbComponents(rgb)
        self.init(red: components.red, green: components.green, blue: components.blue)
    }
    static let navy = Color(rgb: 0x12263a)
    static let ink = Color(rgb: 0xeef3f7)
    static let edge = Color(rgb: 0x5b7590)
    static let band = Color(rgb: 0x1a3148)
    static let mintDrum = Color(rgb: 0x6fc3b2)
    static let raised = Color(rgb: 0x23415c)
    static let groove = Color(rgb: 0x32506c)
    static let soft = Color(rgb: 0xa3b7ca)
    static let gold = Color(rgb: 0xf2c14e)
    static let sky = Color(rgb: 0x8ab8ff)
    static let coral = Color(rgb: 0xff7a59)
}

extension Font {
    static func instrument(_ size: CGFloat, strong: Bool = false) -> Font {
        .custom(strong ? "InstrumentSans-SemiBold" : "InstrumentSans-Regular",
                size: size, relativeTo: .body)
    }
}

struct Outline: ButtonStyle {
    var inset: CGFloat = 12
    var minHeight: CGFloat = 42

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.instrument(16, strong: true))
            .lineLimit(1)
            .minimumScaleFactor(0.8)
            .padding(.horizontal, inset)
            .frame(minHeight: minHeight)
            .background(configuration.isPressed ? Color.raised : .clear, in: RoundedRectangle(cornerRadius: 8))
            .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(Color.edge))
            .contentShape(Rectangle())
    }
}

struct Library: View {
    let session: Session
    var sidebar = false
    var selected: () -> Void
    @State private var query = ""
    @State private var searching = false
    @State private var importing = false

    var body: some View {
        let filtered = session.beats.filter {
            query.isEmpty || $0.name.localizedCaseInsensitiveContains(query) ||
                $0.family.localizedCaseInsensitiveContains(query)
        }
        let families = Dictionary(grouping: filtered, by: \.family)
        VStack(spacing: 8) {
            HStack(spacing: 4) {
                Text("Beats").font(.instrument(18, strong: true))
                Spacer()
                Button("Search", systemImage: "magnifyingglass") {
                    searching.toggle()
                    if !searching { query = "" }
                }.frame(width: 44, height: 44)
                Button("Import beat", systemImage: "folder") { importing = true }
                    .frame(width: 44, height: 44)
                if sidebar {
                    Text("bpm").foregroundStyle(Color.soft)
                } else {
                    Button("Close", action: selected).buttonStyle(Outline())
                }
            }
            .labelStyle(.iconOnly)
            .padding(.horizontal, 10)
            if searching {
                TextField("Search beats or styles", text: $query)
                    .textFieldStyle(.roundedBorder)
                    .submitLabel(.search)
            }
            ScrollViewReader { reader in
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 0) {
                        ForEach(families.keys.sorted(), id: \.self) { family in
                            Text(family)
                                .font(.instrument(15, strong: true)).foregroundStyle(Color.soft)
                                .padding(.horizontal, 10).padding(.bottom, 4)
                                .accessibilityAddTraits(.isHeader)
                            ForEach(families[family] ?? []) { beat in
                                row(beat).id(beat.id)
                            }
                            Color.clear.frame(height: 16)
                        }
                        if filtered.isEmpty { Text("No matching beats").padding() }
                    }
                }
                .onAppear { reader.scrollTo(session.id, anchor: .center) }
                .scrollDismissesKeyboard(.interactively)
            }
        }
        .padding(sidebar ? 0 : 16)
        .background(Color.navy.ignoresSafeArea())
        .fileImporter(isPresented: $importing, allowedContentTypes: [.json,
            UTType(filenameExtension: "sty") ?? .data, UTType(filenameExtension: "prs") ?? .data]) {
            result in
            do {
                let url = try result.get()
                session.select(url.path, external: url)
                selected()
            } catch { session.error = error.localizedDescription }
        }
    }

    private func row(_ beat: Beat) -> some View {
        let current = beat.id == session.id
        let next = beat.id == session.pending
        let meter = "\(beat.numerator)/\(beat.denominator)"
        let details = meter == "4/4" || beat.name.hasSuffix(meter) ? "\(beat.bpm)" : "\(meter) at \(beat.bpm)"
        return Button {
            session.select(beat.id)
            selected()
        } label: {
            HStack(spacing: 8) {
                Text(beat.name).multilineTextAlignment(.leading)
                Spacer(minLength: 0)
                Text(next ? "Next" : details)
                    .foregroundStyle(next ? Color.gold : (current ? .navy : .soft))
                    .monospacedDigit().fixedSize()
            }
            .foregroundStyle(current ? Color.navy : .ink)
            .font(.instrument(16, strong: current))
            .padding(.horizontal, 10).frame(minHeight: 44)
            .background(current ? Color.ink : .clear, in: RoundedRectangle(cornerRadius: 6))
            .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(next ? Color.gold : .clear))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(current ? .isSelected : [])
    }
}
