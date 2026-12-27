import simd

/// A bang on its way out from where it happened, at the speed of sound.
struct SoundWave { let pos: V3, born: Float, loud: Float, reach: Float; var thunder = false }

enum Acoustics {
    static let speed: Float = 343

    /// Pitch of a moving source at a moving listener: above 1 closing, below 1 opening. The true formula breaks
    /// down for missiles faster than sound, so this one levels off smoothly instead (x0.37 to x2.7).
    static func doppler(source: V3, _ sv: V3, listener: V3, _ lv: V3) -> Float {
        let r = listener - source
        let closing = dot(sv - lv, r / max(length(r), 0.1))
        return expf(tanhf(closing / 450))
    }
    /// Volume by distance: half at `half` metres, a third at twice that, and nothing at `reach`.
    static func loudness(_ d: Float, half: Float, reach: Float) -> Float { clamp((reach - d) / (reach * 0.3), 0, 1) / (1 + d / half) }
    /// Air swallows high notes first, so the further a sound has come the duller it is. This is how far to open a
    /// one-pole low-pass filter for something heard from `far` metres away: 5.5 kHz up close, 1.2 kHz at 3 km.
    static func openness(_ far: Float) -> Float { 1 - expf(-2 * .pi * 5500 / (1 + far / 900) / HissVoice.rate) }
    static let hissRange: Float = 3200
    /// Sound speed for missiles only. They outrun real sound, which would make them arrive in silence, so their
    /// hiss travels faster: still late, but early enough to be a warning.
    static let hissSpeed: Float = 1500
    /// How loud and how high a missile's hiss is at the jet right now, or nil when none of it is arriving.
    /// The sound takes its time: what is heard left the missile earlier, from where it was then, and one
    /// that is already gone can still be heard for a moment.
    static func hiss(_ k: FlightLog.Track, now: Float, _ jet: Aircraft) -> (level: Float, pitch: Float, far: Float)? {
        let end = min(k.end ?? now, now), first = max(k.lit ?? .infinity, now - hissRange / hissSpeed), dt: Float = 0.1
        /// Metres this moment's sound still has to travel; below zero it has already gone past.
        func short(_ t: Float) -> Float? { k.pos(t).map { distance($0, jet.pos) - hissSpeed * (now - t) } }
        guard end > first, var ahead = short(end), ahead > 0 else { return nil }
        var t = end
        while t > first {
            let u = max(first, t - dt)
            guard let f = short(u) else { return nil }
            if f <= 0 {
                let at = u + (t - u) * -f / max(ahead - f, 1e-3), from = max(k.born, at - 0.2)
                guard let p = k.pos(at), let q = k.pos(from) else { return nil }
                let v = (p - q) / max(at - from, 1e-2), near = clamp(1 - distance(p, jet.pos) / hissRange, 0, 1)
                return (near * near * (k.kind == .bomb || at - k.born < Missile.boostTime ? 1 : 0.7), doppler(source: p, v, listener: jet.pos, jet.vel), distance(p, jet.pos))
            }
            ahead = f; t = u
        }
        return nil
    }
}

/// One voice of missile hiss: noise through a resonant band filter whose centre follows the Doppler pitch.
struct HissVoice {
    static let rate: Float = 11025, centre: Float = 1300
    private var low: Float = 0, band: Float = 0, level: Float = 0, pitch: Float = 1, dull: Float = 0
    mutating func next(_ noise: Float, level l: Float, pitch p: Float, open: Float = 1) -> Float {
        if level < 0.001 { pitch = p }
        level += (l - level) * 0.003; pitch += (p - pitch) * 0.004
        guard level > 0.0005 else { low = 0; band = 0; dull = 0; return 0 }
        let f = 2 * sinf(.pi * min(HissVoice.centre * pitch, 1800) / HissVoice.rate)
        let high = noise - low - 0.42 * band
        band += f * high; low += f * band
        // The top of the range is above what the filter can follow, so open it up instead.
        let air = clamp(pitch - 1.38, 0, 1)
        dull += ((band * 0.5 + high * 0.4 * air) * level - dull) * open
        return dull
    }
}

/// One explosion: a burst of noise that sinks as it dies away. Close ones crack, distant ones are a dull thud.
struct BlastVoice {
    private(set) var level: Float = 0
    private var pitch: Float = 1, bright: Float = 1, low: Float = 0
    mutating func start(_ l: Float, pitch p: Float, far: Float) { level = l; pitch = p; bright = 2 * expf(-far / 700) + 1 / (1 + far / 4000) }
    mutating func next(_ noise: Float) -> Float {
        guard level > 0.01 else { level = 0; low = 0; return 0 }
        low += (noise - low) * min(0.7, (0.02 + 0.12 * level) * pitch * bright)
        let out = tanhf(low * level * 2.6)
        level *= 1 - 0.00015 * pitch
        return out
    }
}

/// One clap of thunder. A bolt is miles long, so its sound arrives in pieces: claps of uneven strength rolling into
/// one another for several seconds. Overhead it tears and cracks; from far off only the slow rumble is left.
struct ThunderVoice {
    private(set) var level: Float = 0
    private var pitch: Float = 1, far: Float = 0, t: Float = 0, span: Float = 0, wait: Float = 0, seed: UInt32 = 1
    private var want: Float = 0, body: Float = 0, snap: Float = 0, low: Float = 0, low2: Float = 0
    mutating func start(_ l: Float, pitch p: Float, far f: Float, seed s: UInt32) {
        self = ThunderVoice(); level = l; pitch = p; far = f; seed = s | 1; span = lerp(2.6, 5.5, min(1, far / 7000))
    }
    /// Dies away quickly, for when the game is paused or left.
    mutating func hush() { level *= 0.9994; if level < 0.005 { level = 0 } }
    private mutating func roll(_ a: Float, _ b: Float) -> Float { seed = seed &* 1664525 &+ 1013904223; return lerp(a, b, Float(seed >> 16) / 65536) }
    mutating func next(_ noise: Float) -> Float {
        guard level > 0 else { return 0 }
        let step = 1 / HissVoice.rate, away = min(1, far / 7000)
        if wait <= 0 && t < span {
            let s = (t == 0 ? 1 : roll(0.35, 1)) * (1 - 0.65 * t / span)
            want = max(want, s); snap = max(snap, s * expf(-far / 1500)); wait = roll(0.07, 0.5) * (1 + away)
        }
        t += step; wait -= step
        body += (want - body) * lerp(0.05, 0.0012, away)
        want *= 1 - step / lerp(0.35, 0.8, away); snap *= 1 - step / 0.05
        if t > span && body < 0.01 { level = 0; return 0 }
        let a = 1 - expf(-2 * .pi * pitch * (170 + 1500 / (1 + far / 900)) * (0.5 + 0.5 * body) * step)
        low += (noise - low) * a; low2 += (low - low2) * a
        // Evened out for how little a deep filter lets through, then overdriven so small speakers carry it too.
        return (tanhf(low2 * 3.5 / a.squareRoot() * body * 1.2) * 0.62 + noise * snap * 0.55) * level
    }
}
