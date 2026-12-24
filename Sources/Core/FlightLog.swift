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
        init(_ k: Kind, _ t: Float, _ p: V3) { kind = k; born = t; points = [p] }
        func pos(_ t: Float) -> V3? {
            guard t >= born, t <= end ?? .infinity else { return nil }
            let f = (t - born) / FlightLog.trackStep, i = Int(f)
            guard i + 1 < points.count else { return points.last }
            return points[i] + (points[i + 1] - points[i]) * (f - Float(i))
        }
    }
    struct Blast { var t: Float; var pos: V3; var size: Float }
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
