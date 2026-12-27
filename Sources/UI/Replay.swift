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
    private var back: Float = 3200          // how far the camera sits from the jet it follows

    init(_ g: Game) {
        game = g
        let e = g.log.extent
        center = V3(e.center.x, g.terrain.surface(e.center.x, e.center.z), e.center.z); radius = e.radius; focus = g.log.sample(0)?.pos ?? center
    }
    /// Moves the replay on and returns the explosions that went off meanwhile, for the speakers.
    func advance(_ dt: Float, ear: V3) -> [(level: Float, pitch: Float, far: Float)] {
        var bangs: [(level: Float, pitch: Float, far: Float)] = []
        if playing {
            let was = time
            time = min(length, time + dt * speed)
            bangs = log.bangs(from: was, to: time, ear: ear)
            if time >= length { playing = false }
        }
        if !touched { yaw += dt * 0.05 }
        var want = follow ? (log.sample(time)?.pos ?? center) : center, far: Float = 3200
        // Pull back while the nuclear blast spreads, to take in the whole ball and the jet running from it.
        if let b = log.fireball(time, linger: 1.2 + speed * 0.35) {
            far = max(far, (b.radius + distance(want, b.pos) * 0.5) * 2.1); want = follow ? (want + b.pos) / 2 : b.pos
        }
        back += (far - back) * min(1, dt * 4)
        focus += (want - focus) * min(1, dt * 6)
        return bangs
    }
    func toggle() { if !playing && time >= length { time = 0 }; playing.toggle() }
    func cycleSpeed() { let s = ReplayControl.speeds; speed = s[((s.firstIndex(of: speed) ?? 0) + 1) % s.count] }

    func camera(_ aspect: Float) -> Camera {
        var c = Camera(); c.aspect = aspect; c.tanY = 0.42
        let dist = (follow ? back : max(back, radius * 2.3)) / zoom
        let off = V3(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch)) * dist
        c.pos = focus + off
        c.pos.y = max(c.pos.y, game.terrain.surface(c.pos) + 60)
        c.rot = Camera.look(focus - c.pos)
        return c
    }
}

struct ReplayPanel: View {
    @ObservedObject var control: ReplayControl
    @ObservedObject var model: GameModel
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
                    Btn(control.follow ? "WHOLE MAP" : "FOLLOW JET", .follow, width: 120) { control.follow.toggle(); control.zoom = 1 }
                    Btn(control.game.survival ? "SCORES" : "RESULTS", .done, width: 92) { model.closeReplay() }
                }.padding(.horizontal, 12)
                HStack(alignment: .top) {
                    summary.allowsHitTesting(false)
                    Spacer()
                    VStack(spacing: 8) {
                        if model.canContinue { Btn("NEXT MISSION", .next, primary: true, width: 150) { model.nextSortie() } }
                        Btn(control.game.outcome == .success ? "FLY AGAIN" : "TRY AGAIN", .again, primary: !model.canContinue, width: 150) { model.start() }
                        Btn("MAIN MENU", .quit, width: 150) { model.toMenu() }
                    }
                }.padding(.horizontal, 12)
                Spacer()
                HStack(spacing: 12) {
                    Btn(control.playing ? "PAUSE" : "PLAY", .play, primary: true, width: 80) { control.toggle() }
                    Btn("x\(Int(control.speed))", .speed, width: 56) { control.cycleSpeed() }
                    Slider(value: Binding(get: { control.time }, set: { control.time = $0; control.playing = false }), in: 0...control.length).tint(accent)
                        .accessibilityLabel("Mission time").modifier(Ring(item: .scrub))
                    Text("\(clock(control.time)) / \(clock(control.length))").font(menlo(12)).foregroundColor(cream)
                }.padding(.horizontal, 12).padding(.vertical, 6).background(ink.opacity(0.75))
            }.padding(.vertical, 12)
        }
    }
    /// How it went, in short; the results button has the rest.
    private var summary: some View {
        let g = control.game
        return HStack(spacing: 10) {
            if !g.survival { MedalIcon(medal: g.medal, size: 34) }
            VStack(alignment: .leading, spacing: 1) {
                Text(g.survival ? "SURVIVED \(clock(g.survived))" : g.outcome == .success ? (model.campaignDone ? "CAMPAIGN WON" : "MISSION COMPLETE") : "MISSION FAILED").font(menlo(12)).foregroundColor(cream)
                Text(g.outcome == .success ? "\(g.medal.name)  \(g.rating)/100  SCORE \(String(g.score))" : "SCORE \(String(g.score))").font(menlo(11)).foregroundColor(accent)
                if model.newJet { Label("NEW JET: GHOST", systemImage: "lock.open.fill").font(menlo(11)).foregroundColor(Medal.gold.color) }
                ForEach(model.newTrophies, id: \.self) { t in Label(t.title, systemImage: t.icon).font(menlo(11)).foregroundColor(Medal.gold.color) }
            }
        }.padding(8).background(ink.opacity(0.75))
    }
    private func clock(_ t: Float) -> String { String(format: "%d:%02d", Int(t) / 60, Int(t) % 60) }
}
