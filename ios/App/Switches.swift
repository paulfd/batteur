import SwiftUI

struct Switches: View {
    let session: Session
    let pads: PadLayout
    let height: CGFloat
    private var columns: Bool { pads.columns }

    var body: some View {
        GeometryReader { proxy in
            let width = pads.auxiliary
            let compact = width < (columns ? 120 : 100)
            let mainTitle = session.feedback.releaseTitle ?? (session.state == 0 ? "Start" : "Fill")
            HStack(spacing: pads.gap) {
                Pedal(session: session, key: 12, label: mainTitle) {
                    mainLabel(compact: compact)
                }
                .frame(width: pads.main)
                auxiliary("Accent", hint: "Play a crash on top", key: 18, compact: compact).frame(width: width)
                if session.hasBreak {
                    auxiliary("Break", hint: "Play the break", key: 16, compact: compact).frame(width: width)
                }
            }
            .frame(height: proxy.size.height)
            .disabled(session.kit.isEmpty)
        }
        .frame(height: height > 0 ? height : nil)
    }

    private func mainLabel(compact: Bool) -> some View {
        let feedback = session.feedback
        let hint = feedback.hint ?? (session.kit.isEmpty ? "Loading the drums" : "Press to play the intro")
        // Keep the gesture attached to one view while the prompts change.
        return ZStack(alignment: .leading) {
            if session.state == 0 || feedback.releaseTitle != nil {
                VStack(alignment: .leading, spacing: 3) {
                    Text(feedback.releaseTitle ?? "Start")
                        .font(.instrument(compact ? 21 : 26, strong: true))
                        .lineLimit(2).minimumScaleFactor(0.7)
                    Spacer(minLength: 0)
                    Text(hint).font(.instrument(15)).lineLimit(2).minimumScaleFactor(0.8)
                }
                .padding(.horizontal, compact ? 12 : 18).padding(.vertical, 12)
            } else {
                let layout = columns ? AnyLayout(HStackLayout(spacing: 8)) : AnyLayout(VStackLayout(spacing: 2))
                layout {
                    legend("Press", "Fill", recognized: session.state == 3, compact: compact)
                    if let action = feedback.holdLegend {
                        legend("Hold", action, recognized: session.state == 4, compact: compact)
                    }
                    legend("Press twice", "End", recognized: session.state == 5, compact: compact)
                }.padding(compact ? 5 : 10)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
        .foregroundStyle(Color.navy)
        .background(alignment: .leading) {
            GeometryReader { proxy in
                feedback.sweepColor.frame(width: proxy.size.width * feedback.sweep)
            }
        }
    }

    private func legend(_ action: String, _ result: String, recognized: Bool, compact: Bool) -> some View {
        let layout = columns ? AnyLayout(VStackLayout(alignment: .leading, spacing: 3))
                             : AnyLayout(HStackLayout(spacing: 3))
        return layout {
            Text(action).font(.instrument(compact ? 14 : 15))
            if !columns { Spacer(minLength: 0) }
            Text(result).font(.instrument(columns ? 21 : (compact ? 15 : 16), strong: true))
        }
        .lineLimit(1).minimumScaleFactor(0.75)
        .padding(.horizontal, compact ? 4 : 9)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
        .foregroundStyle(recognized ? Color.ink : .navy)
        .background(recognized ? Color.navy : .clear, in: RoundedRectangle(cornerRadius: 8))
    }

    private func auxiliary(_ title: String, hint: String, key: UInt8, compact: Bool) -> some View {
        Pedal(session: session, key: key, label: title) {
            VStack(alignment: .leading, spacing: 2) {
                Text(title).font(.instrument(compact ? 20 : 26, strong: true))
                    .lineLimit(1).minimumScaleFactor(0.7)
                Spacer(minLength: 0)
                Text(hint).font(.instrument(compact ? 14 : 15))
                    .lineLimit(3).minimumScaleFactor(0.8)
            }
            .padding(.horizontal, compact ? 7 : 14).padding(.vertical, 12)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
        }
    }
}

// Send both edges, including release on cancellation. The engine times gestures
// in audio frames so a finger, keyboard and MIDI pedal all behave alike.
private struct Pedal<Content: View>: View {
    let session: Session
    let key: UInt8
    let label: String
    @ViewBuilder let content: () -> Content
    @GestureState private var down = false
    @State private var sent = false
    @Environment(\.scenePhase) private var scene

    var body: some View {
        let feedback = session.feedback
        let pressed = down || (key == 12 && feedback.held)
        let mainColor = feedback.releaseTitle != nil ? feedback.tierColor :
            (pressed && !feedback.canMove ? Color(rgb: 0xc9d6e2) : Color.ink)
        content()
            .background(key == 12 ? mainColor : (pressed ? Color.edge : .raised))
            .clipShape(RoundedRectangle(cornerRadius: 12))
            .contentShape(Rectangle())
            .gesture(DragGesture(minimumDistance: 0)
                .updating($down) { _, value, _ in value = true }
                .onChanged { _ in
                    if !sent { sent = true; session.note(key, 110) }
                }
                .onEnded { _ in release() })
            .onChange(of: down) { _, held in if !held { release() } }
            .onChange(of: scene) { _, phase in if phase != .active { release() } }
            .onDisappear { release() }
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(label)
            .accessibilityHint(key == 12 ? (feedback.hint ?? "") : "")
            .accessibilityAddTraits(.isButton)
            .accessibilityAction { session.press(key == 12 ? (session.state == 0 ? 13 : 15) : key) }
            .accessibilityActions {
                if key == 12 {
                    if session.state == 0 {
                        Button("Skip intro") { session.press(14) }
                    } else {
                        if session.parts.count > 1 {
                            Button("Next part") { session.press(17) }
                        }
                        Button("Ending") { session.press(19) }
                    }
                }
            }
    }

    private func release() {
        if sent { sent = false; session.note(key, 0) }
    }
}
