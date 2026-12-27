// Headless checks of the simulation. Run with Tests/run.sh.
import Foundation
import simd

var failures = 0
func check2(_ ok: Bool) { if !ok { check(false, "the bomb waits for the doors") } }
func stage(_ name: String) -> Int { Stage.all.firstIndex { $0.name == name }! + 1 }
let sea = stage("BLUE WATER")
func check(_ ok: Bool, _ what: String) { print(ok ? "PASS" : "FAIL", what); if !ok { failures += 1 } }

/// Engage a jet flying at a site in open air; `pilot` flies it. Returns (hit, closest miss).
func duel(range: Float, bearing: Float, alt: Float = 2500, pilot: (Aircraft, Missile?) -> FlightInput) -> (Bool, Float) {
    let g = Game(sortie: 1)
    let s = g.sams[0]
    g.sams = [s]
    g.jet.pos = s.pos + V3(0, alt, range)
    g.jet.rot = Quat(angle: bearing, axis: V3(0, 1, 0))
    g.jet.vel = g.jet.fwd * 280
    s.seen = 5; s.lost = 0; s.los = true
    g.launch(s); s.rounds = 0; s.reload = 999
    let m = g.missiles[0]
    var best: Float = 1e9
    for _ in 0..<(30 * 120) where !m.done && g.jet.hp > 99 {
        g.input = pilot(g.jet, m)
        g.step(1 / 120)
        best = min(best, distance(g.jet.pos, m.pos))
    }
    return (g.jet.hp < 99, best)
}
let level: (Aircraft, Missile?) -> FlightInput = { _, _ in FlightInput(roll: 0, pitch: 0, throttle: 0.8) }
/// Turn across the missile's path, then pull maximum G once it is `at` metres away.
func breaker(_ at: Float) -> (Aircraft, Missile?) -> FlightInput {
    return { j, m in
        guard let m = m, distance(m.pos, j.pos) < at else { return level(j, m) }
        return FlightInput(roll: abs(j.bankAngle) < 1.4 ? 1 : 0, pitch: 1, throttle: 1)
    }
}

// Flight model
do {
    let t = Game(sortie: 1).terrain
    var a = Aircraft(); a.pos = V3(0, 3000, 0)
    for _ in 0..<(20 * 120) { a.step(1 / 120, FlightInput(roll: 0, pitch: 0, throttle: 0.7)) }
    check(abs(a.pos.y - 3000) < 60, "hands-off flight holds altitude (\(a.pos.y))")
    let y0 = a.pitchAngle
    for _ in 0..<60 { a.step(1 / 120, FlightInput(roll: 0, pitch: 1, throttle: 1)) }
    check(a.pitchAngle > y0 + 0.05, "pulling raises the nose")
    var b = Aircraft()
    for _ in 0..<30 { b.step(1 / 120, FlightInput(roll: 1, pitch: 0, throttle: 0.7)) }
    check(b.bankAngle > 0.3, "stick right banks right (\(b.bankAngle))")
    let h0 = b.heading; for _ in 0..<240 { b.step(1 / 120, FlightInput()) }
    check(b.heading > h0 + 0.02, "right bank turns right")
    var c = Aircraft(); for _ in 0..<(90 * 120) { c.pos.y = 1000; c.step(1 / 120, FlightInput(roll: 0, pitch: 0, throttle: 1)) }
    print("  top speed", c.speed)
    var d = Aircraft(); for _ in 0..<(6 * 120) { d.step(1 / 120, FlightInput(roll: 0, pitch: 1, throttle: 1)) }
    print("  speed after 6 s of full pull", d.speed, "g", d.g)
    _ = t
}
do {
    func rate(_ v: Float) -> Float {        // peak pitch rate in the first second of a full pull
        var a = Aircraft(); a.pos.y = 4000; a.vel = V3(0, 0, -v); var best: Float = 0
        for _ in 0..<120 { let f = a.fwd; a.step(1 / 120, FlightInput(roll: 0, pitch: 1, throttle: 1)); best = max(best, acosf(min(1, dot(f, a.fwd))) * 120 * 57.3) }
        return best
    }
    print("  pitch rate deg/s:", [Float(100), 130, 150, 175, 200, 250, 300, 400].map { (v: Float) -> String in "\(Int(v * 1.944))kt=\(Int(rate(v)))" }.joined(separator: " "))
    check(rate(180) > rate(250) && rate(250) > rate(350), "slower jet pitches faster above corner speed")
    check(rate(130) < rate(175), "pitch rate falls away below corner speed")
    var a = Aircraft(); a.pos.y = 4000; a.vel = V3(0, 0, -115); var hit = false
    for _ in 0..<360 { a.step(1 / 120, FlightInput(roll: 0, pitch: 1, throttle: 0.3)); hit = hit || a.stalled }
    check(hit && a.fwd.y < 0.3, "slow hard pull stalls and the nose drops")
    for _ in 0..<(12 * 120) { a.step(1 / 120, FlightInput(roll: 0, pitch: 0, throttle: 1)) }
    check(!a.stalled && a.speed > 125, "easing off with power recovers (\(Int(a.speed)) m/s, lost \(Int(4000 - a.pos.y)) m)")
    var r = Aircraft(); for _ in 0..<240 { r.step(1 / 120, FlightInput(roll: 0, pitch: 0, throttle: 0.7, rudder: 1)) }
    check(r.heading > 0.15 && abs(r.bankAngle) < 0.2, "right rudder yaws right (\(Int(r.heading * 57.3)) deg in 2 s)")
}
do {
    func slow(_ t: Float) -> Float { var a = Aircraft(); a.pos.y = 3000; for _ in 0..<(4 * 120) { a.step(1 / 120, FlightInput(roll: 0, pitch: 0, throttle: t)) }; return a.speed }
    print("  speed after 4 s from 544 kt: idle \(Int(slow(0.13) * 1.944)) kt, brake \(Int(slow(0) * 1.944)) kt")
    check(slow(0) < slow(0.13) - 25, "speedbrake slows the jet much faster than idle power")
}
do { // each site runs its own clock
    let g = Game(sortie: 6), before = g.sams.map(\.cooldown)
    g.launch(g.sams[0])
    check(zip(g.sams, before).dropFirst().allSatisfy { $0.cooldown == $1 }, "one site firing leaves the others' cooldowns alone")
    check(Set(before).count == before.count, "sites start on different clocks")
}
do { // fuel
    func last(_ t: Float) -> Float { var a = Aircraft(), n: Float = 0; a.engine = t; while a.fuel > 0 { a.burn(0.1); n += 0.1 }; return n }
    print("  a full tank lasts \(Int(last(0.7))) s at cruise, \(Int(last(1))) s on full afterburner")
    let g = Game(sortie: 1); g.sams = []; g.jet.pos = V3(0, 3000, 9000); g.jet.fuel = 0.0001; let v0 = g.jet.speed
    g.input = FlightInput(roll: 0, pitch: 0, throttle: 1); for _ in 0..<(6 * 120) { g.step(1 / 120) }
    check(g.jet.alive && g.jet.fuel == 0 && g.jet.speed < v0 - 8 && !g.jet.afterburner, "an empty tank stops the engine but the jet still glides")
}
do { // guns alone, against a jet that flies straight and one that keeps turning
    func pass(_ height: Float, weave: Bool) -> (hits: Float, fired: Bool) {
        var total: Float = 0, fired = false
        for k in 0..<20 {
            let g = Game(sortie: sea, layout: k + 1); g.sams = []
            let y = g.terrain.surface(0, 0) + height
            g.jet.pos = V3(Float(k) * 40 - 400, max(y, 60), 3000); g.jet.vel = V3(0, 0, -230)
            for i in 0..<(20 * 120) where g.jet.alive {
                let t = Float(i) / 120, bank: Float = sinf(t * 1.3) > 0 ? 1.15 : -1.15
                g.input = weave ? FlightInput(roll: clamp((bank - g.jet.bankAngle) * 2, -1, 1), pitch: 0.45, throttle: 0.9) : FlightInput(roll: 0, pitch: 0, throttle: 0.75)
                g.step(1 / 120); fired = fired || !g.rounds.isEmpty
            }
            total += g.aaDamage
        }
        return (total / 20, fired)
    }
    let low = pass(400, weave: false), lowW = pass(400, weave: true), high = pass(4300, weave: false)
    print("  AA damage per pass: low straight \(low.hits), low weaving \(lowW.hits), high straight \(high.hits)")
    check(low.fired && !high.fired && high.hits == 0, "close-in guns fire up close and leave a high jet alone")
    check(low.hits > lowW.hits * 1.5 && low.hits > 8 && low.hits < 60, "weaving spoils the gunners' aim")
    check((1...3).allSatisfy { Game(sortie: $0).guns.isEmpty } && (4...Stage.all.count).allSatisfy { !Game(sortie: $0).guns.isEmpty }, "guns appear from stage 4: \((1...Stage.all.count).map { Game(sortie: $0).guns.count })")
}
do { // where do tracers pass a jet that holds its course? Positive is ahead of the nose.
    var ahead: [Float] = [], lead: [Float] = []
    for k in 0..<12 {
        let g = Game(sortie: sea, layout: 1); g.sams = []
        guard let gun = g.guns.first else { break }
        g.guns = [gun]
        g.jet.pos = V3(gun.pos.x + 500 + Float(k) * 70, 350, gun.pos.z + 1300); g.jet.vel = V3(0, 0, -220)
        var seen = 0
        for _ in 0..<(11 * 120) {
            g.input = FlightInput(roll: 0, pitch: 0, throttle: 0.75); g.step(1 / 120)
            for r in g.rounds where r.age < 1 / 100 {
                var a = r.pos, b = g.jet.pos, v = r.vel, best: Float = 1e9, at: Float = 0
                for _ in 0..<400 { a += v * 0.005; v.y -= gravity * 0.005; b += g.jet.vel * 0.005; let d = distance(a, b); if d < best { best = d; at = dot(a - b, normalize(g.jet.vel)) } }
                ahead.append(at); seen += 1
                lead.append(acosf(clamp(dot(normalize(r.vel), normalize(g.jet.pos - r.pos)), -1, 1)) * 57.3)
            }
        }
    }
    let mean = ahead.reduce(0, +) / Float(max(1, ahead.count))
    check(ahead.count > 0, "a gun fires"); print("  tracers: \(ahead.count) rounds, aimed up to \(Int(lead.max() ?? 0)) degrees ahead, pass \(mean) m ahead on average")
    check(ahead.count > 100 && abs(mean) < 5 && (lead.max() ?? 0) > 8, "the guns lead the jet instead of trailing it")
}
do { // close-in guns can be bombed, on land and at sea
    var land = 0, tried = 0
    for n in (4...Stage.all.count).filter({ Stage.number($0).map != .ocean }) {
        let g = Game(sortie: n, layout: 3); g.sams = []
        // The gun furthest from any mission target, so the bomb has to pick the gun itself.
        func room(_ a: CIWS) -> Float { g.structures.filter(\.primary).map { flatLength($0.pos - a.pos) }.min()! }
        let i = g.guns.indices.max { room(g.guns[$0]) < room(g.guns[$1]) }!, gun = g.guns[i]
        g.guns = [gun]; tried += 1
        g.jet.pos = gun.pos + V3(0, 1300, 3600); g.jet.vel = V3(0, 0, -200)
        for _ in 0..<(40 * 120) where g.jet.alive && !gun.dead {
            g.input = FlightInput(roll: 0, pitch: 0, throttle: 0.7)
            if g.bombsDropped == 0, let s = g.solveDrop(), let k = g.lockTarget(s.point, s.time), flatLength(k - gun.pos) < 1 { g.dropBomb() }
            g.step(1 / 120)
        }
        if gun.dead && g.gunsKilled == 1 && g.bombsDropped == 1 { land += 1 }
    }
    check(land >= tried - 1, "one guided bomb destroys a gun (\(land)/\(tried) stages)")
    let g = Game(sortie: sea); g.sams = []
    let ship = g.guns[0].mount!, on = g.guns.filter { $0.mount == ship }.count
    g.jet.pos = g.structures[ship].pos + V3(0, 1300, 3600); g.jet.vel = V3(0, 0, -200)
    for _ in 0..<(40 * 120) where g.jet.alive && g.structures[ship].alive {
        g.input = FlightInput(roll: 0, pitch: 0, throttle: 0.7)
        if g.bombs.isEmpty, let s = g.solveDrop(), let k = g.lockTarget(s.point, s.time), flatLength(k - g.structures[ship].pos) < 1 { g.dropBomb() }
        g.step(1 / 120)
    }
    check(!g.structures[ship].alive && g.guns.filter { $0.mount == ship && $0.dead }.count == on, "sinking a ship silences its \(on) gun(s)")
}
// Ground collision
do {
    let g = Game(sortie: 1); g.sams = []
    g.jet.pos = V3(3000, 2500, 3000); g.input = FlightInput(roll: 0, pitch: -1, throttle: 0.8)
    for _ in 0..<(60 * 120) where g.jet.alive { g.step(1 / 120) }
    check(g.outcome == .crashed, "flying into the ground crashes")
    check(abs(g.agl) < 12, "crash happens at the surface (agl \(g.agl))")
}
// Landing, service and takeoff
func approach(_ speed: Float, sink: Float) -> Game {
    let g = Game(sortie: 1); g.sams = []
    g.jet.pos = Airbase.center + V3(5, 60, 1300); g.jet.vel = V3(0, -sink, -speed); g.jet.hp = 40; g.bombsLeft = 1; g.jet.gear = 1; g.jet.flaps = 1
    return g
}
do {
    let g = Game(sortie: 12); g.sams = []
    g.jet.pos = Airbase.center + V3(20, 420, 8000); g.jet.vel = V3(0, 0, -170); g.jet.hp = 30; g.bombsLeft = 0; g.jet.fuel = 0.2; g.chaffLeft = 0
    var log = "", rolled: Float = 0
    for _ in 0..<(200 * 120) where g.jet.alive {
        let j = g.jet, out = j.pos.z - (Airbase.z + 1000), h = j.pos.y - Airbase.restHeight
        if !j.onGround {                         // hold a shallow slope and about 200 kt, then flare
            let sink = h < 12 ? -2 : clamp((max(out, 0) * 0.052 - h) * 0.15 - j.speed * 0.052, -9, 3)
            g.input = FlightInput(roll: clamp(-j.bankAngle * 2 - j.pos.x * 0.002 - j.vel.x * 0.01, -0.4, 0.4), pitch: clamp((sink / j.speed - j.pitchAngle) * 3, -0.4, 0.4), throttle: j.speed > 125 ? 0 : (j.speed > 108 ? 0.2 : 0.5))
        } else { if log.isEmpty { log = "\(Int(j.speed * 1.944)) kt" }; g.input = FlightInput(roll: 0, pitch: 0, throttle: 0); rolled = Airbase.z + 1000 - j.pos.z }
        g.step(1 / 120)
        if g.jet.onGround && g.bombsLeft == g.fullLoad && g.jet.hp >= 100 && !g.servicing { break }
    }
    check(g.jet.alive && g.jet.onGround, "a normal approach lands safely (touchdown at \(log), stopped after \(Int(rolled)) m)")
    check(g.bombsLeft == g.fullLoad && g.jet.hp >= 100 && g.jet.fuel > 0.99 && g.chaffLeft == g.chaffLoad, "stopping on the runway rearms, repairs and refuels (\(Int(g.time)) s in all)")
    for _ in 0..<(40 * 120) where g.jet.alive && g.agl < 200 { g.input = FlightInput(roll: 0, pitch: flatLength(g.jet.vel) > 85 ? 0.35 : 0, throttle: 1); g.step(1 / 120) }
    check(g.jet.alive && !g.jet.onGround && g.agl >= 200, "takes off again under full power")
    let firm = approach(110, sink: 15); firm.jet.rot = Quat(angle: -0.13, axis: V3(1, 0, 0)); for _ in 0..<(12 * 120) where firm.jet.alive && !firm.jet.onGround { firm.input = FlightInput(roll: 0, pitch: 0, throttle: 0.4); firm.step(1 / 120) }
    check(firm.jet.alive && firm.jet.onGround, "a steep 3000 ft/min arrival with no flare is still a landing")
    let fast = approach(170, sink: 5); for _ in 0..<(12 * 120) where fast.jet.alive && !fast.jet.onGround { fast.input = FlightInput(roll: 0, pitch: -0.05, throttle: 0.7); fast.step(1 / 120) }
    check(!fast.jet.alive, "touching down far too fast crashes")
    let hard = approach(105, sink: 34); hard.jet.rot = Quat(angle: -0.33, axis: V3(1, 0, 0)); for _ in 0..<(12 * 120) where hard.jet.alive && !hard.jet.onGround { hard.input = FlightInput(roll: 0, pitch: -0.1, throttle: 0.5); hard.step(1 / 120) }
    check(!hard.jet.alive, "diving into the runway crashes")
    var clear = true
    for n in 1...Stage.all.count { let g = Game(sortie: n, layout: n); for k in 0...50 { let d = Float(k) * 100; for s in [Float(-1), 1] {
        if g.terrain.surface(0, Airbase.z + s * (Airbase.halfLength + d)) > Airbase.level + 5 + d * 0.052 { clear = false } } }
        if g.sams.contains(where: { flatLength($0.pos - Airbase.center) < SAMSite.launchRange }) { clear = false; print("  SAM reaches base on", n) } }
    check(clear, "every stage has clear approaches and a base out of SAM reach")
}
do { // however the stick is handled at lift-off, the jet leaves the runway once and stays up
    var bad: [String] = []
    for pull in [Float(0.25), 0.5, 0.8, 1] { for late in [Float(80), 95, 120] {
        let g = Game(sortie: 1); g.sams = []
        g.jet.pos = Airbase.center + V3(0, 2.9, 1300); g.jet.vel = V3(); g.jet.onGround = true; g.jet.gear = 1; g.jet.flaps = 1
        var lifts = 0, was = true, low: Float = 1e9, up = false, told = 0, last = ""
        for _ in 0..<(40 * 120) where g.jet.alive && g.agl < 260 {
            g.input = FlightInput(roll: 0, pitch: flatLength(g.jet.vel) > late ? (g.jet.pitchAngle > 0.5 ? 0 : pull) : 0, throttle: 1); g.step(1 / 120)
            if was && !g.jet.onGround { lifts += 1 }; was = g.jet.onGround
            if lifts > 0 { low = min(low, g.jet.vel.y) }; if g.jet.gear == 0 { up = true }
            if g.message != last { last = g.message; if last == "GEAR UP" { told += 1 } }
        }
        if !g.jet.alive || lifts != 1 || told != 1 || g.landings > 0 || low < -0.5 || !up { bad.append("pull \(pull) at \(late): alive \(g.jet.alive) lifts \(lifts) sink \(low) gear up \(up)") }
    } }
    check(bad.isEmpty, "take-off is clean, the wheels come up and are called once \(bad)")
}
do { // controller menus: one step per push, repeat while held, nothing carried over from flying
    var m = MenuPad(), n = 0
    func hold(_ t: Float, _ x: Float, _ y: Float) -> [Int] { var a = [0, 0]; for _ in 0..<Int(t * 60) { let d = m.step(1 / 60, x: x, y: y); a[0] += d.x; a[1] += d.y; n += 1 }; return a }
    check(hold(0.2, 0, 1) == [0, 1] && hold(0.1, 0, 0) == [0, 0] && hold(0.2, -0.9, 0.5) == [-1, 0], "a push of the stick moves the menu one step")
    _ = hold(0.1, 0, 0); let r = hold(1, 0, -1)[1]
    check(r <= -4 && r >= -5, "holding it repeats (\(-r) in a second)")
    m.reset()
    check(hold(1, 1, 0) == [0, 0] && hold(0.1, 0, 0) == [0, 0] && hold(0.1, 1, 0) == [1, 0], "a stick still held from flying does nothing until released")
}
do { // controller power: triggers hold it, letting go eases to an idle that still flies
    var v: Float = 1, t: Float = 0
    while v > PadPower.idle && t < 20 { v = PadPower.step(v, trigger: 0, rate: 1.8, 1 / 60); t += 1 / 60 }
    check(t > 3 && t < 5 && PadPower.step(0.5, trigger: 1, rate: 1.8, 0.1) > 0.6 && PadPower.step(0.5, trigger: -1, rate: 1.8, 1) == 0, "power eases to idle in \(t) s and the triggers move it")
    var a = Aircraft(), slow: Float = 1e9
    for _ in 0..<(180 * 120) { a.step(1 / 120, FlightInput(throttle: PadPower.idle)); slow = min(slow, a.speed) }
    check(slow > 115 && a.speed < 150 && !a.stalled, "level flight at idle settles at \(Int(a.speed * 1.944)) kt without stalling")
}
do { // several targets are spread out, and the moving ones stay on open ground
    var near: Float = 1e9, ok = true, spread: [Float] = [], trips: [Float] = [], straight: [Float] = []
    for n in 1...Stage.all.count { for l in 1...12 {
        let g = Game(sortie: n, layout: l), t = g.structures.filter(\.primary)
        if t.count != g.stage.targets || t.filter({ $0.route != nil }).count != g.stage.moving { ok = false }
        var least: Float = 1e9
        let ids = g.structures.indices.filter { g.structures[$0].primary }, first = g.movers.first?.left ?? 0
        for s in stride(from: Float(0), through: first, by: 15) { for i in ids { for k in ids where k > i { least = min(least, flatLength(g.place(i, at: s).pos - g.place(k, at: s).pos)) } } }
        for m in g.movers {
            let r = g.structures[m.index].route!, far = flatLength(g.place(m.index, at: 0).pos - r.end)
            trips.append(r.lane.length); straight.append(far)
        }
        if t.count > 1 { near = min(near, least); spread.append(least) }
        for i in g.structures.indices where g.structures[i].route != nil { for s in stride(from: Float(0), to: 640, by: 5) {
            let p = g.place(i, at: s).pos, sea = g.stage.map == .ocean, h = g.terrain.height(p.x, p.z)
            if sea ? h > -1 : (h < 3 || g.terrain.surface(p) > h + 0.1) { ok = false }
        } }
    } }
    print("  targets: closest pair \(Int(near)) m, typical closest \(Int(spread.sorted()[spread.count / 2])) m")
    trips.sort(); straight.sort()
    print("  journeys: \(Int(trips[0]))-\(Int(trips.last!)) m by road or sea (median \(Int(trips[trips.count / 2]))), \(Int(straight[0]))-\(Int(straight.last!)) m as the crow flies (median \(Int(straight[straight.count / 2])))")
    check(straight[0] > 2500 && straight[straight.count / 2] > 5000, "convoys and ships travel a long way")
    check(near > 1000, "targets are far apart (closest \(near) m)"); check(ok, "moving targets keep to clear ground and open sea")
}
do { // moving targets run to a deadline: steady speed, arriving once, on time, and not before
    var steady = true, once = true, times: [Int] = [], fails = 0, saved = 0, tries = 0, slowest: Float = 99, fastest: Float = 0
    for d in Difficulty.allCases { for n in 1...Stage.all.count where Stage.number(n).moving > 0 { for l in 1...4 {
        let g = Game(sortie: n, layout: l, difficulty: d)
        for m in g.movers {
            let r = g.structures[m.index].route!, end = r.deadline
            if d == .medium && l == 1 { times.append(Int(end)) }
            for t in stride(from: Float(0), to: end - 1, by: 2) {
                let v = flatLength(g.place(m.index, at: t + 0.5).pos - g.place(m.index, at: t).pos) / 0.5
                if v < 14 { print("   slow", n, l, m.index, t, v, r.speed) }; slowest = min(slowest, v); fastest = max(fastest, v); if v < 14 || v > 35 { steady = false }
                if t < end - 25 && flatLength(g.place(m.index, at: t).pos - r.end) < flatLength(g.place(m.index, at: end).pos - r.end) + 1 { once = false }
            }
        }
        g.sams = []; g.guns = []; let m = g.movers[0]; tries += 1
        g.jet.pos = V3(0, 3000, 9000); g.time = m.left - 0.5
        for _ in 0..<60 { g.jet.pos = V3(0, 3000, 9000); g.step(1 / 120) }
        let before = g.outcome == nil
        for _ in 0..<(5 * 120) { g.jet.pos = V3(0, 3000, 9000); g.step(1 / 120) }
        if before && g.outcome == .escaped && g.finished { fails += 1 }
        let h = Game(sortie: n, layout: l, difficulty: d); h.sams = []; h.guns = []
        for m in h.movers { h.structures[m.index].hp = 0 }
        h.time = 700; h.step(1 / 120); if h.outcome == nil { saved += 1 }
    } } }
    print("  arrival times on Medium:", times, "speeds", slowest, "to", fastest)
    check(steady, "moving targets keep a steady speed"); check(once, "they reach the destination only at the deadline")
    check(fails == tries, "one that arrives fails the mission (\(fails)/\(tries))"); check(saved == tries, "stopping them all in time does not")
}
do { // a guided bomb leads a moving target
    var hits = 0, tries = 0
    for n in Stage.all.indices.filter({ Stage.all[$0].moving > 0 }).map({ $0 + 1 }) { for l in 1...4 {
        let g = Game(sortie: n, layout: l); g.sams = []; g.guns = []
        let i = g.structures.indices.first { g.structures[$0].primary && g.structures[$0].route != nil }!, s = g.structures[i]
        g.jet.pos = s.pos + V3(0, 1500, 6500); g.jet.vel = V3(0, 0, -220); tries += 1
        for _ in 0..<(40 * 120) where g.jet.alive && g.structures[i].alive {
            let d = g.structures[i].pos - g.jet.pos, e = atan2f(d.x, -d.z) - g.jet.heading
            g.input = FlightInput(roll: clamp((clamp(e * 2, -0.5, 0.5) - g.jet.bankAngle) * 2, -1, 1), pitch: 0, throttle: 0.7)
            if g.bombsDropped == 0, let f = g.solveDrop(), let k = g.lock(f.point, f.time), k.structure == i, !g.blocked(k) { g.dropBomb() }
            g.step(1 / 120)
        }
        if !g.structures[i].alive && g.bombsDropped == 1 { hits += 1 }
    } }
    check(hits >= tries - 1, "one guided bomb kills a moving target (\(hits)/\(tries))")
}
do { // city targets hide among the towers: low level drops are mostly blocked, steep ones mostly get through
    /// Share of 24 headings from which a bomb released with the pipper on the target has a clear path.
    func open(_ height: Float, dive: Float) -> Float {
        var clear = 0, all = 0
        for name in ["DOWNTOWN", "LAST DANCE"] { for l in 1...3 {
            let g = Game(sortie: stage(name), layout: l); g.sams = []; g.guns = []
            for i in g.structures.indices where g.structures[i].primary && flatLength(g.structures[i].pos) < 3400 { for h in 0..<24 {
                let q = Quat(angle: Float(h) * .pi / 12, axis: V3(0, 1, 0)) * Quat(angle: -dive, axis: V3(1, 0, 0)), at = g.structures[i].pos
                g.jet.rot = q; g.jet.vel = g.jet.fwd * 220
                var p = g.jet.pos; p = at + V3(0, height, 0); var u = g.jet.vel, t = V3(0, height, 0)
                while t.y > 0 { Game.bombStep(&t, &u, 0.05) }
                p.x -= t.x; p.z -= t.z; g.jet.pos = p; all += 1
                if !g.blocked((at + V3(0, g.structures[i].half.y, 0), i)) { clear += 1 }
            } }
        } }
        return Float(clear) / Float(all)
    }
    let r = [(Float(300), Float(0)), (600, 0), (1000, 0), (1500, 0), (2500, 0), (1000, 0.5), (1000, 0.8)].map { ($0.0, $0.1, open($0.0, dive: $0.1)) }
    print("  city drops with a clear path:", r.map { "\(Int($0.0)) m \($0.1 == 0 ? "level" : "in a \(Int($0.1 * 57)) deg dive") \(Int($0.2 * 100))%" }.joined(separator: ", "))
    check(r[0].2 < 0.65 && r[6].2 > 0.9, "city towers block shallow drops but not steep ones")
}
do { // missiles turn harder the faster they fly, and less in thin air
    let g = Game(sortie: 1), m = Missile(site: g.sams[0], aim: V3(0, 5000, 0))
    func lim(_ v: Float, _ y: Float) -> Float { m.vel = V3(0, 0, -v); m.pos.y = y; return m.turnLimit / gravity }
    print("  missile turn limit in G at 1000 m:", [Float(250), 400, 550, 700, 850].map { "\(Int($0)) m/s \(Int(lim($0, 1000)))" })
    check(lim(700, 1000) > lim(350, 1000) * 3 && lim(500, 1000) > lim(500, 6000), "missile agility depends on speed and height")
}
// Bombs: release when the pipper crosses the target
do {
    let g = Game(sortie: 1); g.sams = []; g.jet.pos = V3(0, 900, 6000); g.input.throttle = 0.7
    var pred = V3()
    for _ in 0..<(60 * 120) {
        if g.bombsLeft == 8, let p = g.predictImpact(), p.z < 5 { pred = p; g.dropBomb() }
        g.step(1 / 120); if g.bombsLeft < 8 && g.bombs.isEmpty { break }
    }
    check(g.egress, "bomb released on the pipper destroys the bunker (predicted z \(pred.z))")
    g.jet.rot = Quat(angle: -g.egressHeading, axis: V3(0, 1, 0)); g.jet.vel = g.jet.fwd * 250
    for _ in 0..<(60 * 120) where g.outcome == nil { g.input.pitch = g.jet.pitchAngle < 0.3 ? 0.2 : 0; g.step(1 / 120) }
    check(g.outcome == .success, "flying out on the egress heading wins")
}
do { // guided release: drop as soon as the lock appears, well off to one side
    for (alt, side) in [(Float(900), Float(200)), (400, 120), (250, 60)] {
        let g = Game(sortie: 1); g.sams = []; g.input.throttle = 0.7
        // Run in over whichever heading has the lowest ground.
        let runs = (0..<36).map { Quat(angle: Float($0) * .pi / 18, axis: V3(0, 1, 0)) }
        func peak(_ q: Quat) -> Float { (0...35).map { let p = q.act(V3(side, 0, Float($0) * 100)); return g.terrain.surface(p) }.max()! }
        let run = runs.min { peak($0) < peak($1) }!
        g.jet.pos = run.act(V3(side, 0, 3500)) + V3(0, g.targetCenter.y + alt, 0)
        g.jet.rot = run; g.jet.vel = g.jet.fwd * 280
        var early: Float = 0
        for _ in 0..<(60 * 120) {
            if g.bombsLeft == 8, let s = g.solveDrop(), g.lockTarget(s.point, s.time) != nil { early = flatLength(s.point - g.targetCenter); g.dropBomb() }
            g.step(1 / 120); if g.bombsLeft < 8 && g.bombs.isEmpty { break }
        }
        check(g.egress, "guided bomb from \(Int(alt)) m hits though the crosshair was \(Int(early)) m off")
    }
    let g = Game(sortie: 1); g.sams = []; g.jet.pos = V3(900, 900, 5000)
    check(g.solveDrop().flatMap { g.lockTarget($0.point, $0.time) } == nil, "no lock when far off target")
}
// SAMs
func rate(_ p: (Aircraft, Missile?) -> FlightInput) -> (Int, Int) {
    var hits = 0
    let n = 90, l = NSLock()          // 10 ranges x 9 headings, each duel independent
    DispatchQueue.concurrentPerform(iterations: n) { k in
        let hit = duel(range: 3000 + 500 * Float(k / 9), bearing: -1.6 + 0.4 * Float(k % 9), pilot: p).0
        if hit { l.lock(); hits += 1; l.unlock() }
    }
    return (hits, n)
}
let s = rate(level)
check(Float(s.0) / Float(s.1) > 0.8, "non-maneuvering jet is usually hit (\(s.0)/\(s.1))")
for d in [Float(400), 700, 1000, 1400, 2000, 3000, 5000] { let r = rate(breaker(d)); print("  break turn at \(Int(d)) m: hit \(r.0)/\(r.1)") }
do { let r = rate(breaker(2500)); check(Float(r.0) / Float(r.1) < 0.4, "a well-timed break defeats most shots (\(r.0)/\(r.1) hit)") }
func held(_ x: Float, _ y: Float) -> (Aircraft, Missile?) -> FlightInput { { _, _ in FlightInput(roll: x, pitch: y, throttle: 1) } }
do {
    let r = rate(held(0.707 * (0.45 + 0.55 * 0.707), 0.707 * (0.65 + 0.35 * 0.707))); check(r.0 * 2 > r.1, "holding the stick at 45 degrees no longer beats missiles (\(r.0)/\(r.1) hit)")
    /// Fly straight and release one chaff at a set time before impact.
    func chaff(_ at: Float) -> Int {
        var hits = 0; let l = NSLock()
        DispatchQueue.concurrentPerform(iterations: 90) { k in
            let g = Game(sortie: 1), s = g.sams[0]; g.sams = [s]
            g.jet.pos = s.pos + V3(0, 2500, 3000 + 500 * Float(k / 9)); g.jet.rot = Quat(angle: -1.6 + 0.4 * Float(k % 9), axis: V3(0, 1, 0)); g.jet.vel = g.jet.fwd * 280
            s.seen = 5; s.lost = 0; s.los = true; g.launch(s); s.rounds = 0
            let m = g.missiles[0]
            for _ in 0..<(30 * 120) where !m.done && g.jet.hp > 99 {
                g.input = level(g.jet, m)
                if g.chaffLeft == g.chaffLoad && m.age > 1 && Game.timeToImpact(m, g.jet) < at { g.releaseChaff() }
                g.step(1 / 120)
            }
            if g.jet.hp < 99 { l.lock(); hits += 1; l.unlock() }
        }
        return hits
    }
    let c = [Float(0.5), 0.9, 1.4, 2, 2.8, 5, 8].map { ($0, chaff($0)) }
    print("  chaff released N s before impact, hits of 90:", c.map { "\($0.0)s \($0.1)" })
    check(c[2].1 < 15 && c[3].1 < 15 && c[4].1 < 15, "well-timed chaff saves a jet flying straight")
    check(c[0].1 > 55 && c[5].1 > 50 && c[6].1 > 50, "chaff too early or too late does not")
}
do { // sound: blasts are heard late, and missiles fall in pitch as they go by
    func delay(_ d: Float, away: Bool) -> Float? {
        let g = Game(sortie: 1); g.sams = []; g.guns = []; g.jet.pos = V3(0, 2500, 0); g.jet.rot = Quat(angle: 0, axis: V3(0, 1, 0)); g.jet.vel = g.jet.fwd * 250
        g.input.throttle = 0.7; g.explode(g.jet.pos + V3(0, 0, away ? d : -d), 10, sound: 1); g.events = []
        let t0 = g.time
        for _ in 0..<(60 * 120) { g.step(1 / 120); if g.events.contains(where: { if case .explosion = $0 { return true }; return false }) { return g.time - t0 } }
        return nil
    }
    let head = delay(2000, away: false) ?? -1, tail = delay(1000, away: true) ?? -1, now = delay(1, away: false) ?? -1
    print("  blast heard after: 2000 m ahead \(head) s, 1000 m behind \(tail) s, alongside \(now) s")
    check(abs(head - 2000 / (343 + 250)) < 0.3 && tail > 8 && now < 0.1, "explosions reach the jet at the speed of sound")
    let o = V3(), jet = V3(0, 0, -250)
    let inbound = Acoustics.doppler(source: V3(0, 0, 900), V3(0, 0, -800), listener: o, jet), gone = Acoustics.doppler(source: V3(0, 0, -900), V3(0, 0, -800), listener: o, jet)
    check(inbound > 1.8 && gone < 0.6 && abs(Acoustics.doppler(source: V3(0, 0, 900), jet, listener: o, jet) - 1) < 0.01, "missile pitch rises inbound (x\(inbound)) and drops once past (x\(gone))")
    /// A missile flying straight past a hovering listener: when it is first heard relative to passing, and the pitch before and after.
    func flyby(_ v: Float) -> (first: Float, before: Float?, after: Float?, last: Float) {
        let k = FlightLog.Track(.missile, 0, V3(100, 0, -2500)); var still = Aircraft(); still.pos = V3(); still.vel = V3()
        let pass = 2500 / v, end = pass * 1.6
        for i in 1...Int(end / FlightLog.trackStep) { k.points.append(V3(100, 0, -2500 + v * Float(i) * FlightLog.trackStep)) }
        var first: Float = 1e9, before: Float?, after: Float?, last: Float = 0
        for i in 0..<Int((end + 12) * 60) {
            let t = Float(i) / 60; if t >= end { k.end = end }
            if let h = Acoustics.hiss(k, now: t, still) { first = min(first, t - pass); last = t - end; if t < pass - 1 { before = h.pitch }; if t > pass + 1, after == nil { after = h.pitch } }
        }
        return (first, before, after, last)
    }
    let quick = flyby(700), slow = flyby(200)
    print("  missile heard from \(quick.first) s after passing at 700 m/s, \(slow.first) s at 200 m/s; lingers \(quick.last) s after it is gone")
check(quick.first < -0.5 && quick.before ?? 0 > 1.2 && quick.after ?? 9 < 0.8 && quick.last > 0.3 && quick.last < 3, "a fast missile is heard coming, late by its distance, then lower as it leaves")
    check(slow.first < -3 && slow.before ?? 0 > 1.2 && slow.after ?? 9 < 0.8, "a slower one is heard coming, higher in pitch, then lower")
    do {        // in real shots at a jet flying level, how much of the hiss is heard before the missile arrives
        var lead: [Float] = [], none = 0
        for k in 0..<40 {
            let g = Game(sortie: 1), s = g.sams[0]; g.sams = [s]
            g.jet.pos = s.pos + V3(0, 1500, 3000 + 400 * Float(k / 5)); g.jet.rot = Quat(angle: Float(k % 5) * 0.78, axis: V3(0, 1, 0)); g.jet.vel = g.jet.fwd * 250
            s.seen = 5; s.lost = 0; s.los = true; g.launch(s); s.rounds = 0; let m = g.missiles[0]; var heard: Float?
            for _ in 0..<(25 * 120) where !m.done { g.input = FlightInput(throttle: 0.7); g.step(1 / 120); if heard == nil, let h = Acoustics.hiss(m.track!, now: g.time, g.jet), h.level > 0.02 { heard = g.time } }
            if let h = heard { lead.append(g.time - h) } else { none += 1 }
        }
        let mid = lead.isEmpty ? 0 : lead.sorted()[lead.count / 2]
        check(none == 0 && mid > 1.2 && mid < 2.6, "the hiss warns of a missile \(mid) s before it arrives, not from the moment it is launched")
        print("  hiss heard before arrival in \(lead.count)/40 shots, median lead \(lead.isEmpty ? 0 : lead.sorted()[lead.count / 2]) s, silent \(none)")
    }
    func tone(_ pitch: Float) -> (Float, Float) {     // zero crossings as a stand-in for pitch, and loudness
        var v = HissVoice(), seed: UInt32 = 1, last: Float = 0, cross = 0, sum: Float = 0, peak: Float = 0
        for i in 0..<33000 {
            seed = seed &* 1664525 &+ 1013904223
            let x = v.next(Float(seed >> 16) / 32768 - 1, level: 1, pitch: pitch)
            if i > 11000 { if x * last < 0 { cross += 1 }; sum += x * x; peak = max(peak, abs(x)) }
            last = x
        }
        return (Float(cross) / 2 / (22000 / 11025), (sum / 22000).squareRoot())
    }
    let h = [Float(0.35), 0.6, 1, 1.5, 2, 2.8].map { tone($0) }
    print("  hiss Hz / loudness:", h.map { "\(Int($0.0)) / \($0.1)" })
    check(zip(h, h.dropFirst()).allSatisfy { $0.0 < $1.0 } && h.allSatisfy { $0.1 > 0.05 && $0.1 < 1 }, "hiss follows the pitch and stays steady")
}
do { // keyboard stick: taps are gentle, holds reach full, and letting go centres quickly
    func hold(_ t: Float) -> KeyStick { var k = KeyStick(); for _ in 0..<Int(t * 60) { k.step(1 / 60, x: 1, y: -1) }; return k }
    let tap = hold(0.07), full = hold(0.4)
    var back = full; for _ in 0..<10 { back.step(1 / 60, x: 0, y: 0) }
    var taps = KeyStick(), top: Float = 0; for i in 0..<120 { taps.step(1 / 60, x: i % 12 < 4 ? 1 : 0, y: 0); top = max(top, taps.x) }
    check(tap.x < 0.3 && tap.x > 0.1 && full.x == 1 && full.y == -1 && back.x == 0 && top < 0.35, "keyboard taps give light control and holds give full (tap \(tap.x), tapping peak \(top))")
}
do { // landing needles point toward the centreline and the glide path, from either end of the runway
    var ok = true
    for dir in [Float(1), -1] { for x in [Float(-150), 150] { for up in [Float(-40), 40] {
        let g = Game(sortie: 1), out: Float = 3000
        g.bombsLeft = 0
        g.jet.pos = V3(x, Airbase.restHeight + out * 0.052 + up, Airbase.z - dir * (Airbase.halfLength - 400 + out))
        g.jet.rot = Quat(angle: dir > 0 ? .pi : 0, axis: V3(0, 1, 0)); g.jet.vel = g.jet.fwd * 115
        let toRight = dot(V3(-x, 0, 0), g.jet.rot.act(V3(1, 0, 0))) > 0
        guard let n = g.ils else { ok = false; continue }
        if (n.course > 0) != toRight || (n.slope > 0) != (up < 0) || abs(n.course) >= 1 || abs(n.slope) >= 1 { ok = false }
        g.jet.pos.x = 0; g.jet.pos.y -= up
        if let m = g.ils, abs(m.course) < 0.01, abs(m.slope) < 0.01 {} else { ok = false }
        g.jet.vel = -g.jet.vel; if g.ils != nil { ok = false }
    } } }
    check(ok, "landing needles point the right way, centre on the path, and hide when flying away")
}
do { // lead: the missile's heading must point ahead of a crossing jet, not at it
    let g = Game(sortie: 1); let s = g.sams[0]; g.sams = [s]
    g.jet.pos = s.pos + V3(-1500, 2000, 4500); g.jet.rot = Quat(angle: -.pi / 2, axis: V3(0, 1, 0)); g.jet.vel = g.jet.fwd * 280
    s.seen = 5; s.lost = 0; s.los = true; g.launch(s)
    let m = g.missiles[0]
    for _ in 0..<(4 * 120) { g.step(1 / 120) }
    let toJet = normalize(g.jet.pos - m.pos), lead = dot(normalize(m.vel) - toJet, normalize(g.jet.vel))
    check(lead > 0.15, "missile leads a crossing target (\(asinf(lead) * 57.3) deg ahead)")
}
for n in 1...Stage.all.count {
    let g = Game(sortie: n)
    let hidden = g.sams.filter { !g.terrain.lineOfSight($0.antenna, V3(0, 60 + g.terrain.surface(0, 6000), 6000)) }.count
    print("  sortie \(n): \(g.sams.count) SAMs, target elev \(Int(g.targetCenter.y)), peak \(Int(g.terrain.h.max()!)), low jet masked from \(hidden)")
    check(g.sams.allSatisfy { $0.pos.y > 5 }, "sites are on land")
}
let lock = NSLock()
// A simple bot: fly to the target, break across incoming missiles, bomb on the pipper, leave.
/// The recording has to match what actually happened.
func unsound(_ g: Game) -> String? {
    let l = g.log
    if l.tracks.filter({ $0.kind == .bomb }).count != g.bombsDropped { return "bombs" }
    if l.structureLost.count != g.structures.filter({ !$0.alive }).count { return "structures" }
    if l.siteLost.count != g.samsKilled { return "sites \(l.siteLost) \(g.samsKilled)" }
    let open = l.tracks.filter({ $0.end == nil }).count
    if open != g.missiles.count + g.bombs.count { return "open \(open) live \(g.missiles.count) \(g.bombs.count)" }
    let gap = l.sample(l.jetEnd).map { distance($0.pos, l.jet.last!.pos) } ?? 99
    return gap < 1 ? nil : "end gap \(gap) of \(l.jet.count)"
}
/// Expert evasion: try breaks in several directions and delays against copies of the incoming missiles,
/// and return the input for right now, or nil to carry on with the mission.
func evade(_ g: Game, _ mission: FlightInput, _ danger: inout Bool) -> FlightInput? {
    danger = false
    let close = g.inbound.filter { m in
        let d = g.jet.pos - m.pos, closing = dot(m.vel - g.jet.vel, normalize(d))
        return closing > 50 && length(d) / closing < 4.5
    }
    guard !close.isEmpty else { return nil }
    func pull(_ j: Aircraft, _ bank: Float) -> FlightInput {
        let e = atan2f(sinf(bank - j.bankAngle), cosf(bank - j.bankAngle))
        return FlightInput(roll: clamp(e * 2.5, -1, 1), pitch: abs(e) < 0.7 ? 1 : 0.2, throttle: 1)
    }
    /// Smallest miss over all missiles, or a negative number for hitting the ground.
    func outcome(_ bank: Float?, _ delay: Float) -> Float {
        var j = g.jet, worst: Float = 60, t: Float = 0
        var ms = close.map { $0.copy() }
        let dt: Float = 1 / 60
        while t < 5 && !ms.isEmpty {
            j.step(dt, t < delay || bank == nil ? mission : pull(j, bank!))
            if Int(t * 60) % 6 == 0 && j.pos.y < g.terrain.surface(j.pos) + 25 { return -1 }
            for m in ms {
                let miss = m.step(dt, j)
                if m.age > 0.8 { worst = min(worst, miss) }
            }
            ms.removeAll { dot(j.pos - $0.pos, j.vel - $0.vel) > 0 }
            t += dt
        }
        let end = j.pos + j.vel * 2
        return end.y < g.terrain.surface(end) + 20 ? min(worst, 3) : worst
    }
    let safe: Float = 28
    if outcome(nil, 0) >= safe { return nil }
    var best: (Float, Float, Float) = (-2, 0, 0)
    for delay in [Float(1.4), 0.7, 0] { for deg in [Float(-150), -110, -80, -50, 0, 50, 80, 110, 150] {
        let o = min(outcome(deg * .pi / 180, delay), safe + 6)
        if o > best.0 + 0.5 { best = (o, deg * .pi / 180, delay) }
    } }
    danger = best.0 < 16
    return best.2 > 0 ? nil : pull(g.jet, best.1)
}
/// A point to steer for when leaving `p` behind: round to the nearer side first, never over the top or into the ground.
func runFrom(_ p: V3, _ j: Aircraft) -> V3 {
    let away = atan2f(j.pos.x - p.x, -(j.pos.z - p.z)), off = atan2f(sinf(away - j.heading), cosf(away - j.heading)), h = j.heading + clamp(off, -1.4, 1.4)
    return j.pos + V3(sinf(h), 0, -cosf(h)) * 6000
}
/// `nonstop` is a more careful pilot who never goes home: one tank, one load of bombs, dry power unless threatened.
func fly(sortie: Int, offset: Float, layout: Int, nonstop: Bool = false, level: Difficulty = botLevel) -> Game {
    let g = Game(sortie: sortie, layout: layout, difficulty: level, airframe: botJet)
    g.jet.pos.x = offset
    var danger = false
    var tick = 0, dodge: FlightInput?
    var lastDrop: Float = -9, peak = 0, stops = 0, fuelStops = 0, used: Float = 0
    while !g.finished && g.time < 1200 {
        peak = max(peak, Set(g.inbound.map { ObjectIdentifier($0.site) }).count)
        let j = g.jet
        var want = V3()
        var gain: Float = 4
        let threat = g.inbound.min { distance($0.pos, j.pos) < distance($1.pos, j.pos) }
        if !nonstop, let m = threat, distance(m.pos, j.pos) < 2100 {
            let los = normalize(m.pos - j.pos)
            want = normalize(cross(los, V3(0, 1, 0)) * (dot(cross(los, V3(0, 1, 0)), j.right) > 0 ? 1 : -1) + V3(0, 0.25, 0)); gain = 30
        } else if !nonstop && !g.egress && g.needsBase {
            // Go home. Landing itself is tested separately, so arrival counts as a 60 s stop.
            let d = Airbase.center - j.pos, flat = max(flatLength(d), 1)
            var floor: Float = 0
            for k in 1...12 { floor = max(floor, g.terrain.surface(j.pos + j.vel * Float(k) * 0.7)) }
            want = normalize(V3(d.x / flat, clamp((floor + 330 - j.pos.y) / 1200, -0.3, 0.5), d.z / flat))
            if flat < 900 { used += 1 - g.jet.fuel; if g.jet.fuel < Game.lowFuel { fuelStops += 1 }; g.jet.fuel = 1; g.jet.hp = 100; g.chaffLeft = g.chaffLoad; g.bombsLeft = g.fullLoad; g.time += 60; stops += 1 }
        } else {
            // The strike: straight in, fire as soon as it locks, then away until the shockwave has passed.
            let running = g.nukeInFlight != nil || g.shocks.contains { $0.nuclear && !$0.reachedJet && g.time - $0.born < 25 }
            if g.strikeCue == .ready { g.dropBomb() }
            let flee = (running || g.strikeCue == .tooClose) ? g.strikeTarget.map { runFrom($0.pos, j) } : nil
            // With a bomb already falling on one target, press on to the next, as a person would.
            let falling = Set((g.bombs.map(\.target) + g.bayQueue.map { $0?.structure }).compactMap { $0 }), open = g.structures.indices.filter { g.structures[$0].primary && g.structures[$0].alive && (nonstop || !falling.contains($0)) }
            let t = flee ?? g.movers.first(where: { $0.left < 130 && (nonstop || !falling.contains($0.index)) }).map { g.structures[$0.index].pos } ?? (open.isEmpty ? g.structures.indices.filter { g.structures[$0].primary && g.structures[$0].alive } : open).map { g.structures[$0] }.min { flatLength($0.pos - j.pos) < flatLength($1.pos - j.pos) }?.pos ?? (g.exitPoint + g.egressDir * 1500)
            let d = t - j.pos, flat = flatLength(d)
            var floor: Float = 0
            for k in 1...12 { floor = max(floor, g.terrain.surface(j.pos + j.vel * Float(k) * 0.7)) }
            want = normalize(V3(d.x / flat, clamp((floor + (g.strikeOn ? 700 : g.stage.map == .city && !g.egress ? 1300 : 330) - j.pos.y) / 1200, -0.3, 0.5), d.z / flat))
            // Too close to turn in: extend before coming back around.
            if !g.egress && flee == nil && !g.strikeOn && flat < (g.stage.map == .city ? 5200 : 2200) && dot(V3(j.fwd.x, 0, j.fwd.z), d / flat) < 0.6 { want.x = j.fwd.x; want.z = j.fwd.z }
            if !g.egress && !g.strikeOn, let s = g.solveDrop(), let k = g.lock(s.point, s.time), flatLength(k.point - t) < 5, !g.blocked(k), g.bayQueue.isEmpty, g.time - lastDrop > 1.2, !g.bombs.contains(where: { $0.aim.map { flatLength($0 - t) < 5 } ?? false }) { g.dropBomb(); lastDrop = g.time }
        }
        if [Float(0.5), 1, 2, 3, 4, 5].contains(where: { let q = j.pos + j.vel * $0; return q.y - g.terrain.surface(q) < 60 + 25 * $0 }) { want = V3(j.fwd.x, 0.9, j.fwd.z); gain = 30; want = normalize(want) }
        let b = j.rot.inverse.act(want), off = acosf(clamp(-b.z, -1, 1))
        let roll = off < 0.02 ? -j.bankAngle : atan2f(b.x, b.y)
        g.input = FlightInput(roll: clamp(roll * 1.5, -1, 1), pitch: abs(roll) < 0.8 ? clamp(off * gain, 0, 1) : 0.1, throttle: nonstop && threat == nil ? 0.79 : 0.95)
        if let m = threat, (1.3...2.6).contains(Game.timeToImpact(m, j)), !nonstop || danger { g.releaseChaff() }
        if nonstop {
            if tick % 6 == 0 { dodge = evade(g, g.input, &danger) }
            if let d = dodge { g.input = d }
            tick += 1
        }
        for _ in 0..<4 { g.step(1 / 120) }
        g.events.removeAll(); g.particles.removeAll()
    }
    if nonstop { return g }
    lock.lock(); peaks[sortie, default: []].append(peak); landings[sortie, default: 0] += stops; medals[sortie, default: []].append(g.medal.rawValue); won.formUnion(g.trophies.filter { $0 != .longHaul || stops == 0 }.map(\.rawValue)); if let why = unsound(g) { badLogs += 1; print("  bad log", sortie, layout, why) }; aaDamage[sortie, default: 0] += g.aaDamage; refuels[sortie, default: 0] += fuelStops > 0 ? 1 : 0; if g.outcome == .success { burned[sortie, default: []].append(used + 1 - g.jet.fuel) }; lock.unlock()
    return g
}
var peaks: [Int: [Int]] = [:]
let botLevel = Difficulty(rawValue: Int(ProcessInfo.processInfo.environment["LEVEL"] ?? "1")!)!      // LEVEL=0...3 flies the bots on another difficulty
let botJet = Airframe(rawValue: Int(ProcessInfo.processInfo.environment["JET"] ?? "0")!)!            // JET=2 flies them in another jet
var landings: [Int: Int] = [:]
var medals: [Int: [Int]] = [:], won: Set<String> = [], badLogs = 0, aaDamage: [Int: Float] = [:]
var refuels: [Int: Int] = [:], burned: [Int: [Float]] = [:]
var firstWins = 0
let sorties = Stage.all.count, runs = 32      // every run is a different random SAM layout
var games = [Game?](repeating: nil, count: sorties * runs)
DispatchQueue.concurrentPerform(iterations: games.count) { k in
    let g = fly(sortie: k / runs + 1, offset: -6000 + 12000 * Float(k % runs) / Float(runs - 1), layout: k % runs + 1)
    lock.lock(); games[k] = g; lock.unlock()
}
for n in 1...sorties {
    let r = games[((n - 1) * runs)..<(n * runs)].map { $0! }
    let wins = r.filter { $0.outcome == .success }.count; if n == 1 { firstWins = wins }
    check((wins >= 6 || botLevel.rawValue > 1) && peaks[n]!.contains { $0 > 1 }, "sortie \(n) is winnable (\(wins)/\(r.count)) with several sites firing together")
    func c(_ o: Outcome) -> Int { r.filter { $0.outcome == o }.count }
    print("  bot \(n) \(Stage.number(n).name): won \(wins)/\(r.count), shot down \(c(.shotDown)), crashed \(c(.crashed)), target got through \(c(.escaped)), unfinished \(r.filter { $0.outcome == nil }.count), base stops \(landings[n]!), runs refuelled \(refuels[n]!), tanks used in wins: median \({ $0.isEmpty ? -1 : $0[$0.count / 2] }(burned[n, default: []].sorted())) max \((burned[n, default: []].max() ?? -1)), evaded \(r.map(\.evaded).reduce(0, +)), avg \(Int(r.map(\.time).reduce(0, +)) / r.count) s, most sites firing at once \(peaks[n]!.max()!), runs with 2+ \(peaks[n]!.filter { $0 > 1 }.count)")
}
check(firstWins >= 22 || botLevel.rawValue > 1, "sortie 1 is comfortable for a simple bot")
var inside = true, distinct = true, closest: Float = 1e9
for n in 1...sorties {
    let stage = Stage.number(n), zone = SAMZone.of(stage.map)
    var firsts = Set<Float>()
    for k in 1...100 {
        var r = RNG(stage.id * 7919 + k * 104729)
        let p = Game.placeSites(stage.sams, zone, seed: stage.id * 31 + 5, map: stage.map, &r)
        inside = inside && p.count == stage.sams && p.allSatisfy { zone.allows($0, height: Terrain.natural($0.x, $0.y, seed: stage.id * 31 + 5, map: stage.map)) }
        for i in p.indices { for j in p.indices where j > i { closest = min(closest, simd_distance(p[i], p[j])) } }
        firsts.insert(p[0].x)
    }
    distinct = distinct && firsts.count == 100
}
// The ONE TANK trophy must be earnable: every stage can be won with no landing, with fuel to spare.
let solo = 24
var soloGames = [Game?](repeating: nil, count: sorties * solo)
DispatchQueue.concurrentPerform(iterations: soloGames.count) { k in
    let g = fly(sortie: k / solo + 1, offset: -6000 + 12000 * Float(k % solo) / Float(solo - 1), layout: 500 + k % solo, nonstop: true)
    lock.lock(); soloGames[k] = g; lock.unlock()
}
for n in 1...sorties {
    let r = soloGames[((n - 1) * solo)..<(n * solo)].map { $0! }, w = r.filter { $0.outcome == .success }
    let left = w.map { Int($0.jet.fuel * 100) }.sorted()
    print("  nonstop \(n): won \(w.count)/\(solo), got through \(r.filter { $0.outcome == .escaped }.count), fuel left in wins \(left.first ?? -1)-\(left.last ?? -1)% (median \(left.isEmpty ? -1 : left[left.count / 2])%), lost with bombs gone \(r.filter { $0.outcome != .success && $0.bombsLeft == 0 }.count), lost dry \(r.filter { $0.outcome != .success && $0.jet.fuel <= 0 }.count)")
    if botJet.bombs(botLevel) <= Stage.number(n).targets { continue }      // too few bombs to spare one: this jet goes home for more
    check(w.count >= (botJet == .ghost ? 1 : 2) && (left.first ?? 0) >= (n < Game.firstStrike ? 20 : 5) && (left.isEmpty ? 0 : left[left.count / 2]) >= 35 && w.allSatisfy { $0.landings == 0 && $0.jet.fuel > 0 }, "stage \(n) can be won on one tank without landing")
}
for n in 1...9 {
    let b = burned[n, default: []], ok = b.filter { $0 <= 1 }.count
    check(ok * 4 >= b.count * (botJet == .striker ? 3 : 2), "sortie \(n) fits on one tank in \(ok)/\(b.count) wins")
}
for n in 1...sorties { let m = medals[n]!; print("  medals stage \(n): gold \(m.filter { $0 == 3 }.count), silver \(m.filter { $0 == 2 }.count), bronze \(m.filter { $0 == 1 }.count), none \(m.filter { $0 == 0 }.count)") }
print("  average AA damage per run:", (1...sorties).map { Int(aaDamage[$0]! / Float(runs)) })
print("  trophies the bot earned:", won.sorted())
print("  DIFFICULTY (higher is harder):", (1...sorties).map { n -> (String, Float) in
    let r = games[((n - 1) * runs)..<(n * runs)].map { $0! }, e = soloGames[((n - 1) * solo)..<(n * solo)].map { $0! }
    func mean(_ x: [Float]) -> Float { x.reduce(0, +) / Float(x.count) }
    let v = 100 * mean(r.map { $0.outcome == .success ? 0 : 1 }) + 100 * mean(e.map { $0.outcome == .success ? 0 : 1 }) + 0.5 * mean(r.map(\.damageTaken)) + 0.5 * mean(e.map(\.damageTaken)) + 0.1 * mean(r.map(\.time))
    return (Stage.number(n).name, v)
}.map { "\($0.0) \(Int($0.1))" }.joined(separator: ", "))
check(badLogs == 0, "every flight recording matches its mission (\(badLogs) bad)")
check(botLevel.rawValue > 1 || (1...sorties).allSatisfy { medals[$0]!.contains(3) || medals[$0]!.contains(2) }, "silver or better is reachable on every stage")
do {
    let g = Game(sortie: 3); g.sams = []; g.input = FlightInput(roll: 0, pitch: 0, throttle: 0.7)
    for _ in 0..<(5 * 120) { g.step(1 / 120) }
    check(distance(g.log.sample(2.5)!.pos, g.log.jet[25].pos) < 1 && abs(g.log.length - 5) < 0.05, "replay time lines up with mission time")
}
var strip = true
for n in 1...sorties {
    let g = Game(sortie: n, layout: n)
    if g.structures.contains(where: { Airbase.contains($0.pos + V3($0.half.x, 0, 0)) || Airbase.contains($0.pos - V3($0.half.x, 0, 0)) }) { strip = false }
    if g.terrain.buildings.contains(where: { Airbase.keepClear($0.x, $0.z) }) { strip = false }
    for x in stride(from: -Airbase.halfWidth, through: Airbase.halfWidth, by: 20) { for z in stride(from: -Airbase.halfLength, through: Airbase.halfLength, by: 50) {
        if abs(g.terrain.surface(x, Airbase.z + z) - Airbase.level) > 0.1 { strip = false }
    } }
}
check(strip, "the runway is flat and empty on every stage")
check(inside, "\(sorties * 100) random layouts all stay inside their zones (closest pair \(Int(closest)) m)")
check(distinct, "every try gets a new layout")
do { // Doppler on explosions and gunfire, which stand still while the jet moves
    var up = Aircraft(); up.pos = V3(0, 500, 1500); up.vel = V3(0, 0, -250); var away = up; away.vel = V3(0, 0, 250)
    let near = Acoustics.doppler(source: V3(0, 0, 0), V3(), listener: up.pos, up.vel), gone = Acoustics.doppler(source: V3(0, 0, 0), V3(), listener: away.pos, away.vel)
    check(near > 1.4 && gone < 0.7, "a bang ahead sounds higher (x\(near)), one behind lower (x\(gone))")
}
check(Difficulty.allCases.map { Game(sortie: 1, difficulty: $0).chaffLeft } == [6, 5, 4, 3], "chaff: 6 on Easy, 5 on Medium, 4 on Hard, 3 on Top Gun")
do { // the way out
    var full = true, safe = true, quiet = true, sectors = Set<Int>(), near = true, guarded = true
    for d in Difficulty.allCases { for n in 1...sorties { for l in 1...12 {
        let g = Game(sortie: n, layout: l, difficulty: d), a = g.sams.filter { $0.ambush && !$0.shield }, ring = g.sams.filter(\.shield)
        guarded = guarded && ring.count == (n >= Game.firstStrike ? Game.guards(d) : 0) && ring.allSatisfy { !$0.awake && flatLength($0.pos - Airbase.center) > SAMSite.launchRange && flatLength($0.pos - g.strikeTarget!.pos) < 3300 }
        full = full && a.count == d.egressSites(n) && g.sams.count - a.count - ring.count == Stage.number(n).sams + d.extraSites(n)
        safe = safe && flatLength(g.exitPoint - Airbase.center) > 9000 && a.allSatisfy { flatLength($0.pos - Airbase.center) > SAMSite.launchRange }
        near = near && a.allSatisfy { let q = $0.pos - g.targetCenter; return dot(q, g.egressDir) > 2500 && abs(q.x * g.egressDir.z - q.z * g.egressDir.x) < 2400 }
        quiet = quiet && a.allSatisfy { !$0.awake && !$0.step(1, g.jet, g.terrain) }
        sectors.insert(g.exitDegrees / 30)
    } } }
    check(guarded, "the hidden target of missions 10-13 has its full ring of sleeping sites, out of reach of the base")
    check(full, "every layout gets its full set of sites on all difficulties")
    check(safe, "the way out and its sites stay clear of the base")
    check(near, "egress sites sit along the heading out")
    check(quiet, "egress sites are silent until the targets are gone")
    check(sectors.count >= 8, "the heading out varies (\(sectors.count) of 12 sectors)")
    let g = Game(sortie: 1, layout: 5); g.guns = []
    for i in g.structures.indices where g.structures[i].primary { g.structures[i].hp = 0 }
    for s in g.sams where !s.ambush { s.state = .dead }
    g.jet.pos = g.targetCenter - g.egressDir * 9500 + V3(0, 1500, 0)
    g.step(1 / 120)
    check(g.sams.filter(\.ambush).allSatisfy(\.awake) && g.outcome == nil, "destroying the last target wakes the egress sites; the wrong way out does not win")
    g.jet.pos = g.exitPoint + g.egressDir * 100 + V3(0, 1500, 0); g.step(1 / 120)
    check(g.outcome == .success, "reaching the exit wins")
}
do { // the nuclear strike, start to finish
    var early = true, refused = true, swap = true, hp: [Float: [Float]] = [:], fired: [Float] = [], flights: [Float] = [], lines: [String] = [], slack: [Float] = []
    for n in Game.firstStrike...sorties { for l in 1...6 { for wait in [Float(0), 2, 4, 99] {      // seconds before turning away
        let g = Game(sortie: n, layout: l, airframe: botJet); g.guns = []
        let plant = g.strikeTarget!
        early = early && !plant.primary && !g.strikeOn
        g.bombsLeft = 5; g.skipToStrike()
        g.step(1 / 120)
        swap = swap && g.strikeOn && !g.egress && g.outcome == nil && g.bombsLeft == 1 && g.bombsSpared == 5 && g.sams.filter(\.shield).allSatisfy(\.awake)
        g.dropBomb(); refused = refused && g.bombsLeft == 1 && g.strikeCue == .tooFar
        var shot: Float = -1, boomed = false
        for _ in 0..<(100 * 30) where g.jet.alive {
            for s in g.sams { s.cooldown = 1e6 }
            let j = g.jet
            if g.strikeCue == .ready { fired.append(flatLength(plant.pos - j.pos)); g.dropBomb(); shot = g.time }
            if !boomed, g.shocks.contains(where: \.nuclear) { boomed = true; flights.append(g.time - shot) }
            let to = (shot >= 0 && g.time - shot >= wait ? runFrom(plant.pos, j) : plant.pos) - j.pos, flat = max(flatLength(to), 1)
            var floor: Float = 0; for k in 0...12 { floor = max(floor, g.terrain.surface(j.pos + j.vel * Float(k) * 0.7)) }
            let want = normalize(V3(to.x / flat, clamp((floor + 500 - j.pos.y) / 1500, -0.25, 0.5), to.z / flat))
            let b = j.rot.inverse.act(want), off = acosf(clamp(-b.z, -1, 1)), roll = off < 0.02 ? -j.bankAngle : atan2f(b.x, b.y)
            g.input = FlightInput(roll: clamp(roll * 1.5, -1, 1), pitch: abs(roll) < 0.8 ? clamp(off * 4, 0, 1) : 0.1, throttle: 0.95)
            for _ in 0..<4 { g.step(1 / 120) }
            g.events.removeAll(); g.particles.removeAll()
            if let w = g.shocks.first(where: { $0.nuclear && $0.reachedJet }), g.egress { if wait == 0 { slack.append(distance(w.pos, g.jet.pos) - Game.safeRadius) }; break }
        }
        hp[wait, default: []].append(g.jet.hp)
        if wait < 99, !boomed || !g.egress && g.jet.alive || g.sams.contains(where: { $0.shield && $0.alive }) && g.jet.alive { lines.append("   strike \(n) \(l) wait \(wait): hp \(g.jet.hp) fired \(shot) boom \(boomed) done \(g.egress)") }
    } } }
    lines.forEach { print($0) }
    fired.sort(); flights.sort()
    print("  strike: fired at \(Int(fired.first ?? 0))-\(Int(fired.last ?? 0)) m, \(flights.first ?? 0)-\(flights.last ?? 0) s to impact")
    for w in [Float(0), 2, 4, 99] { let h = hp[w]!.sorted(); print("    turning away after \(w) s: health left \(Int(h[0]))-\(Int(h.last!)) (median \(Int(h[h.count / 2])))") }
    check(early && swap, "destroying the last target reveals the next one, wakes its guards and swaps any bombs left for one nuclear missile")
    check(refused, "the nuclear missile cannot be fired without a lock")
    check(hp[0]!.filter { $0 >= 90 }.count >= 22, "firing on lock and turning away at once escapes the blast"); check(hp[99]!.filter { $0 <= 0 }.count >= 22, "flying on does not")
    let two = hp[2]!.sorted()[12], late = hp[4]!.sorted()[12]
    check(two < 95 && two > (botJet == .ghost ? 45 : 55) && late < 60, "hesitating costs health (2 s: \(two) left, 4 s: \(late) left)")
    slack.sort(); print("    the wave catches a jet that turned at once \(Int(slack.first ?? 0))-\(Int(slack.last ?? 0)) m past the edge (median \(Int(slack[slack.count / 2])))")
    check(lines.isEmpty, "every missile reaches its target and levels the defences")
}
do { // the two jets
    check(Airframe.allCases.allSatisfy { k in Difficulty.allCases.allSatisfy { d in (1...sorties).allSatisfy { let g = Game(sortie: $0, difficulty: d, airframe: k); return g.bombsLeft >= g.targetsLeft && g.bombsLeft == g.fullLoad } } }, "no jet ever takes off with fewer bombs than targets")
    let js = Airframe.allCases.map { Game(sortie: 1, airframe: $0) }
    check(js.map(\.bombsLeft) == [8, 6] && js.map(\.chaffLeft) == [5, 4], "on Medium: 8 and 6 bombs; 5 and 4 chaff")
    check(Difficulty.allCases.allSatisfy { d in let a = Airframe.allCases.map { Game(sortie: 1, difficulty: d, airframe: $0) }; return a[1].chaffLeft == a[0].chaffLeft - 1 && a[1].bombsLeft < a[0].bombsLeft }, "every difficulty has its own loads, the Ghost's smaller than the Striker's")
    func hits(_ k: Airframe) -> Int { let g = Game(sortie: 1, airframe: k); var n = 0; while g.jet.alive { g.damageJet(45); n += 1 }; return n }
    check(hits(.ghost) < hits(.striker), "missile hits survived: \(Airframe.allCases.map { hits($0) - 1 })")
    func turn(_ k: Airframe, _ v: Float) -> Float { var a = Aircraft(); a.kind = k; a.pos.y = 4000; a.vel = V3(0, 0, -v); var b: Float = 0
        for _ in 0..<90 { let f = a.fwd; a.step(1 / 120, FlightInput(pitch: 1, throttle: 1)); b = max(b, acosf(min(1, dot(f, a.fwd))) * 120 * 57.3) }; return b }
    func roll(_ k: Airframe) -> Float { var a = Aircraft(); a.kind = k; for _ in 0..<60 { a.step(1 / 120, FlightInput(roll: 1)) }; return a.rollRate }
    let vs: [Float] = [130, 160, 200, 250, 300]
    for k in Airframe.allCases { print("  \(k.name): pitch deg/s", vs.map { Int(turn(k, $0)) }, "roll", roll(k)) }
    check(vs.allSatisfy { turn(.ghost, $0) > turn(.striker, $0) } && roll(.ghost) > roll(.striker), "the Ghost handles best")
    for k in Airframe.allCases {
        func settle(_ t: Float, _ v: Float) -> (Float, Bool) { var a = Aircraft(); a.kind = k; a.vel = V3(0, 0, -v); var ok = true; for _ in 0..<(150 * 120) { a.pos.y = 1000; a.step(1 / 120, FlightInput(throttle: t)); ok = ok && !a.stalled }; return (a.speed, ok) }
        let idle = settle(PadPower.idle, 250), cruise = settle(0.7, 250), top = settle(1, 250)
        print("  \(k.name): idle \(Int(idle.0 * 1.944)) kt, cruise \(Int(cruise.0 * 1.944)), top \(Int(top.0 * 1.944))"); check(idle.1 && idle.0 > 105, "\(k.name) flies level at idle power")
    }
    /// How far away a site first notices a jet flying straight at it.
    func seenAt(_ k: Airframe, bay: Bool) -> Float {
        let g = Game(sortie: 1, airframe: k), s = g.sams[0]; g.sams = [s]; g.guns = []; s.cooldown = 99
        g.jet.pos = s.pos + V3(0, 2500, 11000); g.jet.vel = V3(0, 0, -280)
        for _ in 0..<(60 * 120) { if bay { g.bayUntil = g.time + 1 }; g.input = level(g.jet, nil); g.step(1 / 120); if s.state != .search { return distance(s.pos, g.jet.pos) } }
        return 0
    }
    let far = seenAt(.striker, bay: false), near = seenAt(.ghost, bay: false), open = seenAt(.ghost, bay: true)
    print("  first seen at: Striker \(Int(far)) m, Ghost \(Int(near)) m, Ghost with its bay open \(Int(open)) m")
    check(near < far * 0.45 && near > 1500 && open > far * 0.9, "SAMs find the Ghost only up close, unless its bay is open")
    // One bomb: how long the doors are open, when it leaves, and who shoots, with four sites in reach.
    var shots = 0, tries = 0, openFor: Float = 0, left: Float = 0, hit = 0, guided = 0
    for l in 1...300 {
        let g = Game(sortie: 1, layout: l % 10 + 1, airframe: .ghost); g.guns = []; g.rng = RNG(l * 77 + 5); for _ in 0..<8 { _ = g.rng.next() }
        let s = g.sams.filter { !$0.ambush }.prefix(3); g.sams = Array(s); for x in s { x.cooldown = 0 }
        g.jet.pos = s[0].pos + V3(0, 3500, 6500); g.jet.vel = V3(0, 0, -250)
        for _ in 0..<60 { g.input = level(g.jet, nil); g.step(1 / 120) }
        guard s.filter(\.inReach).count == 3, g.missiles.isEmpty else { continue }
        tries += 1; let t0 = g.time; g.dropBomb(); check2(g.bombsLeft == 6)
        var fired = false, a: Float = 0
        for _ in 0..<(3 * 120) { g.step(1 / 120); if g.bay > 0 { a = g.time - t0 }; if g.bombsLeft == 5 && left == 0 { left = g.time - t0 }; fired = fired || !g.missiles.isEmpty }
        openFor = max(openFor, a); if fired { shots += 1; if g.missiles.contains(where: \.guiding) { guided += 1 } }
        if g.jet.hp < 100 { hit += 1 }
    }
    print("  bay: bomb leaves after \(left) s, exposed \(openFor) s; three sites in reach answered in \(shots)/\(tries) drops, still guiding afterwards \(guided)")
    check(abs(openFor - 2) < 0.1 && abs(left - 0.5) < 0.05, "one bomb leaves the bay open for two seconds")
    check(shots * 100 > tries * 20 && shots * 100 < tries * 60 && guided * 10 >= shots * 9, "chance decides whether a SAM fires, and its missile keeps tracking")
    var good = 0
    for l in 1...12 {
        let g = Game(sortie: 1, layout: l, airframe: .ghost); g.sams = []; g.jet.pos = V3(Float(l) * 15 - 90, g.targetCenter.y + 1500, 6000); g.jet.vel = V3(0, 0, -250)
        for _ in 0..<(60 * 120) where g.jet.alive && !g.egress { g.input = level(g.jet, nil); if g.bombsDropped == 0, g.bayQueue.isEmpty, let f = g.solveDrop(), g.lock(f.point, f.time) != nil { g.dropBomb() }; g.step(1 / 120) }
        if g.egress && g.bombsDropped == 1 { good += 1 }
    }
    check(good == 12, "bombs from the bay still land where the pipper said (\(good)/12)")
}
do { // the nuclear missile leaves through the same bay
    var ok = 0, answered = 0, n = 0
    for l in 1...40 {
        let g = Game(sortie: 10 + l % 4, layout: l, airframe: .ghost); g.guns = []; g.skipToStrike(); g.step(1 / 120)
        let p = g.strikeTarget!.pos, u = normalize(V3(g.jet.pos.x - p.x, 0, g.jet.pos.z - p.z)); g.jet.pos = p + u * 5000 + V3(0, 1500, 0); g.seeker = 1
        g.sams = g.sams.filter(\.shield); for s in g.sams { s.cooldown = 0 }
        guard g.strikeCue == .ready else { continue }
        n += 1; let t0 = g.time, hidden = g.stealthy; g.dropBomb(); let waits = g.nukeInFlight == nil
        var away: Float = -1, shut: Float = -1, seen = true, shot = false
        for _ in 0..<(3 * 120) { g.input = level(g.jet, nil); g.step(1 / 120); if away < 0 && g.nukeInFlight != nil { away = g.time - t0 }; if g.bay > 0 { shut = g.time - t0; seen = seen && !g.stealthy }; shot = shot || !g.missiles.isEmpty }
        if hidden && waits && seen && abs(away - 0.5) < 0.05 && abs(shut - 2) < 0.1 && g.stealthy && g.bombsLeft == 0 { ok += 1 }; if shot { answered += 1 }
    }
    print("  nuke from the bay: SAMs answered \(answered) of \(n) launches")
    check(n > 25 && ok == n && answered > 5 && answered < n, "firing the nuke opens the bay and gives up stealth for two seconds (\(ok)/\(n))")
}
do { // the shockwave throws the jet off course, without killing one that is clear
    func shove(_ d: Float, _ k: Int) -> (Float, Bool) {
        let g = Game(sortie: 10, layout: 1); g.sams = []; g.guns = []; g.rng = RNG(k * 91 + 3); for _ in 0..<8 { _ = g.rng.next() }
        g.jet.pos = V3(0, 2500, 0); g.jet.vel = V3(0, 0, -250); g.shockForTest(V3(0, 0, d)); let h = g.jet.fwd
        for _ in 0..<(30 * 120) { g.input = level(g.jet, nil); g.step(1 / 120); if g.shocks[0].reachedJet { break } }
        for _ in 0..<120 { g.input = level(g.jet, nil); g.step(1 / 120) }
        return (acosf(clamp(dot(h, g.jet.fwd), -1, 1)) * 57.3, g.jet.alive)
    }
    let near = (1...12).map { shove(3000, $0) }, edge = (1...12).map { shove(7000, $0) }, a = near.map(\.0).sorted(), b = edge.map(\.0).sorted()
    print("  shockwave turns the jet by \(Int(a[0]))-\(Int(a[11])) degrees up close, \(Int(b[0]))-\(Int(b[11])) at the edge")
    check(b[0] > 5 && b[11] < 25 && a[6] > b[6] * 1.3 && edge.allSatisfy(\.1), "the shockwave knocks the jet onto another heading")
}
do { // a site going dark only shakes off missiles that are still far away
    func cut(_ at: Float) -> (Int, Int) {
        var hits = 0, n = 0
        for k in 0..<45 {
            let g = Game(sortie: 1), s = g.sams[0]; g.sams = [s]; g.guns = []
            g.jet.pos = s.pos + V3(0, 2500, 5000 + 500 * Float(k / 9)); g.jet.rot = Quat(angle: -1.2 + 0.3 * Float(k % 9), axis: V3(0, 1, 0)); g.jet.vel = g.jet.fwd * 280
            s.seen = 5; s.lost = 0; s.los = true; g.launch(s); s.rounds = 0; let m = g.missiles[0]
            for _ in 0..<(30 * 120) where !m.done && g.jet.hp > 99 { g.input = level(g.jet, m); g.step(1 / 120); if m.age > 0.5 && distance(m.pos, g.jet.pos) < at { s.state = .dead } }
            n += 1; if g.jet.hp < 99 { hits += 1 }
        }
        return (hits, n)
    }
    let far = cut(4200), near = cut(2300)
    print("  site lost with its missile 4200 m out: \(far.0)/\(far.1) still hit; 2300 m out: \(near.0)/\(near.1)")
    check(far.0 * 5 < far.1 && near.0 * 10 > near.1 * 7, "a missile inside 1.5 NM homes in without its site")
}
do { // the nuclear missile draws a contrail from its motor to where it goes off, and it lingers
    var ok = 0
    for k in Airframe.allCases {
        let g = Game(sortie: 10, layout: 1, airframe: k); g.sams = []; g.guns = []; g.skipToStrike(); g.step(1 / 120)
        let p = g.strikeTarget!.pos, u = normalize(V3(g.jet.pos.x - p.x, 0, g.jet.pos.z - p.z)); g.jet.pos = p + u * 5000 + V3(0, 1500, 0); g.seeker = 1; g.dropBomb()
        var length: Float = 0, inStep = true, first: Float = -1, hiss: [(level: Float, pitch: Float, far: Float)] = [], quiet = true, low: Float = 0
        let t0 = g.time + (k == .ghost ? 0.5 : 0)
        for _ in 0..<(20 * 120) { g.input = level(g.jet, nil); g.step(1 / 120)
            if let b = g.nukeInFlight, let h = Acoustics.hiss(b.track!, now: g.time, g.jet) { if first < 0 { first = g.time - t0 }; hiss.append(h) }
            if let b = g.nukeInFlight, b.age > 2 { let d = normalize(b.pos - g.jet.pos); low = max(low, asinf(-d.y) * 57.3) }
            if let b = g.nukeInFlight, b.age > 1 { inStep = inStep && g.trails.count == 1 && distance(g.trails[0].head!.pos, b.pos) < 20; length = max(length, distance(g.trails.first?.points.first?.pos ?? b.pos, b.pos)) }
            if !g.shocks.isEmpty { break } }
        for _ in 0..<240 { g.step(1 / 120) }
        let bomb = Game(sortie: 1); bomb.dropBomb(); for _ in 0..<120 { bomb.step(1 / 120); quiet = quiet && Acoustics.hiss(bomb.bombs[0].track!, now: bomb.time, bomb.jet) == nil }
        print("  \(k.name) nuke: hiss from \(first) s, level \(hiss.map(\.level).max() ?? 0) falling to \(hiss.last?.level ?? 0), pitch \(hiss.first?.pitch ?? 0) to \(hiss.last?.pitch ?? 0); flies \(Int(low)) degrees below the nose at most")
        check(quiet && first > 0.4 && first < 0.7 && (hiss.map(\.level).max() ?? 0) > 0.7 && hiss.last!.level < 0.3 && hiss.last!.pitch < 0.9, "\(k.name)'s nuke hisses as it leaves, lower and fainter as it goes; bombs fall silently")
        if inStep && length > 3000 && g.trails.count == 1 { ok += 1 }
    }
    check(ok == 2, "the nuclear missile leaves a contrail, from both jets (\(ok)/2)")
}
do { // the replay's blast ball grows with the real shockwave, stops at the edge of the deadly zone and fades
    let g = Game(sortie: 10, layout: 1); g.sams = []; g.guns = []; g.skipToStrike(); g.step(1 / 120)
    let p = g.strikeTarget!.pos, u = normalize(V3(g.jet.pos.x - p.x, 0, g.jet.pos.z - p.z)); g.jet.pos = p + u * 5000 + V3(0, 1500, 0); g.seeker = 1; g.dropBomb()
    var same = true, t0: Float = 0
    for _ in 0..<(40 * 120) where g.shocks.isEmpty { g.input = level(g.jet, nil); g.step(1 / 120) }
    t0 = g.time; let s = g.shocks[0], none = g.log.fireball(t0 - 0.5, linger: 3) == nil
    for k in 1...80 { let t = t0 + Float(k) * 0.1; if let b = g.log.fireball(t, linger: 3) { same = same && abs(b.radius - min(s.radius(t), Game.safeRadius)) < 30 && (k == 1 || b.radius > 100) } else { same = false } }
    let full = g.log.fireball(t0 + Shock.reachTime + 1.5, linger: 3), gone = g.log.fireball(t0 + Shock.reachTime + 3.1, linger: 3) == nil
    check(none && same && gone && full?.radius == Game.safeRadius && abs((full?.fade ?? 0) - 0.5) < 0.05, "the replay shows the nuclear blast spreading to its full reach in \(Shock.reachTime) s, then fading")
    let h = Game(sortie: 1); h.log.blasts.append(FlightLog.Blast(t: 0, pos: V3(), size: 60)); check(h.log.fireball(1, linger: 3) == nil, "ordinary bombs do not get one")
}
do { // after the nuke, the way out is never the way the jet is already running
    var angles: [Float] = [], old: [Float] = [], legs: [Float] = [], oldLegs: [Float] = [], ok = true, quick = 0
    func deg(_ a: V3, _ b: V3) -> Float { acosf(clamp(dot(normalize(V3(a.x, 0, a.z)), normalize(V3(b.x, 0, b.z))), -1, 1)) * 57.3 }
    for d in Difficulty.allCases { for n in Game.firstStrike...sorties { for l in 1...12 { for from in 0..<6 {
        let g = Game(sortie: n, layout: l, difficulty: d); g.guns = []
        let p = g.strikeTarget!.pos, a = Float(from) * .pi / 3 + 0.2, u = V3(sinf(a), 0, cosf(a))
        for i in g.structures.indices where g.structures[i].primary { g.structures[i].hp = 0 }
        g.jet.pos = p + u * 6000; g.jet.pos.y = 3000; g.step(1 / 120); ok = ok && g.strikeOn && !g.egress
        old.append(min(deg(u, g.egressDir), deg(u, g.exitPoint - p)))
        g.jet.pos = p + u * 7000; g.jet.pos.y = 3000; oldLegs.append(flatLength(g.exitPoint - g.jet.pos))
        for i in g.structures.indices where g.structures[i].primary { g.structures[i].hp = 0 }
        g.step(1 / 120)
        let ring = g.sams.filter { $0.ambush && !$0.shield }
        ok = ok && g.egress && ring.count == d.egressSites(n) && ring.allSatisfy { let q = $0.pos - g.targetCenter; return $0.awake && abs(q.y + g.targetCenter.y - g.terrain.surface($0.pos)) < 1 } && flatLength(g.exitPoint - Airbase.center) > 9000
        angles.append(min(deg(u, g.egressDir), deg(u, g.exitPoint - p))); legs.append(flatLength(g.exitPoint - g.jet.pos))
        if g.outcome != nil { quick += 1 }
    } } } }
    angles.sort(); legs.sort(); old.sort(); oldLegs.sort(); let m = angles.count / 2
    print("  exit against escape path: least \(Int(angles[0])) degrees, 5% under \(Int(angles[m / 10])), median \(Int(angles[m])) (before: \(Int(old[0])), \(Int(old[m / 10])), \(Int(old[m]))); still to fly: least \(Int(legs[0])) m, median \(Int(legs[m])) (before \(Int(oldLegs[0])), \(Int(oldLegs[m])))")
    check(ok && quick == 0 && angles[0] > 45 && legs[0] > 5000, "after the nuke, the exit lies well off the way the jet is running, with its sites in place")
}
do { // the replay plays each explosion once, the big one loudest, and none while it stands still or runs back
    let l = FlightLog(); for (t, z, s) in [(Float(1), Float(0), Float(52)), (2, 9000, 52), (3, 0, 12), (4, 0, 5), (5, 0, 900)] { l.blasts.append(FlightLog.Blast(t: t, pos: V3(0, 0, z), size: s)) }
    let ear = V3(0, 0, -2000); var heard: [(level: Float, pitch: Float, far: Float)] = []; var t: Float = 0
    while t < 7 { heard += l.bangs(from: t, to: t + 0.083, ear: ear); t += 0.083 }
    check(heard.count == 4 && heard[0].level > heard[1].level && heard[0].far < heard[1].far && heard[0].level > heard[2].level && heard[3].level > 2, "the replay plays each explosion once, quieter with distance, and leaves chaff silent")
    check(l.bangs(from: 3, to: 3, ear: ear).isEmpty && l.bangs(from: 6, to: 1, ear: ear).isEmpty && l.bangs(from: 0, to: 9, ear: ear).count == 3, "nothing sounds when it is paused or wound back")
}
/// Weaves round the arena, clear of the ground, and dodges as a good player would.
func tour(_ kind: Airframe, _ d: Difficulty, _ k: Int, straight: Bool = false, dodge: Bool = true) -> Game {
    let g = Game(sortie: 1, layout: k + 1, difficulty: d, airframe: kind, survival: true)
    var act: FlightInput?, danger = false
    for i in 0..<(600 * 120) where g.outcome == nil {
        let j = g.jet
        if i % 12 == 0 {
            let a = atan2f(j.pos.x, -j.pos.z) + 0.6, r: Float = 4200, w = V3(sinf(a) * r, 0, -cosf(a) * r), u = w - j.pos
            var e = atan2f(u.x, -u.z) - j.heading; e = atan2f(sinf(e), cosf(e))
            var floor: Float = 0; for q in 1...8 { floor = max(floor, g.terrain.surface(j.pos + j.vel * Float(q) * 0.8)) }
            let climb = clamp((floor + 300 - j.pos.y) / 700, -0.5, 0.8), bank = straight ? 0 : clamp(e * 1.8, -1.25, 1.25) + (e < 0 ? -1 : 1) * clamp((j.pitchAngle - climb) * 2.5, -0.5, 1)
            let m = FlightInput(roll: clamp((bank - j.bankAngle) * 2, -1, 1), pitch: clamp((climb - j.pitchAngle) * 2.2 * max(0.2, cosf(j.bankAngle)) + (straight ? 0 : min(1, abs(e)) * 0.75), -0.6, 1), throttle: 0.8)
            act = (dodge && g.outside < 1 ? evade(g, m, &danger) : nil) ?? m
        }
        g.input = act!
        g.step(1 / 120)
    }
    return g
}

do { // survival: an endless fight that starts fair and always ends
    var out = [Game?](repeating: nil, count: 24), idle = out; let l = NSLock()
    DispatchQueue.concurrentPerform(iterations: 48) { k in let g = tour(botJet, botLevel, k % 24, dodge: k < 24); l.lock(); if k < 24 { out[k] = g } else { idle[k - 24] = g }; l.unlock() }
    let g = out.compactMap { $0 }.sorted { $0.time < $1.time }, lazy = idle.compactMap { $0 }.map(\.time).sorted()
    print("  survival, seconds:", g.map { Int($0.time) }, "never dodging:", lazy.map { Int($0) })
    check(g[12].time > 80 && g[12].time < 420 && g.filter { $0.outcome == nil }.count <= 4, "survival lasts a good pilot minutes, not for ever (median \(Int(g[12].time)) s, \(g[12].evaded) dodged)")
    check(lazy[12] < 75 && lazy[12] < g[12].time * 0.6, "flying round without dodging ends quickly (\(Int(lazy[12])) s)")
    check(g.allSatisfy { $0.outcome != .success && $0.outcome != .escaped }, "survival cannot be won, and never ends for a mission reason")
    let s = Game(sortie: 1, survival: true); s.dropBomb(); s.releaseChaff(); for _ in 0..<120 { s.step(1 / 120) }
    check(s.bombs.isEmpty && s.decoys.isEmpty && s.bombsLeft == 0 && s.chaffLeft == 0 && s.jet.fuel == 1 && !s.needsBase && !s.egress, "no bombs, no chaff, no fuel to watch and no base")
    // Nothing may fire during the countdown, and then it does; the clock starts when it ends.
    var early = false, late = 0, shots = 0
    for k in 1...12 {
        let g = Game(sortie: 1, layout: k, survival: true)
        for i in 0..<(28 * 120) where g.outcome == nil {
            g.input = FlightInput(roll: clamp((0.9 - g.jet.bankAngle) * 2, -1, 1), pitch: 0.4, throttle: 0.7); g.step(1 / 120)
            if g.countdown > 0 { early = early || !g.missiles.isEmpty || !g.rounds.isEmpty || g.survived != 0 || g.score != 0 }
            if i == 28 * 120 - 1 || g.outcome != nil { late += g.log.tracks.count; shots += g.log.shots.count }
        }
    }
    check(!early && late > 12 && shots > 0, "nothing fires during the countdown, everything after it (\(late) missiles, \(shots) rounds)")
    let c = Game(sortie: 1, survival: true); c.sams = []; let gun = c.guns[0]; c.guns = [gun]; c.jet.pos = gun.pos + V3(300, 900, 1500); c.jet.vel = V3(0, 0, -120)
    var match = true, seen = 0
    for _ in 0..<(16 * 120) { c.jet.pos = gun.pos + V3(300, 900, 1500); c.jet.hp = 100; c.step(1 / 120)
        let r = c.log.gunfire(c.time); for x in c.rounds { seen += 1; match = match && r.contains { distance($0.pos, x.pos) < 12 } } }
    check(match && seen > 1000, "the replay puts every CIWS round where it really was")
    let a = Game(sortie: 1, survival: true); a.jet.pos = V3(0, 2800, -9800); a.jet.vel = V3(0, 0, -260); a.sams = []; a.guns = []
    for _ in 0..<(9 * 120) { a.input = FlightInput(roll: 0, pitch: 0, throttle: 0.8); a.step(1 / 120) }
    check(a.outcome == .leftArea, "flying out of the arena ends the run")
    check((1...30).allSatisfy { k in let g = Game(sortie: 1, layout: k, survival: true); return g.sams.count == Survival.sites && g.guns.count == Survival.guns && g.sams.filter(\.awake).count == Survival.awakeAtStart && g.jet.pos.y > g.terrain.surface(g.jet.pos) + 500 }, "every layout has all its sites and guns, and a clear start")
    let m = Game(sortie: 1, survival: true).terrain.h.max()!; check(m > 1800 && m < Survival.ceiling, "the peaks are high (\(Int(m)) m) but below the ceiling")
}
do { // kill cam: both ends of the shot in the picture, smooth, and the game untouched afterwards
    var films = 0, framed = true, chased = true, smooth = true, same = true, ends = true, longest: Float = 0, worst: Float = 0
    for k in 0..<30 {
        let g = k < 20 ? Game(sortie: 1 + k % 13, layout: k + 1, airframe: k % 4 == 3 ? .ghost : .striker) : Game(sortie: 1, layout: k, survival: true)
        g.guns = []; if k < 20 { g.jet.pos = V3(Float(k % 5) * 700 - 1400, 1600 + Float(k % 3) * 700, 9000) }
        g.jet.hp = 1; let height = g.jet.pos.y      // one hit is enough
        for _ in 0..<(150 * 120) where g.outcome == nil {
            let far = flatLength(g.jet.pos) > 7000, e = atan2f(-g.jet.pos.x, g.jet.pos.z) - g.jet.heading
            g.input = FlightInput(roll: clamp(((far ? clamp(atan2f(sinf(e), cosf(e)), -1, 1) : 0.3) - g.jet.bankAngle) * 2, -1, 1), pitch: clamp((height - g.jet.pos.y) / 600 - g.jet.vel.y / 150 + 0.06, -0.3, 0.5), throttle: 0.7); g.step(1 / 120)
        }
        while !g.finished { g.step(1 / 120) }
        guard g.outcome == .shotDown, let c = KillCam(g) else { continue }
        c.end()
        let before = (g.time, g.jet.pos, g.score, g.missiles.count, g.trails.count, g.sams.map(\.rounds), g.sams.map(\.alive), g.structures.map(\.hp), g.particles.count, g.log.blasts.count)
        let f = KillCam(g)!; films += 1; longest = max(longest, f.hit - f.launch)
        func off(_ p: V3) -> Float { let v = f.view; return acosf(clamp(dot(normalize(p - v.pos), v.look), -1, 1)) }
        func inside(_ p: V3) -> Bool { off(p) < atanf(f.view.tanY) * 1.15 }
        if abs(f.launch - f.time - 0.5) > 0.05 { framed = false }
        if !inside(f.site.pos + V3(0, 5, 0)) || !inside(f.jet.pos) || distance(f.view.pos, f.site.pos) > 60 || distance(f.view.pos, f.jet.pos) < 800 { framed = false }
        var last = f.view, close: Float = 1e9
        while !f.over {
            _ = f.advance(1 / 60)
            let v = f.view, turn = acosf(clamp(dot(v.look, last.look), -1, 1)) * 60 * 57.3; worst = max(worst, turn); last = v
            if turn > 260 || v.pos.y < g.terrain.surface(v.pos) + 2 { smooth = false }
            if f.launched && !f.struck { close = min(close, distance(f.shot.pos, f.jet.pos)); if f.time > f.launch + 1.8 && (!inside(f.shot.pos) || !inside(f.jet.pos) || distance(v.pos, f.shot.pos) > 60) { chased = false } }
        }
        if close > 40 || g.jet.alive { ends = false }
        f.end()
        let after = (g.time, g.jet.pos, g.score, g.missiles.count, g.trails.count, g.sams.map(\.rounds), g.sams.map(\.alive), g.structures.map(\.hp), g.particles.count, g.log.blasts.count)
        if before.0 != after.0 || before.1 != after.1 || before.2 != after.2 || before.3 != after.3 || before.4 != after.4 || before.5 != after.5 || before.6 != after.6 || before.7 != after.7 || before.8 != after.8 || before.9 != after.9 { same = false }
    }
    print("  kill cams: \(films), longest flight \(longest) s, fastest camera turn \(Int(worst)) deg/s")
    check(films >= 15 && framed, "the kill cam opens half a second before launch, with the site near and the jet far off")
    check(chased && ends, "then it stays behind the missile, with the jet in view, until it hits")
    check(smooth, "the kill cam moves smoothly and stays above the ground")
    check(same, "the game is exactly as it was once the kill cam ends")
    let c = Game(sortie: 1); c.sams = []; while !c.finished { c.input = FlightInput(roll: 0, pitch: -1, throttle: 1); c.step(1 / 120) }
    check(c.outcome == .crashed && KillCam(c) == nil, "no kill cam for a crash")
}
do { // scoreboard and initials
    var b = ScoreBoard(); func e(_ n: String, _ s: Int) -> ScoreBoard.Entry { .init(name: n, score: s, seconds: 1, dodged: 0, jet: 0, level: 1) }
    for k in 1...10 { b.add(e("AAA", k * 100)) }
    check(!b.accepts(100) && !b.accepts(0) && b.accepts(101) && b.add(e("BBB", 500)) == 6 && b.entries.count == 10 && b.entries[5].name == "AAA" && b.entries.last!.score == 200, "the board keeps the ten best, in order, older first on a tie")
    let again = try! JSONDecoder().decode(ScoreBoard.self, from: JSONEncoder().encode(b)); check(again.entries == b.entries, "the board survives saving")
    var i = Initials("AAA"); i.turn(-1); i.move(1); i.turn(2); i.move(1); i.move(1); i.type("Q"); check(i.text == "ZCQ" && i.slot == 2 && Initials("x").text == "AAA", "initials turn, wrap and can be typed")
}
do { // speeds, and the map circles that follow the bay doors
    func top(_ k: Airframe, _ t: Float) -> Float { var a = Aircraft(); a.kind = k; a.vel = V3(0, 0, -250); for _ in 0..<(200 * 120) { a.pos.y = 1000; a.fuel = 1; a.step(1 / 120, FlightInput(throttle: t)) }; return a.speed }
    let r = [Float(0.5), 0.7, 0.8, 1].map { top(.ghost, $0) / top(.striker, $0) }
    print("  Ghost speed against the Striker at half, cruise, full dry and burner:", r); check(r.allSatisfy { abs($0 - 1.08) < 0.012 }, "the Ghost is 8% faster")
    let g = Game(sortie: 1, airframe: .ghost); g.guns = []; g.sams = []; var seen: [Float] = [g.visibility]; g.dropBomb()
    for _ in 0..<(3 * 120) { g.input = level(g.jet, nil); g.step(1 / 120); seen.append(g.visibility) }
    let up = seen.firstIndex(of: 1)!, down = seen.lastIndex(of: 1)!
    check(seen[0] == Airframe.ghost.signature && seen.last == seen[0] && zip(seen, seen.dropFirst()).allSatisfy { abs($0 - $1) < 0.03 } && abs(up - 60) < 4 && abs(seen.count - 1 - down - 60 - 118) < 8, "the map circles swell and shrink smoothly with the doors")
}
do { // the nuclear shockwave destroys missiles in the air as it reaches them
    let g = Game(sortie: 10, layout: 2); g.guns = []; for s in g.sams { s.cooldown = 1e6 }
    let c = V3(0, 0, 0), site = g.sams[0]; g.jet.pos = V3(0, 3000, 14000); g.jet.vel = V3(0, 0, 200)
    var born: [(m: Missile, hit: Float)] = [], late: Missile?, right = true, spared = false
    for x in [Float(900), 2500, 4500, 7000] { site.seen = 5; site.lost = 0; site.los = true; g.launch(site); let m = g.missiles.last!; m.pos = V3(x, 2500, 0); m.vel = V3(0, 0, 300); born.append((m, -1)) }
    g.shockForTest(c); let t0 = g.time, wave = g.shocks[0]
    for _ in 0..<(11 * 120) {
        for b in born where b.hit < 0 { b.m.pos = V3(b.m.pos.x, 2500, 0); b.m.vel = V3(0, 0, 300); b.m.guiding = false; b.m.lostFor = 0; b.m.age = 1 }
        if let m = late { m.pos = V3(1500, 2500, 0); m.vel = V3(0, 0, 300); m.guiding = false; m.lostFor = 0; m.age = 1 }
        g.input = level(g.jet, nil); g.step(1 / 120)
        for i in born.indices where born[i].hit < 0 && !g.missiles.contains(where: { $0 === born[i].m }) { born[i].hit = g.time - t0; right = right && abs(wave.radius(g.time) - distance(born[i].m.pos, wave.pos)) < 80 }
        if late == nil && g.time - t0 > 5 { site.seen = 5; site.lost = 0; site.los = true; g.launch(site); late = g.missiles.last!; late!.pos = V3(1500, 2500, 0) }
    }
    spared = late.map { m in g.missiles.contains { $0 === m } } ?? false
    print("  missiles 0.9, 2.5, 4.5 and 7 km out destroyed after", born.map(\.hit), "s; one launched behind the wave flies on: \(spared)")
    check(right && born.allSatisfy { $0.hit > 0 } && zip(born, born.dropFirst()).allSatisfy { $0.hit < $1.hit } && spared, "the nuclear shockwave destroys missiles in the air as it reaches them")
}
do { // the nuclear blast leaves no site or gun standing inside the circle shown on the map and in the replay
    var right = true, left: [Int: [Int]] = [:], inside = 0
    for d in Difficulty.allCases { for n in Game.firstStrike...sorties { for l in 1...8 {
        let g = Game(sortie: n, layout: l, difficulty: d), p = g.strikeTarget!.pos, a = Float(l) * 0.78, u = V3(sinf(a), 0, cosf(a))
        for i in g.structures.indices where g.structures[i].primary { g.structures[i].hp = 0 }
        g.jet.pos = p + u * 6000; g.jet.pos.y = 5000; g.step(1 / 120)
        g.shockForTest(p); g.jet.pos = p + u * 10000; g.jet.pos.y = 9000; let t0 = g.time
        for s in g.sams { s.cooldown = 1e6 }
        while g.time - t0 < Shock.reachTime + 0.3 { g.jet.pos = p + u * 14000; g.jet.pos.y = 9000; g.jet.hp = 100; g.jet.fuel = 1; g.step(1 / 120) }
        for s in g.sams { let close = flatLength(s.pos - p) < Game.safeRadius; if close { inside += 1 }; right = right && s.alive != close }
        for x in g.guns { right = right && x.dead == (flatLength(x.pos - p) < Game.safeRadius) }
        right = right && g.egress
        left[d.rawValue, default: []].append(g.sams.filter { $0.ambush && !$0.shield && $0.alive }.count)
    } } }
    print("  sites inside the blast: \(inside), all destroyed; exit sites left on average:", left.sorted { $0.key < $1.key }.map { k in "\(Float(k.value.reduce(0, +)) / Float(k.value.count)) of \(Difficulty(rawValue: k.key)!.egressSites(13)), none in \(k.value.filter { $0 == 0 }.count)/\(k.value.count)" })
    let kept = left.values.joined().filter { $0 >= 2 }.count, flown = left.values.joined().count
    check(kept * 10 >= flown * 9, "the way out is still guarded after the blast in \(kept) of \(flown) flights")
    check(right, "the nuclear blast destroys every site and gun inside its circle, and none outside")
}
do { // every sound gets quieter and duller with distance, and thunder rolls on for seconds
    /// Loudness in the loudest half second, share of it above about 800 Hz, and seconds until it has died away.
    func measure(_ far: Float, _ make: () -> Float) -> (loud: Float, high: Float, long: Float) {
        var s: [Float] = [], lp: Float = 0, hi: Float = 0, all: Float = 0, best: Float = 0, sum: Float = 0, last = 0
        for i in 0..<(12 * 11025) {
            let x = make(); s.append(x * x); sum += x * x; if i >= 5512 { sum -= s[i - 5512] }; best = max(best, sum / 5512)
            lp += (x - lp) * 0.36; hi += (x - lp) * (x - lp); all += x * x; if abs(x) > 0.03 { last = i }
        }
        return (best.squareRoot(), hi / max(all, 1e-9), Float(last) / 11025)
    }
    var seed: UInt32 = 7
    func noise() -> Float { seed = seed &* 1664525 &+ 1013904223; return Float(seed >> 16) / 32768 - 1 }
    let at: [Float] = [300, 1500, 3000, 6000]
    typealias Heard = (loud: Float, high: Float, long: Float)
    func clap(_ d: Float) -> Heard {
        var sum: Heard = (0, 0, 0)
        for k in 0..<6 {
            var v = ThunderVoice(); v.start(Acoustics.loudness(d, half: 4000, reach: 10000), pitch: 1.4, far: d, seed: UInt32(k * 77 + 5))
            let m = measure(d) { v.next(noise()) }
            sum.loud += m.loud / 6; sum.high += m.high / 6; sum.long += m.long / 6
        }
        return sum
    }
    func bomb(_ d: Float) -> Heard { var v = BlastVoice(); v.start(Acoustics.loudness(d, half: 2000, reach: 8000), pitch: 1, far: d); return measure(d) { v.next(noise()) } }
    func missile(_ d: Float) -> Heard {
        var v = HissVoice(); let n = 1 - d / Acoustics.hissRange, open = Acoustics.openness(d)
        return measure(d) { v.next(noise(), level: n * n, pitch: 1, open: open) }
    }
    let claps: [Heard] = at.map(clap), bombs: [Heard] = at.map(bomb), hiss: [Heard] = [Float(300), 1500, 2800].map(missile)
    print("  thunder at 0.3, 1.5, 3, 6 km:", claps, "\n  bombs:", bombs, "\n  hiss at 0.3, 1.5, 2.8 km:", hiss)
    func falls(_ r: [(loud: Float, high: Float, long: Float)]) -> Bool { zip(r, r.dropFirst()).allSatisfy { $0.loud > $1.loud && $0.high > $1.high } }
    check(falls(claps) && falls(bombs) && falls(hiss), "thunder, bombs and missiles are quieter and duller the further away they are")
    check(claps[1].loud > 0.25 && claps[3].loud > 0.12 && claps.allSatisfy { $0.long > 2.2 && $0.long < 9 }, "thunder is loud and rolls on for seconds")
}
exit(failures == 0 ? 0 : 1)
