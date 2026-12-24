import simd

/// One tracer round in flight.
struct Round { var pos: V3; var vel: V3; var age: Float = 0; var orange: Bool }
/// A flak shell, fused to burst at a set place and time.
struct Shell { var pos: V3; var timer: Float }

/// Anti-aircraft gun: tracer bursts at low, close jets and timed flak at higher ones.
/// Both aim at where the jet is heading, using a slightly stale picture, so changing course spoils the shot.
final class AAGun {
    static let muzzle: Float = 950, shellSpeed: Float = 650
    static let flakRange: Float = 4600, flakFloor: Float = 550, flakCeiling: Float = 4200

    var pos: V3
    let mount: Int?              // index of the ship carrying it, if any
    var dead = false
    var aim = V3(0, 0.5, -1)
    private var seenVel = V3()
    private var burst: Float = 0, pause: Float, nextRound: Float = 0, nextShell: Float, count = 0
    private var visible = false, look: Float = 0

    init(pos: V3, mount: Int?, wait: Float) { self.pos = pos; self.mount = mount; pause = wait; nextShell = wait + 1 }
    var muzzlePos: V3 { pos + V3(0, 2.4, 0) }

    /// `range` is the tracer range, shorter when visibility is poor.
    func step(_ dt: Float, _ jet: Aircraft, _ terrain: Terrain, range: Float, _ rng: inout RNG) -> (round: Round?, shell: Shell?) {
        guard !dead, jet.alive, !jet.onGround else { return (nil, nil) }
        let d = jet.pos - muzzlePos, dist = length(d)
        guard dist < AAGun.flakRange + 600 else { seenVel = jet.vel; return (nil, nil) }
        seenVel += (jet.vel - seenVel) * min(1, dt / 0.6)
        look -= dt
        if look <= 0 { look = 0.25; visible = terrain.lineOfSight(muzzlePos, jet.pos) }
        guard visible else { return (nil, nil) }

        var t = dist / AAGun.muzzle
        for _ in 0..<2 { t = length(d + seenVel * t) / AAGun.muzzle }
        let want = normalize(d + seenVel * t + V3(0, 0.5 * gravity * t * t, 0))
        aim = want                   // barrels hold the full lead; only the crew's picture of the jet is late

        let height = jet.pos.y - terrain.surface(jet.pos)
        var out: (round: Round?, shell: Shell?) = (nil, nil)
        if dist < range && height < 1100 {
            if burst > 0 {
                burst -= dt; nextRound -= dt
                if nextRound <= 0 {
                    nextRound = 0.283; count += 1
                    let e: Float = 0.013
                    let dir = normalize(aim + V3(rng.f(-e, e), rng.f(-e, e), rng.f(-e, e)))
                    out.round = Round(pos: muzzlePos + dir * 4, vel: dir * AAGun.muzzle, orange: count % 2 == 0)
                }
                if burst <= 0 { pause = rng.f(1.6, 3.2) }
            } else { pause -= dt; if pause <= 0 { burst = rng.f(0.8, 1.5) } }
        }
        nextShell -= dt
        if nextShell <= 0 && dist < AAGun.flakRange && height > AAGun.flakFloor && height < AAGun.flakCeiling {
            nextShell = rng.f(1.5, 2.7)
            let ft = dist / AAGun.shellSpeed, e = 24 + ft * 11
            let p = jet.pos + seenVel * ft + V3(rng.f(-e, e), rng.f(-e, e) * 0.7, rng.f(-e, e))
            out.shell = Shell(pos: p, timer: ft)
        }
        return out
    }
}
