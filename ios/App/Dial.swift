import SwiftUI

private struct Ring {
    let name: String
    let radius: CGFloat
    let color: Color
}

private let rings = [
    Ring(name: "Cymbals", radius: 0.785, color: .gold),
    Ring(name: "Hats", radius: 0.68, color: .sky),
    Ring(name: "Toms", radius: 0.575, color: .mintDrum),
    Ring(name: "Snare", radius: 0.47, color: .white),
    Ring(name: "Kick", radius: 0.365, color: .coral)
]

struct Dial: View {
    let session: Session
    var statusBeside = false // When the dial is too small to hold it
    @Environment(\.accessibilityReduceMotion) private var calm

    var body: some View {
        let playing = session.state != 0
        GeometryReader { proxy in
            let side = min(proxy.size.width * (statusBeside ? 0.5 : 1), proxy.size.height)
            let text = statusBeside ? max(80, min(130, proxy.size.width - side - 16)) : 0
            let middle = proxy.size.width / 2 - (statusBeside ? (text + 16) / 2 : 0)
            ZStack {
                BarFace(beats: session.numerator, unit: session.denominator,
                        dots: session.dots, phase: session.phase, playing: playing, calm: calm)
                RingNames()
                    .opacity(playing ? 0 : 1)
                    .animation(calm ? nil : .linear(duration: 0.4), value: playing)
            }
            .frame(width: side, height: side)
            .position(x: middle, y: proxy.size.height / 2)
            status(side: side, width: statusBeside ? text : side * 0.29)
                .position(x: statusBeside ? middle + side / 2 + 16 + text / 2 : middle, y: proxy.size.height / 2)
        }
    }

    private func status(side: CGFloat, width: CGFloat) -> some View {
        let hint = session.feelHint
        return Text(session.kit.isEmpty ? "Loading" : session.status)
            .font(.instrument(statusBeside ? 18 : min(28, max(16, side * 0.05)), strong: true))
            .lineLimit(1).minimumScaleFactor(0.65)
            .frame(width: width, alignment: statusBeside ? .leading : .center)
            .overlay(alignment: statusBeside ? .bottomLeading : .bottom) {
                Text(session.fillCount)
                    .font(.instrument(min(17, max(statusBeside ? 15 : 12, side * 0.032))))
                    .foregroundStyle(Color.soft).fixedSize()
                    .offset(y: statusBeside ? 22 : min(22, side * 0.06))
            }
            .accessibilityValue("\(session.fillCount) \(session.numerator)/\(session.denominator)")
            .opacity(hint == nil ? 1 : 0)
            .overlay {
                if let hint {
                    Text(hint)
                        .font(.instrument(statusBeside ? 15 : min(18, max(13, side * 0.034)), strong: true))
                        .multilineTextAlignment(statusBeside ? .leading : .center)
                        .frame(width: max(84, width), alignment: statusBeside ? .leading : .center)
                        .fixedSize()
                        .background(Color.navy, in: RoundedRectangle(cornerRadius: 8))
                        .accessibilityHidden(true) // It is about what one sees
                }
            }
    }
}

private struct RingNames: View {
    var body: some View {
        Canvas { context, size in
            let r = size.width / 2
            guard r > 0 else { return }
            context.translateBy(x: r, y: r)
            let fontSize = min(0.075 * r, max(0.055 * r, 10))
            for ring in rings {
                let radius = r * ring.radius
                var angle = asin(CGFloat(0.06) / ring.radius)
                for letter in ring.name {
                    let text = Text(String(letter)).font(.custom("InstrumentSans-SemiBold", fixedSize: fontSize))
                        .foregroundColor(ring.color)
                    let glyph = context.resolve(text)
                    let advance = glyph.measure(in: size).width / radius
                    var rotated = context
                    rotated.rotate(by: .radians(Double(angle + advance / 2)))
                    rotated.draw(glyph, at: CGPoint(x: 0, y: -radius))
                    angle += advance
                }
            }
        }.accessibilityHidden(true)
    }
}

private struct BarFace: View {
    let beats: Int
    let unit: Int
    let dots: [Dot]
    let phase: Double
    let playing: Bool
    let calm: Bool

    var body: some View {
        Canvas { context, size in
            let r = size.width / 2
            guard r > 0, beats > 0 else { return }
            context.translateBy(x: r, y: r)
            for ring in rings {
                context.stroke(circle(.zero, ring.radius * r), with: .color(.band), lineWidth: 0.08 * r)
            }
            ticks(&context, radius: r)
            if playing && !calm {
                // A short, fading sector behind the hand, confined to the five tracks.
                var sector = Path()
                let end = Angle.radians((phase - 0.25) * 2 * .pi)
                let start = Angle.radians(end.radians - 0.14 * 2 * .pi)
                sector.addArc(center: .zero, radius: 0.835 * r, startAngle: start, endAngle: end, clockwise: false)
                sector.addArc(center: .zero, radius: 0.30 * r, startAngle: end, endAngle: start, clockwise: true)
                sector.closeSubpath()
                let fade = Gradient(stops: [
                    .init(color: .clear, location: 0.86),
                    .init(color: .white.opacity(0.25), location: 1)
                ])
                context.fill(sector, with: .conicGradient(fade, center: .zero, angle: end))
            }
            for dot in dots where rings.indices.contains(dot.ring) {
                draw(dot, &context, radius: r)
            }
            if playing {
                context.rotate(by: .radians(2 * .pi * phase))
                let hand = CGRect(x: -0.005 * r, y: -0.835 * r, width: 0.01 * r, height: 0.535 * r)
                context.fill(Path(hand), with: .color(.ink))
            }
        }.accessibilityHidden(true)
    }

    private func draw(_ dot: Dot, _ context: inout GraphicsContext, radius r: CGFloat) {
        let ring = rings[dot.ring]
        let radius = r * CGFloat(dot.radius + (calm ? 0 : 0.02 * dot.flash))
        let angle = CGFloat(dot.phase) * 2 * CGFloat.pi
        let point = CGPoint(x: sin(angle) * ring.radius * r, y: -cos(angle) * ring.radius * r)
        var opacity = dot.opacity
        if !playing && point.y < 0 && point.x > 0.06 * r - radius {
            // Very faint behind a name
            let width = min(0.075 * r, max(0.055 * r, 10)) * CGFloat(ring.name.count) * 0.58
            if point.x < 0.06 * r + width + radius { opacity *= 0.2 }
        }
        if dot.reach.upperBound > dot.reach.lowerBound {
            // Where the hit can be when the beat is loose
            var arc = Path()
            arc.addArc(center: .zero, radius: ring.radius * r,
                       startAngle: .radians((dot.reach.lowerBound - 0.25) * 2 * .pi),
                       endAngle: .radians((dot.reach.upperBound - 0.25) * 2 * .pi), clockwise: false)
            context.stroke(arc, with: .color(ring.color.opacity(0.4 * opacity)),
                           style: StrokeStyle(lineWidth: radius, lineCap: .round))
        }
        let shape = circle(point, radius)
        context.fill(shape, with: .color(ring.color.opacity(dot.hollow ? 0.3 * opacity : opacity)))
        if dot.hollow {
            // About to come, or added to the beat while it is stopped
            context.stroke(shape, with: .color(ring.color.opacity(opacity)), lineWidth: 0.006 * r)
        }
    }

    private func ticks(_ context: inout GraphicsContext, radius r: CGFloat) {
        let divisions = max(1, 16 / max(1, unit))
        for i in 0..<(beats * divisions) {
            let major = i.isMultiple(of: divisions)
            let turn = Double(i) / Double(beats * divisions)
            var rotated = context
            rotated.rotate(by: .radians(turn * 2 * .pi))
            let first = i == 0 // The landmark to play along
            let rect = first ? CGRect(x: -0.013*r, y: -0.915*r, width: 0.026*r, height: 0.085*r)
                : major ? CGRect(x: -0.006*r, y: -0.9*r, width: 0.012*r, height: 0.04*r)
                : CGRect(x: -0.003*r, y: -0.895*r, width: 0.006*r, height: 0.03*r)
            rotated.fill(Path(rect), with: .color(major ? .ink : .edge))
            if major {
                let angle = CGFloat(turn) * 2 * CGFloat.pi
                // Easy to read, but clear of the marks when the sliders leave little room
                let size = first ? max(min(13, r * 0.13), r * 0.095) : max(min(9, r * 0.12), r * 0.06)
                let label = Text("\(1 + i / divisions)")
                    .font(.custom("InstrumentSans-SemiBold", fixedSize: size))
                    .foregroundColor(first ? .ink : .soft)
                context.draw(label, at: CGPoint(x: sin(angle) * r * 0.96, y: -cos(angle) * r * 0.96))
            }
        }
    }

    private func circle(_ p: CGPoint, _ r: CGFloat) -> Path {
        Path(ellipseIn: CGRect(x: p.x - r, y: p.y - r, width: 2*r, height: 2*r))
    }
}
