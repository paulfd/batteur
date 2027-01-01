import SwiftUI

// Opens the sliders on the small screens. The dot tells that they have moved while they
// are hidden.
struct FeelButton: View {
    let session: Session
    @Binding var open: Bool

    var body: some View {
        Button { open.toggle() } label: {
            HStack(spacing: 5) {
                Image(systemName: "slider.horizontal.3").font(.system(size: 15))
                Text("Feel").font(.instrument(15, strong: true)).lineLimit(1)
            }
            .padding(.horizontal, 9)
            .frame(height: 34)
            .background(open ? Color.raised : .clear, in: RoundedRectangle(cornerRadius: 8))
            .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(Color.edge, lineWidth: 1))
            .overlay(alignment: .topTrailing) {
                if !session.feel.isDefault {
                    Circle().fill(Color.sky).frame(width: 8, height: 8).offset(x: 3, y: -3)
                }
            }
            .frame(minHeight: 44)
            .contentShape(Rectangle())
        }
        .fixedSize()
        .foregroundStyle(Color.ink)
        .accessibilityLabel(session.feel.isDefault ? "Feel" : "Feel, changed")
        .accessibilityValue(open ? "Expanded" : "Collapsed")
    }
}

enum FeelLayout {
    case rows // The words on each side of the sliders
    case stacked // The words below, for a narrow column
    case columns // Side by side when there isn't enough height for a slider per line
}

struct FeelSliders: View {
    let session: Session
    let arrangement: FeelLayout

    var body: some View {
        let layout = arrangement == .columns ? AnyLayout(HStackLayout(spacing: 12)) : AnyLayout(VStackLayout(spacing: arrangement == .stacked ? 7 : 0))
        layout {
            ForEach(Feel.controls, id: \.id) { control in
                let value = session.feel[keyPath: control.value]
                if arrangement == .rows {
                    HStack(spacing: 6) {
                        word(control.low, active: value < 0).frame(width: 56, alignment: .leading)
                        slider(control, height: 36)
                        word(control.high, active: value > 0).frame(width: 56, alignment: .trailing)
                    }
                } else {
                    VStack(spacing: 0) {
                        slider(control, height: arrangement == .stacked ? 24 : 28)
                        HStack(spacing: 2) {
                            word(control.low, active: value < 0)
                            Spacer(minLength: 0)
                            word(control.high, active: value > 0)
                        }
                    }
                }
            }
        }
    }

    private func word(_ text: String, active: Bool) -> some View {
        Text(text).font(.instrument(arrangement == .columns ? 13 : 15, strong: active))
            .foregroundStyle(active ? Color.ink : .soft)
            .lineLimit(1).minimumScaleFactor(0.7)
            // Shrink for lack of width only, so that all the words have the same size
            .fixedSize(horizontal: false, vertical: true)
            .accessibilityHidden(true)
    }

    private func slider(_ control: Feel.Control, height: CGFloat) -> some View {
        FeelSlider(control: control, value: Binding(
            get: { session.feel[keyPath: control.value] },
            set: { session.feel[keyPath: control.value] = $0 }))
            .frame(height: height)
    }
}

// The middle is the default.
private struct FeelSlider: View {
    let control: Feel.Control
    @Binding var value: Double
    private let thumb: CGFloat = 20

    var body: some View {
        GeometryReader { proxy in
            let width = proxy.size.width
            let middle = width / 2
            let travel = max(1, width - thumb)
            let x = middle + CGFloat(value) * travel / 2
            let y = proxy.size.height / 2
            ZStack {
                Capsule().fill(Color.groove).frame(height: 4)
                Rectangle().fill(Color.soft).frame(width: 2, height: 14)
                Rectangle().fill(Color.sky).frame(width: abs(x - middle), height: 4)
                    .position(x: (x + middle) / 2, y: y)
                Circle().fill(Color.ink).frame(width: thumb, height: thumb)
                    .position(x: x, y: y)
            }
            .contentShape(Rectangle())
            .gesture(DragGesture(minimumDistance: 0).onChanged { drag in
                value = Feel.value(at: Double((drag.location.x - thumb / 2) / travel))
            })
            .simultaneousGesture(TapGesture(count: 2).onEnded { value = 0 })
        }
        .sensoryFeedback(.selection, trigger: value == 0)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("\(control.low) to \(control.high.lowercased())")
        .accessibilityValue(Feel.description(of: value, control))
        .accessibilityAdjustableAction { direction in
            let step = direction == .increment ? 0.1 : -0.1
            value = min(1, max(-1, ((value + step) * 10).rounded() / 10))
        }
    }
}
