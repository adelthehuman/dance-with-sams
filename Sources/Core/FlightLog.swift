import simd

/// Recording of one mission, light enough to keep for the whole flight and play back afterwards.
final class FlightLog {
    static let jetStep: Float = 0.1, trackStep: Float = 0.2

    struct Sample { var pos: V3; var rot: Quat; var speed: Float }
    final class Track {
        enum Kind { case missile, bomb }
        let kind: Kind, born: Float
        var points: [V3]
        var end: Float?
        var hit = false
        var lit: Float? = nil       // when its motor started; nil for things that fall silently
        init(_ k: Kind, _ t: Float, _ p: V3) { kind = k; born = t; points = [p]; lit = k == .missile ? t : nil }
        func pos(_ t: Float) -> V3? {
            guard t >= born, t <= end ?? .infinity else { return nil }
            let f = (t - born) / FlightLog.trackStep, i = Int(f)
            guard i + 1 < points.count else { return points.last }
            return points[i] + (points[i + 1] - points[i]) * (f - Float(i))
        }
    }
    struct Blast { var t: Float; var pos: V3; var size: Float }
    /// The nuclear blast at time `t`: how far it has spread, up to the edge of the deadly zone, and how much it has
    /// faded once there (0 to 1, over `linger` seconds). Nil before it goes off and after it is gone.
    func fireball(_ t: Float, linger: Float) -> (pos: V3, radius: Float, fade: Float)? {
        guard let b = blasts.last(where: { $0.size >= 900 && $0.t <= t }) else { return nil }
        let wave = Shock(pos: b.pos, born: b.t, nuclear: true), full = Shock.reachTime
        let fade = (t - b.t - full) / linger
        return fade < 1 ? (b.pos, min(wave.radius(t), Game.safeRadius), max(0, fade)) : nil
    }
    /// Bangs to play while the replay moves from `a` to `b`: the loudest few, as heard by a camera at `ear`.
    /// They sound at once, not late, because the replay usually runs faster than real time.
    func bangs(from a: Float, to b: Float, ear: V3, most: Int = 3) -> [(level: Float, pitch: Float, far: Float)] {
        guard b > a else { return [] }
        return blasts.filter { $0.t > a && $0.t <= b && $0.size > 5 }.map { x in
            let d = distance(x.pos, ear)
            if x.size >= 900 { return (2.4, 0.34, 800) }          // the nuclear one drowns out everything
            let loud: Float = x.size >= 40 ? 1 : (x.size >= 20 ? 0.8 : 0.55)
            return (loud / (1 + d / 7000), 1, d / 4)              // the camera sits miles up, so it hears from closer than it is
        }.sorted { $0.level > $1.level }.prefix(most).map { $0 }
    }
    /// One round from a close-in gun. Its flight is simple enough to work out again from where it left the barrel.
    struct Shot { var t: Float; var pos: V3; var vel: V3; var orange: Bool }
    var shots: [Shot] = []
    /// The rounds in the air at `t`: where each one is and how fast it is going.
    func gunfire(_ t: Float) -> [(pos: V3, vel: V3, age: Float, orange: Bool)] {
        func first(after x: Float) -> Int { var a = 0, b = shots.count; while a < b { let m = (a + b) / 2; if shots[m].t > x { b = m } else { a = m + 1 } }; return a }
        return shots[first(after: t - CIWS.roundLife)..<first(after: t)].map { s in
            let a = t - s.t
            return (s.pos + s.vel * a - V3(0, 0.5 * gravity * a * a, 0), s.vel - V3(0, gravity * a, 0), a, s.orange)
        }
    }
    struct Note { var t: Float; var text: String }

    private(set) var jet: [Sample] = []
    private(set) var tracks: [Track] = []
    var blasts: [Blast] = [], notes: [Note] = []
    var structureLost: [Int: Float] = [:], siteLost: [Int: Float] = [:], gunLost: [Int: Float] = [:]
    private(set) var length: Float = 0
    private var nextTrack: Float = 0

    func record(_ t: Float, _ j: Aircraft) {
        length = t
        while j.alive && Float(jet.count) * FlightLog.jetStep <= t { jet.append(Sample(pos: j.pos, rot: j.rot, speed: j.speed)) }
    }
    func begin(_ k: Track.Kind, _ t: Float, _ p: V3) -> Track { let n = Track(k, t, p); tracks.append(n); return n }
    func extend(_ k: Track, _ t: Float, _ p: V3) { if Float(k.points.count) * FlightLog.trackStep <= t - k.born { k.points.append(p) } }
    func finish(_ k: Track, _ t: Float, _ p: V3, hit: Bool = false) { k.points.append(p); k.end = t; k.hit = hit }
    func note(_ t: Float, _ s: String) { notes.append(Note(t: t, text: s)) }

    func sample(_ t: Float) -> Sample? {
        guard !jet.isEmpty else { return nil }
        let f = max(0, t / FlightLog.jetStep), i = min(Int(f), jet.count - 1), k = min(i + 1, jet.count - 1), u = min(1, f - Float(i))
        return Sample(pos: jet[i].pos + (jet[k].pos - jet[i].pos) * u, rot: simd_slerp(jet[i].rot, jet[k].rot, u), speed: jet[i].speed)
    }
    var jetEnd: Float { Float(max(0, jet.count - 1)) * FlightLog.jetStep }

    /// Middle and half-width of everything that was flown over.
    var extent: (center: V3, radius: Float) {
        guard var lo = jet.first?.pos else { return (V3(), 5000) }
        var hi = lo
        for s in jet { lo = simd_min(lo, s.pos); hi = simd_max(hi, s.pos) }
        return ((lo + hi) / 2, max(2500, flatLength(hi - lo) / 2))
    }
}
