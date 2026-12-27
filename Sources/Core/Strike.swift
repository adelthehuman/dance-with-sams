import Foundation
import simd

/// The ring a blast drives across the ground. A bomb's is a quick puff of dust; the nuclear one crosses miles.
final class Shock {
    let pos: V3, born: Float, nuclear: Bool
    var reachedJet = false, hit = false
    init(pos: V3, born: Float, nuclear: Bool) { self.pos = pos; self.born = born; self.nuclear = nuclear }
    static let bombLife: Float = 1.1, nukeLife: Float = 12
    var life: Float { nuclear ? Shock.nukeLife : Shock.bombLife }
    /// Seconds the big one takes to reach the edge of the deadly zone.
    static let reachTime: Float = { var t: Float = 0; let s = Shock(pos: V3(), born: 0, nuclear: true); while s.radius(t) < Game.safeRadius { t += 0.02 }; return t }()
    /// How far it has spread. The big one outruns sound, and any jet that is still close.
    func radius(_ t: Float) -> Float {
        let a = max(0, t - born)
        return nuclear ? 800 * a + 1800 * (1 - expf(-a / 2)) : 170 * (1 - expf(-a / 0.35))
    }
}

/// "Mission update": the last missions end with one nuclear missile against a target revealed only once the
/// others are gone. It has to be locked on first, and it is fast: the seconds it flies are all the
/// time the jet has to turn round and get away.
extension Game {
    static let firstStrike = 10                       // from this mission on
    /// The edge of the blast. Everything on the ground inside it is destroyed; beyond it the shockwave only shakes the jet.
    static let safeRadius: Float = 8400
    static let minRelease: Float = 2200
    static let lockTime: Float = 2.2, lockCone: Float = 0.45
    static let missileSpeed: Float = 560
    static func guards(_ d: Difficulty) -> Int { [4, 5, 5, 6][d.rawValue] }
    static let bombBlast: Float = 90                  // reach of an ordinary bomb

    enum StrikeCue { case tooFar, turnIn, locking, ready, tooClose }
    var strikeTarget: Structure? { stronghold.map { structures[$0] } }
    /// Revealed and still standing.
    var strikeOn: Bool { revealed && strikeTarget?.alive == true }
    var nukeInFlight: Bomb? { bombs.first { $0.nuclear } }
    /// Bombs taken aboard: never fewer than there are targets, and a single missile once the strike is on.
    var fullLoad: Int { strikeOn ? 1 : max(stage.targets, jet.kind.bombs(difficulty)) }
    var targetCount: Int { stage.targets + (stronghold == nil ? 0 : 1) }

    var strikeCue: StrikeCue? {
        guard strikeOn, bombsLeft > 0, jet.alive, let s = strikeTarget else { return nil }
        let d = s.pos - jet.pos, flat = flatLength(d)
        if flat > jet.kind.lockRange { return .tooFar }
        if flat < Game.minRelease { return .tooClose }
        if acosf(clamp(dot(normalize(d), jet.fwd), -1, 1)) > Game.lockCone { return .turnIn }
        return seeker >= 1 ? .ready : .locking
    }
    /// The seeker needs the target near the nose for a moment. Looking away undoes it quickly.
    func stepSeeker(_ dt: Float) {
        switch strikeCue {
        case .locking: seeker = min(1, seeker + dt / Game.lockTime)
        case .ready: break
        default: seeker = max(0, seeker - dt * 1.5)
        }
    }

    /// Where the hidden target and its guards stand. Uses its own random numbers, so the rest of the layout is unchanged.
    static func placeStrike(_ n: Int, seed: Int, map: MapKind, avoiding: [SIMD2<Float>], heading: Float, layout: Int, id: Int) -> (at: SIMD2<Float>, sites: [SIMD2<Float>]) {
        var r = RNG(id * 9973 + 131 + layout * 32452843)
        for _ in 0..<8 { _ = r.next() }
        let base = SIMD2<Float>(0, Airbase.z), out = SIMD2<Float>(sinf(heading), -cosf(heading))
        func ground(_ p: SIMD2<Float>) -> Float { Terrain.natural(p.x, p.y, seed: seed, map: map) }
        var fallback: (SIMD2<Float>, [SIMD2<Float>]) = ([-6500, -3500], [])
        for round in 0..<400 {
            let ease = 1 - Float(round) / 800, a = r.f(0, 2 * .pi), d = r.f(6000, 8800), p = SIMD2<Float>(sinf(a), cosf(a)) * d
            let h = ground(p)
            guard h > 12, h < 330 + Float(round), simd_distance(p, base) > SAMSite.launchRange + 2900,
                  simd_dot(p / d, out) < 0.8, avoiding.allSatisfy({ simd_distance($0, p) > 3000 * ease }) else { continue }
            var ring: [SIMD2<Float>] = []
            for _ in 0..<200 where ring.count < n {
                let b = r.f(0, 2 * .pi), q = p + SIMD2<Float>(sinf(b), cosf(b)) * r.f(1100, 2800), g = ground(q)
                if g > 12, g < 420 + Float(round), ring.allSatisfy({ simd_distance($0, q) > 1300 * ease }), avoiding.allSatisfy({ simd_distance($0, q) > 1000 }) { ring.append(q) }
            }
            if ring.count == n { return (p, ring) }
            if ring.count > fallback.1.count { fallback = (p, ring) }
        }
        return fallback
    }

    /// Flies the missile: drops clear, lights up, keeps above hills and towers, then dives onto the target.
    func flyNuke(_ b: inout Bomb, _ dt: Float) {
        guard let aim = b.aim, b.age > 0.45 else { Game.bombStep(&b.pos, &b.vel, dt); return }
        let d = aim - b.pos, flat = max(flatLength(d), 1), way = V3(d.x / flat, 0, d.z / flat)
        let burst = aim.y + Game.burstHeight, speed = min(Game.missileSpeed, length(b.vel) + 190 * dt)
        var height = burst + max(0, flat - 400) * 0.12
        if flat > 1100 { for k in 0...8 { height = max(height, terrain.surface(b.pos + way * Float(k) * 220) + 150) } }
        // From high up it flies straight down the line of sight, in the pilot's view, instead of diving out of it.
        height = max(height, b.pos.y - (b.pos.y - burst) * speed / 0.9 / max(flat - 300, speed))
        if b.age < 2.2 { height = max(height, b.pos.y + 4) }       // streaks off ahead of the jet before it noses down
        var want = way * speed
        want.y = clamp((height - b.pos.y) * 0.9, -240, 220)
        want = normalize(want) * speed
        b.vel = normalize(b.vel + (want - b.vel) * min(1, dt * 3)) * speed
        b.pos += b.vel * dt
    }
    static let burstHeight: Float = 120
    /// Straight to the strike, for testing: everything before it is already done, and the jet is on its way in.
    func skipToStrike() {
        guard let k = stronghold else { return }
        for i in structures.indices where structures[i].primary || structures[i].route != nil { structures[i].hp = 0; log.structureLost[i] = 0 }
        let p = structures[k].pos, others = sams.filter { !$0.ambush }.map(\.pos) + [Airbase.center]
        func start(_ a: Float) -> V3 { p + V3(sinf(a), 0, cosf(a)) * 10500 }
        func room(_ a: Float) -> Float { min(others.map { flatLength($0 - start(a)) }.min() ?? 0, 24000 - flatLength(start(a))) }
        let a = stride(from: Float(0), to: 6.28, by: 0.26).max { room($0) < room($1) } ?? 0
        jet.pos = start(a); jet.rot = Quat(angle: a, axis: V3(0, 1, 0))
        jet.pos.y = 900
        for s in stride(from: Float(0), to: 4000, by: 200) { jet.pos.y = max(jet.pos.y, terrain.surface(jet.pos + jet.fwd * s) + 450) }
        jet.vel = jet.fwd * 270
    }
    /// Seconds until the missile in the air goes off.
    var fuse: Float? {
        guard let b = nukeInFlight, let a = b.aim else { return nil }
        return max(0, flatLength(a - b.pos) - 60) / max(300, (length(b.vel) + Game.missileSpeed) / 2)
    }
}
