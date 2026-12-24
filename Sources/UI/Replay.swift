import SwiftUI
import simd

/// Playback state and orbit camera for the mission replay.
final class ReplayControl: ObservableObject {
    static let speeds: [Float] = [1, 5, 10, 20, 40]
    @Published var time: Float = 0
    @Published var playing = true
    @Published var speed: Float = 5
    @Published var follow = true
    let game: Game
    var log: FlightLog { game.log }
    var length: Float { max(1, log.length) }
    var yaw: Float = 0.7, pitch: Float = 0.62, zoom: Float = 1
    var touched = false                 // stops the idle camera drift once the player takes over
    private let center: V3, radius: Float
    private var focus: V3

    init(_ g: Game) {
        game = g
        let e = g.log.extent
        center = V3(e.center.x, g.terrain.surface(e.center.x, e.center.z), e.center.z); radius = e.radius; focus = g.log.sample(0)?.pos ?? center
    }
    func advance(_ dt: Float) {
        if playing {
            time = min(length, time + dt * speed)
            if time >= length { playing = false }
        }
        if !touched { yaw += dt * 0.05 }
        let want = follow ? (log.sample(time)?.pos ?? center) : center
        focus += (want - focus) * min(1, dt * 6)
    }
    func toggle() { if !playing && time >= length { time = 0 }; playing.toggle() }
    func cycleSpeed() { let s = ReplayControl.speeds; speed = s[((s.firstIndex(of: speed) ?? 0) + 1) % s.count] }

    func camera(_ aspect: Float) -> Camera {
        var c = Camera(); c.aspect = aspect; c.tanY = 0.42
        let dist = (follow ? 3200 : radius * 2.3) / zoom
        let off = V3(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch)) * dist
        c.pos = focus + off
        c.pos.y = max(c.pos.y, game.terrain.surface(c.pos) + 60)
        c.rot = Camera.look(focus - c.pos)
        return c
    }
}

struct ReplayPanel: View {
    @ObservedObject var control: ReplayControl
    let close: () -> Void
    @State private var last = CGSize.zero
    @State private var pinch: CGFloat = 1

    var body: some View {
        ZStack {
            Color.white.opacity(0.001).ignoresSafeArea()
                .gesture(DragGesture(minimumDistance: 2).onChanged { v in
                    control.touched = true
                    control.yaw -= Float(v.translation.width - last.width) * 0.006
                    control.pitch = clamp(control.pitch + Float(v.translation.height - last.height) * 0.006, 0.12, 1.45)
                    last = v.translation
                }.onEnded { _ in last = .zero })
                .simultaneousGesture(MagnificationGesture().onChanged { m in
                    control.touched = true
                    control.zoom = clamp(control.zoom * Float(m / pinch), 0.5, 8); pinch = m
                }.onEnded { _ in pinch = 1 })
            VStack {
                HStack(alignment: .top) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("MISSION REPLAY").font(.system(size: 20, weight: .black)).foregroundColor(cream)
                        Text(control.game.stage.name).font(menlo(12)).foregroundColor(accent)
                    }.allowsHitTesting(false)
                    Spacer()
                    Btn(control.follow ? "WHOLE MAP" : "FOLLOW JET", width: 120) { control.follow.toggle(); control.zoom = 1 }
                    Btn("DONE", primary: true, width: 80, action: close)
                }.padding(.horizontal, 12)
                Spacer()
                HStack(spacing: 12) {
                    Btn(control.playing ? "PAUSE" : "PLAY", primary: true, width: 80) { control.toggle() }
                    Btn("x\(Int(control.speed))", width: 56) { control.cycleSpeed() }
                    Slider(value: Binding(get: { control.time }, set: { control.time = $0; control.playing = false }), in: 0...control.length).tint(accent)
                        .accessibilityLabel("Mission time")
                    Text("\(clock(control.time)) / \(clock(control.length))").font(menlo(12)).foregroundColor(cream)
                }.padding(.horizontal, 12).padding(.vertical, 6).background(ink.opacity(0.75))
            }.padding(.vertical, 12)
        }
    }
    private func clock(_ t: Float) -> String { String(format: "%d:%02d", Int(t) / 60, Int(t) % 60) }
}
