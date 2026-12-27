import simd

/// The jets to choose from. The numbers are what saved settings hold; 1 was a jet that has been retired.
enum Airframe: Int, CaseIterable {
    case striker = 0, ghost = 2
    private func pick<T>(_ striker: T, _ ghost: T) -> T { self == .striker ? striker : ghost }
    var name: String { pick("STRIKER", "GHOST") }
    var blurb: String { pick("Swing-wing all-rounder", "Agile, stealthy, fragile") }
    /// Multiplies the damage of missiles, guns and bomb blasts. Nothing helps against the nuclear shockwave.
    var frailty: Float { pick(1, 1.4) }
    /// Loads on Easy, Medium, Hard and Top Gun.
    func bombs(_ d: Difficulty) -> Int { pick([10, 8, 7, 6], [8, 6, 5, 4])[d.rawValue] }
    func chaff(_ d: Difficulty) -> Int { pick(d.chaff, d.chaff - 1) }
    /// Hardest pull, and how fast it rolls.
    var maxG: Float { pick(22, 28) }
    var roll: Float { pick(1, 1.25) }
    /// Multiplies drag, in level flight and in a turn.
    var drag: Float { pick(1, 0.8573) }
    var turnDrag: Float { pick(1, 0.77) }
    var swings: Bool { self == .striker }
    /// How far off radars see it, as a share of the normal range, while the bomb bay is shut.
    var signature: Float { self == .ghost ? 0.33 : 1 }
    /// Bombs are carried inside, behind doors.
    var hasBay: Bool { self == .ghost }
    /// Range at which the nuclear missile can find its target. The faster jet needs less of a head start.
    var lockRange: Float { pick(5600, 5270) }
}

/// The stealth jet's bomb bay. Opening it takes half a second, and until it is shut again every radar in
/// normal range can see the jet. That is too short for an ordinary lock, so chance decides who gets a shot off.
extension Game {
    static let bayTravel: Float = 0.5       // doors, each way
    static let bayHold: Float = 1.0         // open that long after the last bomb: two seconds in all for one
    /// Chance that a site with the jet in reach fires during one opening.
    var snapShot: Float { [0.1, 0.15, 0.2, 0.25][difficulty.rawValue] }
    /// How far off radars see the jet, for the map: it swells and shrinks with the bay doors.
    var visibility: Float { lerp(jet.stealth, 1, sstep(0, 1, bay)) }
    var stealthy: Bool { jet.signature < 1 }
    /// Seconds from pressing the button to the bomb leaving the jet.
    var bayDelay: Float { jet.kind.hasBay ? (1 - bay) * Game.bayTravel : 0 }

    func stepBay(_ dt: Float) {
        guard jet.kind.hasBay else { return }
        if !jet.alive || jet.onGround || outcome != nil { bayQueue = []; bayNuke = false; bayUntil = 0 }
        let want = !bayQueue.isEmpty || bayNuke || time < bayUntil
        if want && bay == 0 { events.append(.serviced); say("BAY OPEN - VISIBLE TO RADAR", 1.6) }
        bay = clamp(bay + (want ? dt : -dt) / Game.bayTravel, 0, 1)
        if bay >= 1 {
            if bayNuke { bayNuke = false; bayUntil = time + Game.bayHold; if strikeOn { fireNuke() } }
            for k in bayQueue where bombsLeft > 0 { bayUntil = time + Game.bayHold; release(k) }
            bayQueue = []
        }
        jet.signature = bay > 0 ? 1 : jet.stealth
        guard bay > 0 else { bayRoll = 0; snaps = []; return }
        if time >= bayRoll {        // every two seconds in the open is another roll of the dice for each site
            bayRoll = time + 2
            for s in sams where s.alive && s.awake && rng.f() < snapShot { snaps.append((s, time + rng.f(0.5, 1.7))) }
        }
        for (s, t) in snaps where time >= t && s.inReach && s.rounds > 0 && s.cooldown <= 0 && !missiles.contains(where: { $0.site === s && $0.guiding }) {
            s.snap(); launch(s)
        }
        snaps.removeAll { time >= $0.1 }
    }
}
