// Headless checks of the simulation. Run with Tests/run.sh.
import Foundation
import simd

var failures = 0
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
    func pass(_ height: Float, weave: Bool) -> (hits: Float, fired: Bool, flak: Bool) {
        var total: Float = 0, fired = false, flak = false
        for k in 0..<20 {
            let g = Game(sortie: sea, layout: k + 1); g.sams = []
            let y = g.terrain.surface(0, 0) + height
            g.jet.pos = V3(Float(k) * 40 - 400, max(y, 60), 3000); g.jet.vel = V3(0, 0, -230)
            for i in 0..<(20 * 120) where g.jet.alive {
                let t = Float(i) / 120, bank: Float = sinf(t * 1.3) > 0 ? 1.15 : -1.15
                g.input = weave ? FlightInput(roll: clamp((bank - g.jet.bankAngle) * 2, -1, 1), pitch: 0.45, throttle: 0.9) : FlightInput(roll: 0, pitch: 0, throttle: 0.75)
                g.step(1 / 120); fired = fired || !g.rounds.isEmpty; flak = flak || !g.shells.isEmpty
            }
            total += g.aaDamage
        }
        return (total / 20, fired, flak)
    }
    let low = pass(400, weave: false), lowW = pass(400, weave: true), high = pass(1500, weave: false), highW = pass(1500, weave: true)
    print("  AA damage per pass: low straight \(low.hits), low weaving \(lowW.hits), high straight \(high.hits), high weaving \(highW.hits)")
    check(low.fired && high.flak && !high.fired, "tracers low, flak high")
    check(low.hits > lowW.hits && high.hits > highW.hits, "weaving spoils the gunners' aim")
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
    print("  tracers: \(ahead.count) rounds, aimed up to \(Int(lead.max() ?? 0)) degrees ahead, pass \(mean) m ahead on average")
    check(ahead.count > 100 && abs(mean) < 5 && (lead.max() ?? 0) > 8, "AA leads the jet instead of trailing it")
}
do { // AA and flak guns can be bombed, on land and at sea
    var land = 0, tried = 0
    for n in (4...Stage.all.count).filter({ Stage.number($0).map != .ocean }) {
        let g = Game(sortie: n, layout: 3); g.sams = []
        // The gun furthest from any mission target, so the bomb has to pick the gun itself.
        func room(_ a: AAGun) -> Float { g.structures.filter(\.primary).map { flatLength($0.pos - a.pos) }.min()! }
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
    check(land >= tried - 1, "one guided bomb destroys an AA gun (\(land)/\(tried) stages)")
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
        if g.jet.onGround && g.bombsLeft == Game.bombLoad && g.jet.hp >= 100 && !g.servicing { break }
    }
    check(g.jet.alive && g.jet.onGround, "a normal approach lands safely (touchdown at \(log), stopped after \(Int(rolled)) m)")
    check(g.bombsLeft == Game.bombLoad && g.jet.hp >= 100 && g.jet.fuel > 0.99 && g.chaffLeft == Game.chaffLoad, "stopping on the runway rearms, repairs and refuels (\(Int(g.time)) s in all)")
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
        var lifts = 0, was = true, low: Float = 1e9, up = false
        for _ in 0..<(40 * 120) where g.jet.alive && g.agl < 260 {
            g.input = FlightInput(roll: 0, pitch: flatLength(g.jet.vel) > late ? (g.jet.pitchAngle > 0.5 ? 0 : pull) : 0, throttle: 1); g.step(1 / 120)
            if was && !g.jet.onGround { lifts += 1 }; was = g.jet.onGround
            if lifts > 0 { low = min(low, g.jet.vel.y) }; if g.jet.gear == 0 { up = true }
        }
        if !g.jet.alive || lifts != 1 || g.landings > 0 || low < -0.5 || !up { bad.append("pull \(pull) at \(late): alive \(g.jet.alive) lifts \(lifts) sink \(low) gear up \(up)") }
    } }
    check(bad.isEmpty, "take-off is clean and the wheels come up \(bad)")
}
do { // several targets are spread out, and the moving ones stay on open ground
    var near: Float = 1e9, ok = true, spread: [Float] = []
    for n in 1...Stage.all.count { for l in 1...12 {
        let g = Game(sortie: n, layout: l), t = g.structures.filter(\.primary)
        if t.count != g.stage.targets || t.filter({ $0.route != nil }).count != g.stage.moving { ok = false }
        var least: Float = 1e9
        for i in t.indices { for k in t.indices where k > i { least = min(least, flatLength((t[i].route?.center ?? t[i].pos) - (t[k].route?.center ?? t[k].pos))) } }
        if t.count > 1 { near = min(near, least); spread.append(least) }
        for i in g.structures.indices where g.structures[i].route != nil { for s in stride(from: Float(0), to: 400, by: 5) {
            let p = g.place(i, at: s).pos, sea = g.stage.map == .ocean, h = g.terrain.height(p.x, p.z)
            if sea ? h > -1 : (h < 3 || g.terrain.surface(p) > h + 0.1) { ok = false }
        } }
    } }
    print("  targets: closest pair \(Int(near)) m, typical closest \(Int(spread.sorted()[spread.count / 2])) m")
    check(near > 1500, "targets are far apart"); check(ok, "moving targets keep to clear ground and open sea")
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
            for i in g.structures.indices where g.structures[i].primary { for h in 0..<24 {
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
                if g.chaffLeft == Game.chaffLoad && m.age > 1 && Game.timeToImpact(m, g.jet) < at { g.releaseChaff() }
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
/// `nonstop` is a more careful pilot who never goes home: one tank, eight bombs, dry power unless threatened.
func fly(sortie: Int, offset: Float, layout: Int, nonstop: Bool = false, level: Difficulty = botLevel) -> Game {
    let g = Game(sortie: sortie, layout: layout, difficulty: level)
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
            if flat < 900 { used += 1 - g.jet.fuel; if g.jet.fuel < Game.lowFuel { fuelStops += 1 }; g.jet.fuel = 1; g.jet.hp = 100; g.chaffLeft = Game.chaffLoad; g.bombsLeft = Game.bombLoad; g.time += 60; stops += 1 }
        } else {
            let t = g.structures.filter { $0.primary && $0.alive }.min { flatLength($0.pos - j.pos) < flatLength($1.pos - j.pos) }?.pos ?? (g.exitPoint + g.egressDir * 1500)
            let d = t - j.pos, flat = flatLength(d)
            var floor: Float = 0
            for k in 1...12 { floor = max(floor, g.terrain.surface(j.pos + j.vel * Float(k) * 0.7)) }
            want = normalize(V3(d.x / flat, clamp((floor + (g.stage.map == .city && !g.egress ? 1300 : 330) - j.pos.y) / 1200, -0.3, 0.5), d.z / flat))
            // Too close to turn in: extend before coming back around.
            if !g.egress && flat < (g.stage.map == .city ? 5200 : 2200) && dot(V3(j.fwd.x, 0, j.fwd.z), d / flat) < 0.6 { want.x = j.fwd.x; want.z = j.fwd.z }
            if !g.egress, let s = g.solveDrop(), let k = g.lock(s.point, s.time), flatLength(k.point - t) < 5, !g.blocked(k), g.time - lastDrop > 1.2, !nonstop || !g.bombs.contains(where: { $0.aim.map { flatLength($0 - t) < 5 } ?? false }) { g.dropBomb(); lastDrop = g.time }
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
    print("  bot \(n) \(Stage.number(n).name): won \(wins)/\(r.count), shot down \(c(.shotDown)), crashed \(c(.crashed)), ran out of time \(r.filter { $0.outcome == nil }.count), base stops \(landings[n]!), runs refuelled \(refuels[n]!), tanks used in wins: median \({ $0[$0.count / 2] }(burned[n]!.sorted())) max \(burned[n]!.max()!), evaded \(r.map(\.evaded).reduce(0, +)), avg \(Int(r.map(\.time).reduce(0, +)) / r.count) s, most sites firing at once \(peaks[n]!.max()!), runs with 2+ \(peaks[n]!.filter { $0 > 1 }.count)")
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
    print("  nonstop \(n): won \(w.count)/\(solo), fuel left in wins \(left.first ?? -1)-\(left.last ?? -1)% (median \(left.isEmpty ? -1 : left[left.count / 2])%), lost with bombs gone \(r.filter { $0.outcome != .success && $0.bombsLeft == 0 }.count), lost dry \(r.filter { $0.outcome != .success && $0.jet.fuel <= 0 }.count)")
    check(w.count >= 2 && (left.first ?? 0) >= 20 && w.allSatisfy { $0.landings == 0 && $0.jet.fuel > 0 }, "stage \(n) can be won on one tank without landing")
}
for n in 1...9 {
    let b = burned[n]!, ok = b.filter { $0 <= 1 }.count
    check(ok * 4 >= b.count * 3, "sortie \(n) fits on one tank in \(ok)/\(b.count) wins")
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
check((1...sorties).allSatisfy { medals[$0]!.contains(3) || medals[$0]!.contains(2) }, "silver or better is reachable on every stage")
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
do { // the way out
    var full = true, safe = true, quiet = true, sectors = Set<Int>(), near = true
    for d in Difficulty.allCases { for n in 1...sorties { for l in 1...12 {
        let g = Game(sortie: n, layout: l, difficulty: d), a = g.sams.filter(\.ambush)
        full = full && a.count == d.egressSites(n) && g.sams.count - a.count == Stage.number(n).sams + d.extraSites(n)
        safe = safe && flatLength(g.exitPoint - Airbase.center) > 9000 && a.allSatisfy { flatLength($0.pos - Airbase.center) > SAMSite.launchRange }
        near = near && a.allSatisfy { let q = $0.pos - g.targetCenter; return dot(q, g.egressDir) > 2500 && abs(q.x * g.egressDir.z - q.z * g.egressDir.x) < 2400 }
        quiet = quiet && a.allSatisfy { !$0.awake && !$0.step(1, g.jet, g.terrain) }
        sectors.insert(g.exitDegrees / 30)
    } } }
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
exit(failures == 0 ? 0 : 1)
