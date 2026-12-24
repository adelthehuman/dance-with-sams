import simd

/// A bang on its way out from where it happened, at the speed of sound.
struct SoundWave { let pos: V3, born: Float, loud: Float, reach: Float }

enum Acoustics {
    static let speed: Float = 343

    /// Pitch of a moving source at a moving listener: above 1 closing, below 1 opening. The true formula breaks
    /// down for missiles faster than sound, so this one levels off smoothly instead (x0.37 to x2.7).
    static func doppler(source: V3, _ sv: V3, listener: V3, _ lv: V3) -> Float {
        let r = listener - source
        let closing = dot(sv - lv, r / max(length(r), 0.1))
        return expf(tanhf(closing / 450))
    }
    static let hissRange: Float = 3200
    /// How loud and how high a missile's hiss reaches the jet.
    static func hiss(_ m: Missile, _ jet: Aircraft) -> (level: Float, pitch: Float) {
        let near = clamp(1 - distance(m.pos, jet.pos) / hissRange, 0, 1)
        return (near * near * (m.burning ? 1 : 0.7), doppler(source: m.pos, m.vel, listener: jet.pos, jet.vel))
    }
}

/// One voice of missile hiss: noise through a resonant band filter whose centre follows the Doppler pitch.
struct HissVoice {
    static let rate: Float = 11025, centre: Float = 1300
    private var low: Float = 0, band: Float = 0, level: Float = 0, pitch: Float = 1
    mutating func next(_ noise: Float, level l: Float, pitch p: Float) -> Float {
        if level < 0.001 { pitch = p }
        level += (l - level) * 0.003; pitch += (p - pitch) * 0.004
        guard level > 0.0005 else { low = 0; band = 0; return 0 }
        let f = 2 * sinf(.pi * min(HissVoice.centre * pitch, 1800) / HissVoice.rate)
        let high = noise - low - 0.42 * band
        band += f * high; low += f * band
        // The top of the range is above what the filter can follow, so open it up instead.
        let air = clamp(pitch - 1.38, 0, 1)
        return (band * 0.5 + high * 0.4 * air) * level
    }
}
