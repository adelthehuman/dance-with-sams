import Foundation
import simd

/// Endless mode: no bombs, no chaff, no base. More and more SAM sites wake up in the mountains until the jet goes down.
enum Survival {
    static let sites = 24, awakeAtStart = 7, guns = 22
    static let waveTime: Float = 20
    /// Time to get going before anything may fire. The run is timed from the end of it.
    static let countdown: Float = 8
    /// The arena. Outside it, or above it, the clock runs for `grace` seconds before the run ends.
    static let radius: Float = 9500, ceiling: Float = 3300, grace: Float = 8

    static func score(time: Float, dodged: Int, _ d: Difficulty) -> Int { Int((time * 10 + Float(dodged) * 100) * d.scoreFactor) }
    /// Multiplies each site's wait between shots.
    static func pace(_ wave: Int) -> Float { max(0.12, powf(0.88, Float(wave - 1))) }
    /// Most missiles that may be after the jet at once.
    static func inbound(_ wave: Int, _ d: Difficulty) -> Int { min(14, 1 + d.rawValue + (wave + 1) / 2) }
}

extension Game {
    var countdown: Float { survival ? max(0, Survival.countdown - time) : 0 }
    /// Seconds survived under fire.
    var survived: Float { max(0, (outcome == nil ? time : log.jetEnd) - Survival.countdown) }

    func stepSurvival(_ dt: Float) {
        guard survival, outcome == nil, jet.alive else { return }
        let now = 1 + Int(survived / Survival.waveTime)
        if now > wave {
            wave = now
            // The radars learn what to look for: stealth fades a little with every wave.
            jet.stealth = min(1, jet.kind.signature + 0.11 * Float(now - 1))
            if now > 1 {
                // The sleeping sites nearest the jet wake up first.
                let asleep = sams.filter { !$0.awake }.sorted { flatLength($0.pos - jet.pos) < flatLength($1.pos - jet.pos) }.prefix(2)
                for s in asleep { s.awake = true; s.cooldown = rng.f(1, 5) }
                log.note(time, "WAVE \(now)")
                say("WAVE \(now) - " + (asleep.isEmpty ? "THEY RELOAD FASTER" : "MORE SAMS"), 2.5)
            }
        }
        let wide = flatLength(jet.pos) > Survival.radius, high = jet.pos.y > Survival.ceiling
        guard wide || high else { outside = 0; return }
        outside += dt
        if outside > Survival.grace { outcome = .leftArea; log.note(time, "LEFT THE AREA"); return }
        say("\(wide ? "TURN BACK" : "TOO HIGH - DIVE") - \(Int((Survival.grace - outside).rounded(.up)))", 0.2)
    }
}

/// The ten best survival runs, arcade style.
struct ScoreBoard: Codable {
    struct Entry: Codable, Equatable { var name: String; var score: Int; var seconds: Int; var dodged: Int; var jet: Int; var level: Int }
    static let size = 10
    private(set) var entries: [Entry] = []

    func accepts(_ score: Int) -> Bool { score > 0 && (entries.count < ScoreBoard.size || score > entries.last!.score) }
    /// Adds a run and returns its place, 0 being the best. An equal score ranks below the older one.
    @discardableResult mutating func add(_ e: Entry) -> Int? {
        guard accepts(e.score) else { return nil }
        let k = entries.firstIndex { $0.score < e.score } ?? entries.count
        entries.insert(e, at: k)
        if entries.count > ScoreBoard.size { entries.removeLast() }
        return k
    }
}

/// Three letters picked with up and down, or typed.
struct Initials {
    static let letters = Array("ABCDEFGHIJKLMNOPQRSTUVWXYZ")
    private(set) var picks: [Int]
    var slot = 0
    init(_ s: String) {
        let k = s.compactMap { Initials.letters.firstIndex(of: $0) }
        picks = k.count == 3 ? k : [0, 0, 0]
    }
    var text: String { String(picks.map { Initials.letters[$0] }) }
    mutating func turn(_ d: Int) { turn(slot, d) }
    mutating func turn(_ i: Int, _ d: Int) { slot = i; picks[i] = (picks[i] + d + 26) % 26 }
    mutating func move(_ d: Int) { slot = min(max(slot + d, 0), 2) }
    mutating func type(_ c: Character) {
        guard let k = Initials.letters.firstIndex(of: c) else { return }
        picks[slot] = k; move(1)
    }
}
