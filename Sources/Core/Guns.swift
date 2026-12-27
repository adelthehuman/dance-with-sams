import simd

/// One tracer round in flight.
struct Round { var pos: V3; var vel: V3; var age: Float = 0; var orange: Bool }

/// Close-in weapon system: a radar-aimed rotary cannon. It stays quiet until the jet is close, then answers with
/// short, very fast bursts aimed at where the jet is heading. Its picture of the jet is slightly late, so changing
/// course spoils the shot; so does staying out of its reach, high or wide.
final class CIWS {
    static let muzzle: Float = 1050, rate: Float = 40, damage: Float = 0.15
    /// Half-width of the stream in radians: a tight rope of tracer, about 5 m across at a mile.
    static let spread: Float = 0.0016
    /// Rounds destroy themselves after this long, a little past the range it opens fire at.
    static let roundLife: Float = 4.2

    var pos: V3
    let mount: Int?              // index of the ship carrying it, if any
    var dead = false
    var aim = V3(0, 0.5, -1)
    private(set) var firing = false
    private(set) var bursts: [(from: Float, to: Float)] = []        // when it fired lately, for the sound
    private var seenVel = V3()
    private var burst: Float = 0, pause: Float, nextRound: Float = 0, count = 0, clock: Float = 0
    private var visible = false, look: Float = 0

    init(pos: V3, mount: Int?, wait: Float) { self.pos = pos; self.mount = mount; pause = wait }
    var muzzlePos: V3 { pos + V3(0, 3.2, 0) }

    func step(_ dt: Float, _ jet: Aircraft, _ terrain: Terrain, range: Float, _ rng: inout RNG) -> Round? {
        clock += dt
        firing = false
        guard !dead, jet.alive, !jet.onGround else { return nil }
        let d = jet.pos - muzzlePos, dist = length(d)
        guard dist < range * 1.5 else { seenVel = jet.vel; return nil }
        seenVel += (jet.vel - seenVel) * min(1, dt / 0.5)
        look -= dt
        if look <= 0 { look = 0.25; visible = terrain.lineOfSight(muzzlePos, jet.pos) }
        guard visible else { return nil }

        var t = dist / CIWS.muzzle
        for _ in 0..<2 { t = length(d + seenVel * t) / CIWS.muzzle }
        aim = normalize(d + seenVel * t + V3(0, 0.5 * gravity * t * t, 0))
        guard burst > 0 || dist < range else { return nil }
        if burst <= 0 {
            pause -= dt
            if pause <= 0 { burst = rng.f(0.7, 1.2); pause = rng.f(2, 3.6); bursts.append((clock, clock)); if bursts.count > 4 { bursts.removeFirst() } }
            return nil
        }
        burst -= dt; nextRound -= dt; firing = true
        bursts[bursts.count - 1].to = clock
        guard nextRound <= 0 else { return nil }
        nextRound += 1 / CIWS.rate; count += 1
        if nextRound < 0 { nextRound = 0 }
        let e = CIWS.spread
        let dir = normalize(aim + V3(rng.f(-e, e), rng.f(-e, e), rng.f(-e, e)))
        return Round(pos: muzzlePos + dir * 4, vel: dir * CIWS.muzzle, orange: count % 3 != 0)
    }
    /// How loud its burst is at the jet right now. The sound arrives late, at the speed of sound.
    func heard(_ jet: Aircraft) -> (level: Float, pitch: Float, far: Float) {
        let p = jet.pos
        let r = distance(p, pos), t = clock - r / Acoustics.speed
        guard bursts.contains(where: { $0.from <= t && t <= $0.to }) else { return (0, 1, r) }
        let near = clamp(1 - r / 6000, 0, 1)
        return (near * near, Acoustics.doppler(source: pos, V3(), listener: p, jet.vel), r)
    }
}
