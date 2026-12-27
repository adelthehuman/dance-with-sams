import simd

/// One moment of a flight, kept often enough to be played back smoothly.
struct FlightFrame { var t: Float; var pos: V3; var vel: V3 }

/// The last shot, played back in the real world after a missile has brought the jet down: from behind the battery
/// just before launch, then on the missile's tail until it hits. While it runs it stages the past in the finished
/// game itself, so everything is drawn exactly as in flight; `end` puts the game back as it was.
final class KillCam {
    static let lead: Float = 0.5, tail: Float = 1.8
    let game: Game, site: SAMSite, launch: Float, hit: Float
    private(set) var time: Float
    private let missile: Missile, close: Float, start: Float
    private var saved: Saved?
    private struct Saved {
        var time: Float, jet: Aircraft, bay: Float, missiles: [Missile], trails: [Trail], particles: [Particle], rounds: [Round], bombs: [Bomb], decoys: [Decoy], shocks: [Shock]
        var flash: Float, hitFlash: Float, shake: Float, hp: [Float], states: [SAMSite.State], dead: [Bool]
        var yaw: Float, elevation: Float, loaded: Int
    }

    /// Nil unless a missile fired the shot that ended the flight.
    init?(_ g: Game) {
        guard let m = g.killer, let k = m.track, m.path.count > 2, !g.jetPath.isEmpty else { return nil }
        game = g; missile = m; site = m.site; launch = k.born; hit = m.path.last!.t
        start = max(k.born - KillCam.lead, g.jetPath[0].t); time = start
        // From here on the camera keeps its line, or it would whip round as the two meet.
        var c = k.born
        for p in m.path where distance(p.pos, KillCam.at(g.jetPath, p.t).pos) > 220 { c = p.t }
        close = c
        saved = Saved(time: g.time, jet: g.jet, bay: g.bay, missiles: g.missiles, trails: g.trails, particles: g.particles, rounds: g.rounds, bombs: g.bombs, decoys: g.decoys, shocks: g.shocks,
                      flash: g.flash, hitFlash: g.hitFlash, shake: g.shake, hp: g.structures.map(\.hp), states: g.sams.map(\.state), dead: g.guns.map(\.dead),
                      yaw: site.radarYaw, elevation: site.elevation, loaded: site.rounds)
        g.particles = []; g.bombs = []; g.decoys = []; g.flash = 0; g.hitFlash = 0; g.shake = 0
        stage()
        for _ in 0..<40 { g.smoulder(0.17); g.stepParticles(0.17) }        // wrecks have been burning for a while
    }
    var over: Bool { time >= hit + KillCam.tail }
    var launched: Bool { time >= launch }
    var struck: Bool { time >= hit }

    /// Plays on by `dt` and returns the explosions that went off meanwhile, for the speakers.
    func advance(_ dt: Float) -> [(level: Float, pitch: Float, far: Float)] {
        guard saved != nil else { return [] }
        let was = time; time += dt
        stage()
        if was < launch && time >= launch { game.launchSmoke(site) }
        for b in game.log.blasts where b.t > was && b.t <= time && b.size > 5 { game.burst(b.pos, b.size) }
        game.smoulder(dt); game.stepParticles(dt)
        return game.log.bangs(from: was, to: time, ear: view.pos)
    }
    /// Puts the game back the way the flight left it.
    func end() {
        guard let s = saved else { return }
        saved = nil
        let g = game
        g.time = s.time; g.jet = s.jet; g.bay = s.bay; g.missiles = s.missiles; g.trails = s.trails; g.particles = s.particles; g.rounds = s.rounds; g.bombs = s.bombs; g.decoys = s.decoys; g.shocks = s.shocks
        g.flash = s.flash; g.hitFlash = s.hitFlash; g.shake = s.shake
        for i in g.structures.indices { g.structures[i].hp = s.hp[i] }
        for (i, x) in g.sams.enumerated() { x.state = s.states[i] }
        for (i, x) in g.guns.enumerated() { x.dead = s.dead[i] }
        site.radarYaw = s.yaw; site.elevation = s.elevation; site.rounds = s.loaded
        g.moveTargets()
    }

    // MARK: The past

    /// Smooth position between recorded frames, from their positions and velocities.
    static func at(_ p: [FlightFrame], _ t: Float) -> FlightFrame {
        let k = index(p.count, t) { p[$0].t }
        return k + 1 < p.count ? between(p[k], p[k + 1], t) : p[k]
    }
    private static func index(_ n: Int, _ t: Float, _ time: (Int) -> Float) -> Int {
        var a = 0, b = n - 1
        while a < b { let m = (a + b + 1) / 2; if time(m) <= t { a = m } else { b = m - 1 } }
        return a
    }
    private static func between(_ a: FlightFrame, _ b: FlightFrame, _ t: Float) -> FlightFrame {
        let h = max(b.t - a.t, 1e-4), u = clamp((t - a.t) / h, 0, 1), u2 = u * u, u3 = u2 * u
        let p = a.pos * (2 * u3 - 3 * u2 + 1) + a.vel * (h * (u3 - 2 * u2 + u)) + b.pos * (3 * u2 - 2 * u3) + b.vel * (h * (u3 - u2))
        return FlightFrame(t: t, pos: p, vel: a.vel + (b.vel - a.vel) * u)
    }
    static func at(_ p: [JetFrame], _ t: Float) -> FlightFrame {
        let k = index(p.count, t) { p[$0].t }, a = p[k], f = FlightFrame(t: a.t, pos: a.jet.pos, vel: a.jet.vel)
        guard k + 1 < p.count else { return f }
        let b = p[k + 1]; return between(f, FlightFrame(t: b.t, pos: b.jet.pos, vel: b.jet.vel), t)
    }
    var jet: FlightFrame { KillCam.at(game.jetPath, min(time, hit)) }
    var shot: FlightFrame { KillCam.at(missile.path, min(time, hit)) }

    private func stage() {
        let g = game, t = time, log = g.log
        g.time = t
        let k = KillCam.index(g.jetPath.count, t) { g.jetPath[$0].t }, a = g.jetPath[k], b = g.jetPath[min(k + 1, g.jetPath.count - 1)]
        let f = KillCam.at(g.jetPath, t)
        var j = a.jet
        j.pos = f.pos; j.vel = f.vel; j.rot = simd_slerp(a.jet.rot, b.jet.rot, clamp((t - a.t) / max(b.t - a.t, 1e-4), 0, 1)); j.alive = t < hit
        g.jet = j; g.bay = a.bay
        for i in g.structures.indices { g.structures[i].hp = t >= log.structureLost[i] ?? .infinity ? 0 : max(1, saved!.hp[i]) }
        for (i, x) in g.sams.enumerated() { x.state = t >= log.siteLost[i] ?? .infinity ? .dead : (saved!.states[i] == .dead ? .search : saved!.states[i]) }
        for (i, x) in g.guns.enumerated() { x.dead = t >= log.gunLost[i] ?? .infinity }
        g.moveTargets()
        site.radarYaw = missile.fired.yaw; site.elevation = missile.fired.elevation; site.rounds = missile.fired.rounds - (t < launch ? 0 : 1)
        g.shocks = saved!.shocks.filter { $0.born <= t }
        g.rounds = log.gunfire(t).filter { $0.pos.y > g.terrain.surface($0.pos) }.map { Round(pos: $0.pos, vel: $0.vel, age: $0.age, orange: $0.orange) }

        // Every missile in the air then, this one from its own finer record.
        g.missiles = []; g.trails = []
        func add(_ m: Missile?, _ now: V3, _ from: [(V3, Float)], _ born: Float, flying: Bool) {
            let r = Trail()
            r.points = from.filter { t - $0.1 < Trail.life }.map { Trail.Point(pos: $0.0, born: $0.1, strength: $0.1 - born < Missile.boostTime ? 1 : 0.6) }
            if flying { r.head = Trail.Point(pos: now, born: t, strength: t - born < Missile.boostTime ? 1 : 0.6) }
            if !r.points.isEmpty { g.trails.append(r) }
            if let m = m, flying { g.missiles.append(m) }
        }
        for x in log.tracks where x.kind == .missile && x !== missile.track && x.born <= t && t - (x.end ?? t) < Trail.life {
            let flying = t < x.end ?? .infinity, now = x.pos(t) ?? x.points[x.points.count - 1], before = x.pos(max(x.born, t - 0.1)) ?? now
            let count = min(x.points.count, Int((t - x.born) / FlightLog.trackStep) + 1)
            let m = Missile(site: site, aim: site.pos + V3(0, 100, 0))
            m.pos = now; m.vel = distance(now, before) > 0.5 ? (now - before) * 10 : V3(0, 45, 0); m.age = t - x.born
            add(m, now, (0..<count).map { (x.points[$0], x.born + Float($0) * FlightLog.trackStep) }, x.born, flying: flying)
        }
        if launched {
            let s = shot
            let m = Missile(site: site, aim: site.pos + V3(0, 100, 0)); m.pos = s.pos; m.vel = s.vel; m.age = t - launch
            add(m, s.pos - normalize(s.vel) * 4, missile.path.filter { $0.t < t }.map { ($0.pos - normalize($0.vel) * 4, $0.t) }, launch, flying: !struck)
        }
    }

    // MARK: Camera

    /// Where the camera is, which way it looks, and the tangent of half its vertical field of view.
    var view: (pos: V3, look: V3, tanY: Float) {
        let g = game, up = V3(0, 1, 0)
        // Low behind the battery, a little to one side, looking halfway up to the jet far beyond it.
        let far = KillCam.at(g.jetPath, launch).pos - site.pos, flat = normalize(V3(far.x, 0, far.z) + V3(1e-3, 0, 0)), rise = atan2f(far.y, max(flatLength(far), 1))
        var a = site.pos - flat * 40 + cross(flat, up) * 13 + V3(0, 5, 0)
        a.y = max(a.y, g.terrain.surface(a) + 3)
        let tilt = max(0, rise * 0.5), half = clamp(tilt + 0.16, 0.42, 0.78), lookA = flat * cosf(tilt) + up * sinf(tilt)

        // On the line from the jet through the missile, so both are always in the picture.
        let p = shot.pos, target = struck ? p : simd_mix(jet.pos, p, V3(repeating: sstep(hit - 0.3, hit, time))), line = min(time, close)
        let from = KillCam.at(missile.path, line).pos, u = normalize(KillCam.at(g.jetPath, line).pos - from)
        var b = p - u * (20 + (struck ? 85 * (1 - expf(-(time - hit) * 2.2)) : 0)) + V3(0, 4.5, 0)
        b.y = max(b.y, g.terrain.surface(b) + 3)
        let lookB = normalize(target - b)

        let k = sstep(launch + 0.35, min(launch + 1.7, hit - 0.2), time)
        return (a + (b - a) * k, normalize(lookA + (lookB - lookA) * k), lerp(tanf(half), 0.44, k))
    }
}
/// The jet as it was at one moment.
struct JetFrame { var t: Float; var jet: Aircraft; var bay: Float }
