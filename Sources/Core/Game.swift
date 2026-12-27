import Foundation
import simd

struct Structure {
    enum Kind { case bunker, silo, hangar, tower, ship, tank, truck, plant }
    var kind: Kind
    var pos: V3
    var half: V3
    var hp: Float = 100
    var primary: Bool
    var route: Route? = nil
    var yaw: Float = 0           // heading, 0 = north, for things that move
    var alive: Bool { hp > 0 }
    /// Offset of a world point from the centre, along the structure's own axes.
    func local(_ p: V3) -> V3 {
        let d = p - pos
        return yaw == 0 ? d : V3(d.x * cosf(yaw) + d.z * sinf(yaw), d.y, -d.x * sinf(yaw) + d.z * cosf(yaw))
    }
    func world(_ o: V3) -> V3 { pos + (yaw == 0 ? o : V3(o.x * cosf(yaw) - o.z * sinf(yaw), o.y, o.x * sinf(yaw) + o.z * cosf(yaw))) }
}

struct Bomb { var pos: V3; var vel: V3; var age: Float = 0; var aim: V3?; var target: Int? = nil; var nuclear = false; var trail: Trail? = nil; var track: FlightLog.Track? }

struct Particle {
    enum Look { case smoke, fire, spark }
    var pos: V3, vel: V3
    var life: Float, maxLife: Float
    var size: Float, grow: Float
    var color: SIMD4<Float>
    var look: Look
}

enum GameEvent { case bombAway, explosion(Float, pitch: Float, far: Float), thunder(Float, pitch: Float, far: Float), launch, hit, evaded, crash, targetDown, won, noBombs, touchdown, serviced, chaff }

enum Outcome { case success, shotDown, crashed, leftArea, escaped }

final class Game {
    static let lowFuel: Float = 0.25
    static let finalSortie = Stage.all.count
    /// How far to get away once the targets are gone: always well clear of the furthest one.
    private(set) var egressRange: Float = 8000
    /// The way out: a random compass heading for every try, never back over the base.
    private(set) var egressHeading: Float = 0
    var egressDir: V3 { V3(sinf(egressHeading), 0, -cosf(egressHeading)) }
    var exitPoint: V3 { targetCenter + egressDir * egressRange }
    let difficulty: Difficulty
    private var exitCalled = false
    var exits: [(heading: Float, sites: [SIMD2<Float>])] = []       // the ways out to choose from
    var updateBearing: V3?          // where the jet was, seen from the nuclear target, at the mission update
    /// Out through the exit: far enough along the heading, and not too far to either side of it.
    var throughExit: Bool {
        let d = jet.pos - targetCenter, side = d.x * egressDir.z - d.z * egressDir.x
        return (dot(V3(d.x, 0, d.z), egressDir) > egressRange && abs(side) < 3000) || flatLength(jet.pos - exitPoint) < 1200
    }
    private var gunOffset: [V3] = []
    private var leaving = false          // just took off: wheels up as soon as it is climbing

    let survival: Bool                  // the endless mode, see Survival.swift
    var wave = 0, outside: Float = 0
    private(set) var killer: Missile?         // the missile that brought the jet down
    private(set) var jetPath: [JetFrame] = []       // the last half minute or more, for the kill cam
    let sortie: Int
    let stage: Stage
    let terrain: Terrain
    let targetCenter: V3
    var jet = Aircraft()
    var sams: [SAMSite] = []
    var missiles: [Missile] = []
    var guns: [CIWS] = []
    var rounds: [Round] = []
    private(set) var gunsKilled = 0
    private var aaTalk: Float = 0
    private(set) var aaDamage: Float = 0
    /// None on the first three stages, then two, rising to six.
    static func gunCount(_ sortie: Int) -> Int { sortie < 4 ? 0 : min(6, 2 + (sortie - 4) / 2) }
    static let gunRange: Float = 3800
    var trails: [Trail] = []
    var bombs: [Bomb] = []
    var structures: [Structure] = []
    var particles: [Particle] = []
    var events: [GameEvent] = []
    var shocks: [Shock] = []            // blast waves still spreading
    private(set) var stronghold: Int?                // the hidden target of the last missions
    private(set) var revealed = false
    private(set) var updatedAt: Float = -99          // when the mission update came
    private(set) var bombsSpared = 0                 // ordinary bombs handed in for it
    var seeker: Float = 0                            // 0 to 1: how far the lock has come
    var flash: Float = 0                             // white light of the big one
    private(set) var waves: [SoundWave] = []         // bangs that have not reached the jet yet
    private(set) var bolt: (id: Int, top: V3)?       // where the current lightning strike stands
    var input = FlightInput()

    var bombsLeft: Int
    var chaffLoad: Int { jet.kind.chaff(difficulty) }
    var bay: Float = 0                               // bomb bay doors of the stealth jet, 0 shut to 1 open
    var bayQueue: [(point: V3, structure: Int?)?] = []      // bombs waiting for the doors, with their targets
    var bayNuke = false, bayUntil: Float = 0, bayRoll: Float = 0
    var snaps: [(SAMSite, Float)] = []               // sites that will chance a shot while it is open, and when
    var chaffLeft: Int
    var decoys: [Decoy] = []
    private var chaffWait: Float = 0
    var time: Float = 0
    var evaded = 0
    var samsKilled = 0
    var outcome: Outcome?
    var endTimer: Float = 0
    var message = ""
    var messageTime: Float = 0
    var shake: Float = 0
    var hitFlash: Float = 0
    var impactPoint: V3?
    private(set) var bombBlocked = false     // a tower or hillside stands in the way of that bomb
    var bombLock: V3?            // target a bomb released now would steer to
    var attract = false
    var servicing = false
    let log = FlightLog()
    private(set) var damageTaken: Float = 0, bombsDropped = 0, landings = 0
    private(set) var softest: Float = .infinity      // gentlest touchdown, m/s
    private var service: Float = 0
    private var toldEmpty = false, fuelCalls = 0, gearCalled = false, warned = Set<Int>()
    var rng: RNG
    private var acc: Float = 0
    private var burn: Float = 0

    var targetsLeft: Int { structures.filter { $0.primary && $0.alive }.count }
    var egress: Bool { !survival && targetsLeft == 0 }
    var agl: Float { jet.pos.y - terrain.surface(jet.pos) }
    var closestMissile: Missile? { inbound.min { distance($0.pos, jet.pos) < distance($1.pos, jet.pos) } }
    var inbound: [Missile] { missiles.filter { $0.guiding && !$0.fooled } }

    /// Random sites inside the map's zone, kept apart so they cover different approaches.
    static func placeSites(_ n: Int, _ zone: SAMZone, seed: Int, map: MapKind, avoiding: [SIMD2<Float>] = [], gap start: Float = 2000,
                           clear: Float = 0, where fits: (SIMD2<Float>) -> Bool = { _ in true },
                           _ r: inout RNG) -> [SIMD2<Float>] {
        var out: [SIMD2<Float>] = []
        var gap = start
        while out.count < n {
            var placed = false
            for _ in 0..<60 {
                let a = r.f(0, 2 * .pi), d = (r.f(zone.inner * zone.inner, zone.outer * zone.outer)).squareRoot()
                let p = SIMD2<Float>(sinf(a) * d, cosf(a) * d)
                guard zone.allows(p, height: Terrain.natural(p.x, p.y, seed: seed, map: map)),
                      out.allSatisfy({ simd_distance($0, p) > gap }), avoiding.allSatisfy({ simd_distance($0, p) > min(clear, gap * 1.5) }), fits(p) else { continue }
                out.append(p); placed = true
                break
            }
            if !placed { gap *= 0.85 }          // crowded zone: accept closer neighbours
        }
        return out
    }

    /// A random heading out, and sites spread along it. Terrain rules relax if a heading is short of good ground.
    static func placeExit(_ n: Int, range: Float, seed: Int, map: MapKind, avoiding: [SIMD2<Float>], layout: Int, id: Int, sector: Int? = nil) -> (heading: Float, sites: [SIMD2<Float>]) {
        var r = RNG(id * 6151 + 71 + layout * 15485863 + (sector ?? 0) * 6700417)
        for _ in 0..<8 { _ = r.next() }
        let zone = SAMZone.of(map), base = SIMD2<Float>(0, Airbase.z)
        var heading: Float = 0
        for round in 0..<40 {
            heading = r.f(-2 * .pi / 3, 2 * .pi / 3)        // 0 is north; the base lies due south
            if let k = sector { heading = heading / 5 + Float(k - 2) * 4 * .pi / 15 }      // a slice each, from west round to east
            let dir = SIMD2<Float>(sinf(heading), -cosf(heading)), across = SIMD2<Float>(-dir.y, dir.x)
            var out: [SIMD2<Float>] = []
            let ease = 1 - Float(round) / 80
            for _ in 0..<200 where out.count < n {
                let p = dir * r.f(max(3200, zone.inner), range * 1.02) + across * r.f(-2300, 2300)
                let ground = Terrain.natural(p.x, p.y, seed: seed, map: map)
                guard ground >= zone.ground.lowerBound, ground <= zone.ground.upperBound + Float(round) * 15,
                      map != .river || abs(p.x - Terrain.riverX(p.y)) > 950, map != .city || simd_length(p) > 4300,
                      simd_distance(p, base) > SAMSite.launchRange + 200,
                      out.allSatisfy({ simd_distance($0, p) > 1700 * ease }), avoiding.allSatisfy({ simd_distance($0, p) > 1500 * ease }) else { continue }
                out.append(p)
            }
            if out.count == n { return (heading, out) }
        }
        return (heading, [])
    }

    /// `layout` picks the SAM positions; the map itself depends only on the sortie.
    init(sortie: Int, layout: Int = 0, difficulty: Difficulty = .medium, airframe: Airframe = .striker, survival: Bool = false) {
        self.sortie = sortie; self.difficulty = difficulty; self.survival = survival
        if survival {
            stage = Stage.survival; bombsLeft = 0; chaffLeft = 0
            var r = RNG(stage.id * 7919 + 17 + layout * 104729)
            for _ in 0..<8 { _ = r.next() }
            let ground = stage.id * 31 + 5, zone = SAMZone.of(stage.map)
            let spots = Game.placeSites(Survival.sites, zone, seed: ground, map: stage.map, gap: 1700, &r)
            let nests = Game.placeSites(Survival.guns, zone, seed: ground, map: stage.map, avoiding: spots, gap: 1900, clear: 700, &r)
            terrain = Terrain(seed: ground, map: stage.map, flats: spots.map { FlatSpot(x: $0.x, z: $0.y, inner: 230, outer: 520) } + nests.map { FlatSpot(x: $0.x, z: $0.y, inner: 200, outer: 420) })
            targetCenter = V3(0, terrain.surface(0, 0), 0)
            for (k, p) in spots.enumerated() {
                let site = SAMSite(pos: V3(p.x, terrain.surface(p.x, p.y), p.y), yaw: r.f(0, 6), lockTime: 2.2 * difficulty.lock * r.f(0.8, 1.4), ambush: k >= Survival.awakeAtStart)
                site.spares = 999; site.cooldown = Survival.countdown + r.f(0, 9)
                sams.append(site)
            }
            for p in nests { guns.append(CIWS(pos: V3(p.x, terrain.surface(p.x, p.y), p.y), mount: nil, wait: r.f(0, 2.5))); gunOffset.append(V3()) }
            rng = r
            jet.kind = airframe
            jet.pos = V3(0, targetCenter.y + 900, 0)
            say("NO BOMBS. NO CHAFF. STAY ALIVE", 4)
            return
        }
        chaffLeft = airframe.chaff(difficulty); bombsLeft = max(Stage.number(sortie).targets, airframe.bombs(difficulty))
        let stage = Stage.number(sortie)
        self.stage = stage
        var r = RNG(stage.id * 7919 + 17 + layout * 104729)
        for _ in 0..<8 { _ = r.next() }
        let n = stage.sams + difficulty.extraSites(sortie)
        let ground = stage.id * 31 + 5
        let spots = Game.placeSites(n, SAMZone.of(stage.map), seed: ground, map: stage.map, &r)
        // One target sits in the middle; every other one is somewhere else on the map, well apart.
        let sea = stage.map == .ocean
        var outer = SAMZone.of(stage.map)
        outer.inner = 2700; outer.outer = 6500
        let town = stage.map == .city
        if town { outer.inner = 2200; outer.outer = 3300 }      // in among the towers
        if outer.riverBank != nil { outer.riverBank = 1000...3400 }
        if sea { outer.ground = -50 ... -12 }        // ships need open water, all the way round their course
        let course: Float = 780
        let outposts = Game.placeSites(stage.targets - 1, outer, seed: ground, map: stage.map, avoiding: spots, gap: 4200, clear: 1450, where: { p in
            if town { return Terrain.districts.allSatisfy { simd_distance($0, p) > 1300 } }
            return !sea || (0..<64).allSatisfy { k in       // rings at four distances, so no islet hides inside
                let a = Float(k) * .pi / 8, q = p + SIMD2<Float>(cosf(a), sinf(a)) * (course + 170) * Float(k / 16 + 1) / 4
                return Terrain.natural(q.x, q.y, seed: ground, map: stage.map) < -6
            }
        }, &r)
        for p in outposts { egressRange = max(egressRange, simd_length(p) + 2500) }
        let out = Game.placeExit(difficulty.egressSites(sortie), range: egressRange, seed: ground, map: stage.map, avoiding: spots + outposts, layout: layout, id: stage.id)
        egressHeading = out.heading
        // Missions with a nuclear strike have ways out on every side, and pick one when the time comes.
        let range = egressRange
        let sides = sortie < Game.firstStrike ? [] : (0..<5).map {
            Game.placeExit(difficulty.egressSites(sortie), range: range, seed: ground, map: stage.map, avoiding: spots + outposts + out.sites, layout: layout, id: stage.id, sector: $0)
        }.filter { $0.sites.count == out.sites.count }
        exits = [out] + sides
        let strike = sortie < Game.firstStrike ? nil : Game.placeStrike(Game.guards(difficulty), seed: ground, map: stage.map, avoiding: [[0, 0]] + spots + outposts + exits.flatMap(\.sites), heading: out.heading, layout: layout, id: stage.id)
        let river = stage.map == .river
        var flats: [FlatSpot] = sea ? [] : [FlatSpot(x: 0, z: 0, inner: river ? 480 : 600, outer: river ? 900 : 1500, open: 0)]
        for (k, p) in outposts.enumerated() where !sea {
            flats.append(k < stage.moving ? FlatSpot(x: p.x, z: p.y, inner: 640, outer: 1100, open: 300) : FlatSpot(x: p.x, z: p.y, inner: 290, outer: 750, open: 240))
        }
        let shield = strike?.sites ?? []
        for p in spots + exits.flatMap(\.sites) + shield { flats.append(FlatSpot(x: p.x, z: p.y, inner: 290, outer: 750)) }
        if let p = strike?.at { flats.append(FlatSpot(x: p.x, z: p.y, inner: 420, outer: 1000)) }
        flats.append(FlatSpot(x: 0, z: Airbase.z, inner: 1500, outer: 2600, level: Airbase.level))
        terrain = Terrain(seed: ground, map: stage.map, flats: flats)
        targetCenter = V3(0, terrain.surface(0, 0), 0)
        rng = r
        let lock = max(2, 3.4 - Float(sortie) * 0.12) * difficulty.lock, wait = stage.cooldown * difficulty.cooldown
        sams = spots.map { p in
            let site = SAMSite(pos: V3(p.x, terrain.surface(p.x, p.y), p.y), yaw: r.f(0, 6), lockTime: lock * r.f(0.8, 1.5))
            site.cooldown = r.f(0, wait * 0.6)
            return site
        }
        for (k, p) in out.sites.enumerated() {      // staggered, so they do not all fire the moment they wake
            let site = SAMSite(pos: V3(p.x, terrain.surface(p.x, p.y), p.y), yaw: Float(k), lockTime: lock * 1.2, ambush: true)
            site.cooldown = 1 + Float(k) * min(5, wait / Float(out.sites.count))
            sams.append(site)
        }
        let t = targetCenter
        func add(_ k: Structure.Kind, _ x: Float, _ z: Float, _ half: V3, _ primary: Bool) {
            structures.append(Structure(kind: k, pos: t + V3(x, 0, z), half: half, primary: primary))
        }
        if stage.map == .ocean {
            add(.ship, 0, 0, [15, 15, 88], true)
            add(.ship, 560, -260, [15, 15, 88], false)
        } else {
        add(.bunker, 0, 0, [34, 15, 24], true)
        if town {
        add(.silo, 110, -70, [15, 21, 15], false)
        add(.hangar, -130, 70, [26, 13, 36], false)
        } else {
        add(.silo, 190, -90, [15, 21, 15], false)
        add(.silo, 232, -90, [15, 21, 15], false)
        add(.hangar, -200, 60, [26, 13, 36], false)
        add(.hangar, -200, -50, [26, 13, 36], false)
        add(.tower, 70, 130, [7, 27, 7], false)
        }
        }
        // Journeys: every moving target crosses miles of country, or open sea, to reach its outpost.
        var keepOut: [(at: SIMD2<Float>, r: Float)] = (spots + out.sites + shield).map { ($0, 280) }
        if let p = strike?.at { keepOut.append((p, 900)) }
        keepOut.append(([0, 0], 1100)); if sea { keepOut.append(([560, -260], 900)) }
        for p in outposts.dropFirst(stage.moving) { keepOut.append((p, 1050)) }
        let ways = stage.moving == 0 ? nil : Pathfinder(terrain, keepOut: keepOut)
        var others: [(Float) -> SIMD2<Float>] = [{ _ in [0, 0] }]
        for p in outposts.dropFirst(stage.moving) { others.append { _ in p } }
        for (k, p) in outposts.enumerated() {
            let at = V3(p.x, terrain.surface(p.x, p.y), p.y)
            let kind: Structure.Kind = sea ? .ship : [.silo, .hangar, .bunker][k % 3]
            let half: V3 = kind == .ship ? [15, 15, 88] : (kind == .silo ? [15, 21, 15] : (kind == .hangar ? [26, 13, 36] : [34, 15, 24]))
            guard k < stage.moving, let ways = ways else { structures.append(Structure(kind: kind, pos: at, half: half, primary: true)); continue }
            // Later ones have further to go, so there is time to deal with them one after another.
            let time = 200 + 30 * Float(stage.targets) + 75 * Float(k), stop: Float = sea ? 170 : 80
            ways.flood(to: p)
            let from = ways.starts((time * 23)...(time * 28), within: 9000)
            var best: (lane: Lane, score: Float)?
            for _ in 0..<40 {
                let lane = from.isEmpty ? Lane([p + [600, 0], p]) : ways.lane(from: from[Int(r.next() % UInt64(from.count))], to: p)
                let trip = Route(lane: lane, end: at, stop: stop, deadline: time)
                var apart: Float = 5000
                for t in stride(from: Float(0), through: time, by: 20) { let w = trip.at(t); for o in others { apart = min(apart, simd_distance(o(t), [w.x, w.z])) } }
                let direct = simd_distance(lane.points[0], p) / max(lane.length, 1)
                let score = min(apart, 3500) + 2500 * direct - (apart < 1600 ? 4000 : 0) - (direct < 0.6 ? 3000 : 0) + 20000      // spread out, and really going somewhere
                if score > best?.score ?? -1 { best = (lane, score) }
            }
            let lane = best!.lane, road = Route(lane: lane, end: at, stop: stop, deadline: time * difficulty.deadline), plan = Route(lane: lane, end: at, stop: stop, deadline: time)
            others.append { let w = plan.at($0); return [w.x, w.z] }
            if sea {
                structures.append(Structure(kind: .ship, pos: at, half: half, primary: true, route: road))
                structures.append(Structure(kind: .tower, pos: at, half: [7, 27, 7], primary: false))      // the buoy tower it is making for
            } else {
                // A small column: the marked vehicle in the middle, trucks ahead and behind.
                structures.append(Structure(kind: .hangar, pos: at, half: [26, 13, 36], primary: false))      // the depot they are making for
                for s in [Float(0), -1, 1] {
                    var way = road; way.lag = s * 48
                    let lead = s == 0 && k % 2 == 0
                    structures.append(Structure(kind: lead ? .tank : .truck, pos: at, half: lead ? [5, 3.2, 9] : [4, 3.6, 9], primary: s == 0, route: way))
                }
            }
        }
        moveTargets()
        for (kind, x, z, half) in [(Structure.Kind.hangar, Float(210), Float(-160), V3(26, 13, 36)), (.hangar, 210, -40, V3(26, 13, 36)), (.tower, 190, 90, V3(7, 27, 7))] {
            structures.append(Structure(kind: kind, pos: Airbase.center + V3(x, 0, z), half: half, primary: false))
        }
        if let s = strike {
            let at = V3(s.at.x, terrain.surface(s.at.x, s.at.y), s.at.y)
            stronghold = structures.count
            structures.append(Structure(kind: .plant, pos: at, half: [70, 34, 55], primary: false))
            for (k, p) in s.sites.enumerated() {
                let site = SAMSite(pos: V3(p.x, terrain.surface(p.x, p.y), p.y), yaw: Float(k), lockTime: lock * 1.1, ambush: true, shield: true)
                site.cooldown = 1 + Float(k) * min(5, wait / Float(s.sites.count))
                sams.append(site)
            }
        }
        // Close-in guns ring the targets; at sea they ride on the target ships.
        let ships = structures.indices.filter { structures[$0].kind == .ship }
        for k in 0..<Game.gunCount(sortie) {
            var spot: V3?, mount: Int?
            if !ships.isEmpty {
                let i = ships[k % ships.count], end: Float = k < ships.count ? -44 : 60
                if k < ships.count * 2 { mount = i; spot = structures[i].pos + V3(0, end < 0 ? 14 : 9.6, end) }
            } else {
                for _ in 0..<80 where spot == nil {
                    let a = r.f(0, 2 * .pi), d = r.f(450, 2000), x = sinf(a) * d, z = cosf(a) * d, y = terrain.height(x, z)
                    if y > 6 && abs(terrain.height(x + 25, z) - terrain.height(x - 25, z)) < 16 && guns.allSatisfy({ flatLength($0.pos - V3(x, 0, z)) > 500 }) {
                        spot = V3(x, terrain.surface(x, z), z)
                    }
                }
            }
            if let p = spot { guns.append(CIWS(pos: p, mount: mount, wait: r.f(0.5, 3))); gunOffset.append(mount.map { p - structures[$0].pos } ?? V3()) }
        }
        jet.kind = airframe; jet.signature = airframe.signature
        jet.pos = V3(0, max(900, terrain.surface(0, 13500) + 350, terrain.surface(0, 14500) + 350), 14500)
        say(targetsLeft == 1 ? "DESTROY THE BUNKER" : "DESTROY \(targetsLeft) TARGETS" + (stage.moving > 0 ? " - STOP \(stage.moving) BEFORE \(stage.moving == 1 ? "IT ARRIVES" : "THEY ARRIVE")" : ""), 5)
        moveTargets()
    }

    // MARK: Lightning

    /// The strike in progress or just past on a storm stage: when it began and which one it is.
    static func strike(_ t: Float) -> (start: Float, id: Int)? {
        let slot: Float = 3.4, n = Int(t / slot)
        guard t > 1 else { return nil }
        var r = RNG(n * 131 + 7); _ = r.next(); _ = r.next()
        guard r.f() < 0.85 else { return nil }
        let start = Float(n) * slot + r.f(0.1, slot - 1.6)
        return t >= start ? (start, n) : nil
    }
    /// 0 to 1: a flash, a blink of dark, then a second flash that dies away. Two pulses at most every few seconds.
    static func lightning(_ t: Float) -> Float {
        guard let s = strike(t) else { return 0 }
        let a = t - s.start
        return a < 0.12 ? 1 : (a < 0.24 ? 0.15 : max(0, 1 - (a - 0.24) / 0.95))
    }

    // MARK: Moving targets

    /// Where a structure is at time `t`. Recordings use this too, so replays need no extra data.
    func place(_ i: Int, at t: Float) -> (pos: V3, yaw: Float) {
        guard let w = structures[i].route?.at(t) else { return (structures[i].pos, 0) }
        return (V3(w.x, terrain.surface(w.x, w.z), w.z), w.yaw)
    }
    /// Mission targets still under way and the seconds until each arrives, most urgent first.
    var movers: [(index: Int, left: Float)] {
        structures.indices.compactMap { i in
            guard structures[i].primary, structures[i].alive, let r = structures[i].route else { return nil }
            return (i, max(0, r.deadline - time))
        }.sorted { $0.left < $1.left }
    }
    /// Counts down the convoys and ships. One that gets through ends the mission, unless a bomb is already on its way to it.
    private func checkArrivals() {
        guard let m = movers.first else { return }
        let name = structures[m.index].kind == .ship ? "SHIP" : "CONVOY"
        for (k, s) in [Float(60), 30].enumerated() where m.left <= s && m.left > s - 1 && warned.insert(m.index * 2 + k).inserted {
            say("\(name) ARRIVES IN \(Int(s)) SECONDS", 3)
        }
        if m.left <= 0 && !bombs.contains(where: { $0.target == m.index }) {
            outcome = .escaped
            log.note(time, "\(name) ARRIVED")
            say("\(name) REACHED ITS DESTINATION", 4)
        }
    }
    func moveTargets() {
        for i in structures.indices where structures[i].route != nil && structures[i].alive {
            let w = place(i, at: time)
            structures[i].pos = w.pos; structures[i].yaw = w.yaw
        }
        for (k, g) in guns.enumerated() { if let m = g.mount { g.pos = structures[m].world(gunOffset[k]) } }
    }

    /// Another jet for a mission that has not begun.
    func refit(_ k: Airframe) { guard time == 0 || attract else { return }; jet.kind = k; bombsLeft = fullLoad; chaffLeft = chaffLoad }
    func say(_ s: String, _ t: Float = 2.5) { message = s; messageTime = t }

    // MARK: Frame update

    func update(_ dt: Float) {
        let dt = min(dt, 0.1)
        if attract { updateAttract(dt); return }
        acc += dt
        let h: Float = 1 / 120
        while acc >= h { step(h); acc -= h }
        stepParticles(dt)
        messageTime -= dt
        shake = max(0, shake - dt * 1.6)
        hitFlash = max(0, hitFlash - dt * 2)
        flash = max(0, flash - dt * 0.45)
        let fall = jet.alive && !jet.onGround && bombsLeft > 0 && !strikeOn ? solveDrop() : nil
        impactPoint = fall?.point
        let aim = fall.flatMap { lock($0.point, $0.time) }
        bombLock = aim?.point
        bombBlocked = aim.map { blocked($0) } ?? false
        smoulder(dt)
    }
    /// Smoke from everything that burns.
    func smoulder(_ dt: Float) {
        burn -= dt
        if burn <= 0 {
            burn = 0.16
            for s in structures where !s.alive { smokeColumn(s.pos + V3(0, s.half.y * 0.5, 0), 14) }
            for s in sams where !s.alive { smokeColumn(s.pos, 8) }
            if jet.alive && jet.hp < 60 { puff(jet.pos - jet.fwd * 6, V3(), 1.6, 2, 5, [0.2, 0.2, 0.2, 0.7]) }
        }
    }

    private func updateAttract(_ dt: Float) {
        time += dt
        let a = time * 0.09, r: Float = 2300
        let p = V3(sinf(a) * r, 0, cosf(a) * r)
        jet.pos = V3(p.x, stage.map == .city ? targetCenter.y + 640 : max(targetCenter.y + 420, terrain.surface(p) + 260), p.z)
        let yaw = Quat(angle: a + .pi / 2 + .pi, axis: V3(0, 1, 0))
        jet.rot = yaw * Quat(angle: 0.6, axis: V3(0, 0, 1))
        jet.vel = jet.fwd * 200
        jet.engine = 0.95
        stepParticles(dt)
    }

    func step(_ dt: Float) {
        time += dt
        log.record(time, jet)
        if jet.alive && time - (jetPath.last?.t ?? -1) > 0.03 {
            jetPath.append(JetFrame(t: time, jet: jet, bay: bay))
            if jetPath.count > 2400 { jetPath.removeFirst(1200) }
        }
        moveTargets()
        if jet.alive {
            let nearBase = !survival && flatLength(jet.pos - Airbase.center) < 5500
            // Wheels look after themselves: down when slowing for the runway, up once climbing away from it.
            if leaving && !jet.onGround && (jet.speed > 150 || !nearBase || (agl > 90 && jet.vel.y < -3)) { leaving = false }
            let slack: Float = gearCalled ? 10 : 0       // once down they stay down through small changes in speed and height
            let wantGear = jet.onGround || jet.climbOut > 0 || (!leaving && nearBase && jet.speed < 150 + slack && (agl < 260 + slack * 4 || jet.speed < 118 + slack))
            if wantGear != gearCalled { gearCalled = wantGear; say(wantGear ? "GEAR DOWN" : "GEAR UP", 1.5) }
            jet.gear = clamp(jet.gear + (wantGear ? dt : -dt) / 1.2, 0, 1)
            let wantFlaps = wantGear || (nearBase && jet.speed < 135)
            jet.flaps = clamp(jet.flaps + (wantFlaps ? dt : -dt) / 1.5, 0, 1)
            if !attract && !servicing && !survival {
                jet.burn(dt)
                let level = jet.fuel <= 0 ? 3 : (jet.fuel < 0.1 ? 2 : (jet.fuel < Game.lowFuel ? 1 : 0))
                if level > fuelCalls { say(["", "LOW FUEL - LAND AT BASE", "FUEL CRITICAL - LAND NOW", "OUT OF FUEL - GLIDE TO BASE"][level], 5) }
                fuelCalls = level
                if level == 3 { input.throttle = min(input.throttle, 0.5); jet.engine = min(jet.engine, 0.13) }
            }
            if jet.onGround { groundRoll(dt) } else {
            jet.step(dt, input)
            if jet.climbOut > 0 {        // just off the runway: keep it going up, whatever the wing thinks
                jet.climbOut -= dt
                let t = 5 - jet.climbOut, h = jet.pos.y - Airbase.restHeight
                if h > 40 || input.pitch < -0.4 { jet.climbOut = 0 }
                else { jet.vel.y = max(jet.vel.y, min(6, 1 + t * 6)); jet.pos.y = max(jet.pos.y, Airbase.restHeight + 0.05) }
            }
            // Ground effect: with the gear down, the last few metres cushion a reasonable descent.
            let h = jet.pos.y - Airbase.restHeight
            if jet.gear > 0.5 && h < 45 && jet.vel.y > -21 && Airbase.contains(jet.pos) {
                let sink = -(2.5 + max(h, 0) * 0.32)
                if jet.vel.y < sink { jet.vel.y += (sink - jet.vel.y) * min(1, dt * 6) }
            }
            shake = max(shake, jet.stall * 0.4)
            if Airbase.contains(jet.pos) && jet.pos.y <= Airbase.restHeight { touchdown() }
            else if collides(jet.pos) || collides(jet.pos + jet.fwd * 7) || collides(jet.pos + jet.right * 4.5) || collides(jet.pos - jet.right * 4.5) {
                killJet(.crashed)
            }
            }
        } else if outcome != .success { endTimer += dt }

        stepBay(dt)
        // A site guides one missile at a time; otherwise each fires whenever its own timer allows.
        for s in sams where s.step(dt, jet, terrain) && outcome == nil && !missiles.contains(where: { $0.site === s && $0.guiding }) && (!survival || countdown == 0 && inbound.count < Survival.inbound(wave, difficulty)) {
            launch(s)
        }
        stepGuns(dt)
        for s in sams where s.alive && s.state != .search {
            s.state = missiles.contains { $0.site === s && $0.guiding && !$0.homing } ? .guide : .track
        }
        chaffWait -= dt
        for d in decoys { d.step(dt) }
        decoys.removeAll { $0.age > 5 }
        for m in missiles { stepMissile(m, dt) }
        defer { stepSound() }
        for m in missiles { if let k = m.track { m.done ? log.finish(k, time, m.pos, hit: m.hit) : log.extend(k, time, m.pos) } }
        for m in missiles where m.done { m.trail.head = nil }
        missiles.removeAll { $0.done }
        for t in trails { while let p = t.points.first, time - p.born > Trail.life { t.points.removeFirst() } }
        trails.removeAll { $0.points.isEmpty }
        stepBombs(dt)
        stepShocks()
        stepSeeker(dt)
        checkMission(dt)
    }

    // MARK: Landing

    /// What is wrong with the current approach, or nil when a touchdown now would be safe.
    var landingFault: String? {
        if jet.speed > 150 { return "TOO FAST" }
        if jet.vel.y < -20 { return "SINKING TOO FAST" }
        if abs(jet.bankAngle) > 0.4 { return "LEVEL THE WINGS" }
        if jet.pitchAngle < -0.22 || jet.pitchAngle > 0.42 { return "NOSE LEVEL" }
        return nil
    }

    var needsBase: Bool { !survival && ((bombsLeft == 0 && !egress && nukeInFlight == nil && !shocks.contains { $0.nuclear }) || jet.hp < 60 || jet.fuel < Game.lowFuel) }

    /// Speed and height advice on the way in, nil when the jet is not on an approach.
    var approachAdvice: (speed: String, height: String, good: Bool)? {
        let d = Airbase.center - jet.pos, dist = flatLength(d)
        let inbound = dist < 1500 || (d.x * jet.vel.x + d.z * jet.vel.z) > 0.7 * dist * flatLength(jet.vel)
        guard !survival, jet.alive, !jet.onGround, !leaving, dist < 7500, agl < 900, inbound, needsBase || jet.speed < 150 else { return nil }
        // Aim a few hundred metres past the near end of the runway, on a three-degree slope.
        let slope = max(0, abs(jet.pos.z - Airbase.z) - Airbase.halfLength + 400) * 0.052
        let h = jet.pos.y - Airbase.restHeight, off = h - slope, room = 15 + slope * 0.25
        let speed = jet.speed > 130 ? "SLOW TO 240 KT" : (jet.speed < 80 ? "ADD POWER" : "SPEED OK")
        let height = dist < 1500 ? (h > 90 ? "TOO HIGH" : "HOLD IT LEVEL") : (off > room ? "TOO HIGH" : (off < -room ? "TOO LOW" : "HEIGHT OK"))
        return (speed, height, speed == "SPEED OK" && !height.hasPrefix("TOO"))
    }

    /// Direction to land in from where the jet is now: +1 is toward +Z (south), -1 toward -Z.
    var landingDirection: Float { jet.pos.z < Airbase.z ? 1 : -1 }
    /// Instrument landing needles, -1...1 each. `course` > 0: the runway centreline is to the right.
    /// `slope` > 0: the three-degree glide path is above. Like the real thing, fly toward the line.
    var ils: (course: Float, slope: Float)? {
        let dir = landingDirection
        let out = (Airbase.z - dir * (Airbase.halfLength - 400) - jet.pos.z) * dir      // metres to the touchdown point
        guard showGuides, out > 0, jet.vel.z * dir > 0 else { return nil }
        // Full scale narrows with distance, but never so far that the needles get twitchy near the ground.
        let side = jet.pos.x * dir, below = Airbase.restHeight + out * 0.052 - jet.pos.y
        return (clamp(side / max(60, (out + 2000) * 0.07), -1, 1), clamp(below / max(18, out * 0.025), -1, 1))
    }
    /// Show landing guidance when the jet has a reason to land and is on its way in.
    var showGuides: Bool {
        guard !survival, jet.alive, !jet.onGround, !leaving, outcome == nil else { return false }
        let d = Airbase.center - jet.pos, dist = flatLength(d)
        guard dist < 11000 else { return false }
        let toward = dist < 1500 || d.x * jet.vel.x + d.z * jet.vel.z > 0.5 * dist * flatLength(jet.vel)
        return toward && (needsBase || jet.gear > 0 || bombsLeft < fullLoad || jet.hp < 100 || jet.fuel < 0.6)
    }

    private func touchdown() {
        guard jet.vel.y <= 0 else { return }
        if let fault = landingFault {
            say("BAD LANDING - " + fault, 4)
            killJet(.crashed)
            return
        }
        softest = min(softest, -jet.vel.y); landings += 1
        log.note(time, "LANDED")
        jet.onGround = true
        jet.pos.y = Airbase.restHeight
        jet.vel.y = 0
        shake = max(shake, 0.5)
        events.append(.touchdown)
        say("TOUCHDOWN - POWER TO BRK", 3)
        for s in [Float(-1.5), 1.5] { puff(jet.pos + jet.right * s - V3(0, 1.6, 0), jet.vel * 0.3, 1.2, 1.2, 4, [0.8, 0.8, 0.8, 0.6]) }
    }

    private func groundRoll(_ dt: Float) {
        jet.roll(dt, input)
        jet.pos.y = Airbase.restHeight
        let v = flatLength(jet.vel)
        // Rotate and lift off.
        if v > 78 && input.pitch > 0.2 && jet.pitchAngle > 0.035 {
            jet.onGround = false; servicing = false
            log.note(time, "TAKEOFF")
            jet.climbOut = 5; leaving = true; jet.vel.y = 1; jet.pos.y += 0.05
            return
        }
        if !Airbase.contains(jet.pos) {          // edge of the field: hold the jet there
            jet.pos.x = clamp(jet.pos.x, -Airbase.halfWidth + 1, Airbase.halfWidth - 1)
            jet.pos.z = clamp(jet.pos.z, Airbase.z - Airbase.halfLength + 1, Airbase.z + Airbase.halfLength - 1)
            jet.vel = V3()
        }
        let done = bombsLeft >= fullLoad && chaffLeft == chaffLoad && jet.hp >= 100 && jet.fuel >= 1
        if v < 4 && (bombsLeft < fullLoad || chaffLeft < chaffLoad || jet.hp < 100 || jet.fuel < 0.9) { if !servicing { messageTime = 0 }; servicing = true }
        guard servicing else { return }
        // Ground crew: tow the jet onto the centreline facing the longer end, then load and repair.
        jet.vel = V3()
        jet.pos.x += (0 - jet.pos.x) * min(1, dt * 1.2)
        let goal: Float = jet.pos.z > Airbase.z ? 0 : .pi
        var d = goal - jet.heading; d = atan2f(sinf(d), cosf(d))
        jet.rot = (Quat(angle: -clamp(d, -1.2 * dt, 1.2 * dt), axis: V3(0, 1, 0)) * jet.rot).normalized
        jet.hp = min(100, jet.hp + 22 * dt)
        jet.fuel = min(1, jet.fuel + dt / 5)
        service += dt
        if service > 0.45 && (bombsLeft < fullLoad || chaffLeft < chaffLoad) {
            service = 0; events.append(.bombAway)
            if chaffLeft < chaffLoad { chaffLeft += 1 }
            if bombsLeft < fullLoad { bombsLeft += 1 }
        }
        if done && abs(d) < 0.03 {
            servicing = false; toldEmpty = false
            events.append(.serviced)
            say("READY - FULL POWER, PULL UP AT 160 KT", 5)
        }
    }

    // MARK: Missiles

    func launch(_ s: SAMSite) {
        let range = distance(s.pos, jet.pos)
        let aim = Missile.intercept(from: s.antenna, target: jet.pos, vel: jet.vel, speed: clamp(range / 11, 420, 640))
        let m = Missile(site: s, aim: aim)
        missiles.append(m); trails.append(m.trail)
        m.track = log.begin(.missile, time, m.pos)
        m.path = [FlightFrame(t: time, pos: m.pos, vel: m.vel)]; m.fired = (s.radarYaw, s.elevation, s.rounds)
        s.rounds -= 1
        s.cooldown = stage.cooldown * difficulty.cooldown * rng.f(0.75, 1.3) * (survival ? Survival.pace(wave) : 1)      // this site's own reload, nobody else's
        if s.rounds == 0 { s.reload = survival ? 12 * Survival.pace(wave) : 30 }
        launchSmoke(s)
        events.append(.launch)
    }
    func launchSmoke(_ s: SAMSite) {
        for _ in 0..<14 { puff(s.pos + V3(0, 3, 0), V3(rng.f(-16, 16), rng.f(0, 7), rng.f(-16, 16)), 2.6, 5, 9, [0.8, 0.78, 0.72, 0.75]) }
    }

    private func stepMissile(_ m: Missile, _ dt: Float) {
        let wasGuiding = m.guiding
        let old = m.pos
        let miss = m.step(dt, jet)
        if time - m.path.last!.t > 0.03 { m.path.append(FlightFrame(t: time, pos: m.pos, vel: m.vel)) }
        let tail = Trail.Point(pos: old - normalize(m.vel) * 4, born: time, strength: m.burning ? 1 : 0.6)
        m.trail.head = tail
        if m.trail.points.last.map({ distance($0.pos, tail.pos) > 22 }) ?? true { m.trail.points.append(tail) }
        // The fuze fires at closest approach, not on first entering the radius.
        let opening = dot(jet.pos - m.pos, jet.vel - m.vel) > 0
        if jet.alive && m.age > 0.8 && (miss < 5 || (miss < Missile.fuzeRadius && opening)) {
            m.done = true; m.hit = true
            m.path.append(FlightFrame(t: time, pos: m.pos, vel: m.vel))
            explode(m.pos, 12, sound: 0.8)
            let flying = jet.alive
            if outcome != .success { damageJet(miss < 6 ? 48 : lerp(42, 15, (miss - 6) / (Missile.fuzeRadius - 6))); if flying && !jet.alive { killer = m } }
            return
        }
        if m.fooled, let d = m.decoy, distance(d.pos, m.pos) < 14 || d.age > 5 { m.done = true; explode(m.pos, 10, sound: 0.4); return }
        if m.guiding && !m.fooled && opening && m.age > 1.5 { m.guiding = false }
        if wasGuiding && !m.guiding && !m.fooled && jet.alive && outcome == nil {
            evaded += 1
            events.append(.evaded)
            say("MISSILE DEFEATED", 1.4)
        }
        if survival && wasGuiding && m.guiding && !m.fooled && jet.alive && outcome == nil && m.pos.y < terrain.surface(m.pos) {     // led into a mountainside
            evaded += 1; events.append(.evaded); say("MISSILE HIT THE MOUNTAIN", 1.4)
        }
        if m.pos.y < terrain.surface(m.pos) { m.done = true; explode(m.pos, 10, sound: 0.35); }
        else if m.age > 28 || m.lostFor > 3.5 || (!m.burning && m.speed < 190) { m.done = true; explode(m.pos, 7, sound: 0.2) }
    }

    // MARK: Countermeasures

    /// Seconds before impact during which chaff pulls a missile off for good. Earlier than this the seeker
    /// has time to find the jet again; later, the jet and the cloud are both inside its reach.
    static let chaffWindow: ClosedRange<Float> = 1.0...3.0
    static func timeToImpact(_ m: Missile, _ j: Aircraft) -> Float {
        let d = j.pos - m.pos, l = max(length(d), 1), closing = dot(m.vel - j.vel, d / l)
        return closing > 20 ? l / closing : 99
    }
    func releaseChaff() {
        guard jet.alive, !attract, !jet.onGround, outcome == nil, chaffWait <= 0, chaffLeft > 0 else { return }
        chaffLeft -= 1; chaffWait = 0.6
        let d = Decoy(pos: jet.pos - jet.fwd * 9, vel: jet.vel * 0.45)
        decoys.append(d)
        events.append(.chaff)
        log.note(time, "CHAFF"); log.blasts.append(FlightLog.Blast(t: time, pos: d.pos, size: 5))
        for _ in 0..<26 {
            let v = jet.vel * rng.f(0.2, 0.5) + V3(rng.f(-22, 22), rng.f(-18, 18), rng.f(-22, 22)), l = rng.f(1.2, 2.6)
            particles.append(Particle(pos: d.pos, vel: v, life: l, maxLife: l, size: 0.7, grow: 0, color: [0.9, 0.95, 1, 1], look: .spark))
        }
        for _ in 0..<4 { puff(d.pos, d.vel + V3(rng.f(-8, 8), rng.f(-6, 6), rng.f(-8, 8)), 2.4, 3, 4, [0.85, 0.88, 0.92, 0.5]) }
        var fooled = 0, early = false, late = false
        for m in inbound {
            let t = Game.timeToImpact(m, jet)
            // Flying side-on to the missile hides the jet's own motion, so the cloud works from further out.
            let beam = abs(dot(jet.vel, normalize(jet.pos - m.pos))) < 80 ? Float(1.2) : 0
            if t < Game.chaffWindow.lowerBound { late = true }
            else if t <= Game.chaffWindow.upperBound + beam { m.decoy = d; m.distracted = 0; fooled += 1 }
            else { early = true; if t < 9 { m.decoy = d; m.distracted = 0.7 } }
        }
        if fooled > 0 {
            evaded += fooled; events.append(.evaded)
            say(fooled == 1 ? "CHAFF - MISSILE DECOYED" : "CHAFF - \(fooled) MISSILES DECOYED", 1.8)
        } else if late { say("CHAFF TOO LATE", 1.5) } else if early { say("CHAFF TOO EARLY", 1.5) }
    }

    // MARK: Close-in guns

    private func stepGuns(_ dt: Float) {
        for g in guns where outcome == nil && countdown == 0 {
            if let r = g.step(dt, jet, terrain, range: Game.gunRange, &rng) { rounds.append(r); log.shots.append(FlightLog.Shot(t: time, pos: r.pos, vel: r.vel, orange: r.orange)) }
        }
        aaTalk -= dt
        for i in rounds.indices {
            let rel = rounds[i].pos - jet.pos, v = (rounds[i].vel - jet.vel) * dt
            let u = clamp(-dot(rel, v) / max(dot(v, v), 1e-4), 0, 1)
            if jet.alive && length(rel + v * u) < 5.5 { rounds[i].age = 99; graze(CIWS.damage) }
            rounds[i].vel.y -= gravity * dt
            rounds[i].pos += rounds[i].vel * dt
            rounds[i].age += dt
            if rounds[i].age > 1 && rounds[i].pos.y < terrain.surface(rounds[i].pos) { rounds[i].age = 99 }
        }
        rounds.removeAll { $0.age > CIWS.roundLife }
    }

    /// Light damage from gunfire: no big flash, and the message does not repeat for every round.
    private func graze(_ d: Float) {
        guard jet.alive, outcome != .success else { return }
        let d = d * jet.kind.frailty
        damageTaken += min(d, jet.hp); aaDamage += min(d, jet.hp)
        jet.hp -= d; shake = max(shake, 0.3); hitFlash = max(hitFlash, 0.09)
        if jet.hp <= 0 { killJet(.shotDown) }
        else if aaTalk <= 0 { aaTalk = 2.5; events.append(.hit); log.note(time, "HIT BY CIWS"); say("GUN HITS - DAMAGE \(Int((100 - jet.hp).rounded(.up)))%", 2) }
    }

    // MARK: Bombs

    func dropBomb() {
        guard !survival, jet.alive, !attract, !jet.onGround, outcome == nil else { return }
        guard bombsLeft > 0 else { events.append(.noBombs); return }
        if let cue = strikeCue {        // the nuclear bomb is not let go where it would be wasted, or fatal
            switch cue {
            case .tooFar: say("NO LOCK - GET CLOSER", 2)
            case .turnIn: say("NO LOCK - POINT AT THE TARGET", 2)
            case .locking: say("WAIT FOR LOCK", 1.2)
            case .tooClose: say("TOO CLOSE - TURN AWAY AND COME BACK", 2)
            case .ready: if jet.kind.hasBay { bayNuke = true } else { fireNuke() }
            }
            return
        }
        let k = solveDrop().flatMap { lock($0.point, $0.time) }
        if !jet.kind.hasBay { release(k) } else if bayQueue.count < bombsLeft { bayQueue.append(k) }
    }
    func fireNuke() {
        bombsLeft -= 1; bombsDropped += 1
        let trail = Trail(), track = log.begin(.bomb, time, jet.pos); seeker = 0
        track.lit = time + 0.45
        bombs.append(Bomb(pos: jet.pos - jet.up * 2, vel: jet.vel - jet.up * 6, aim: structures[stronghold!].pos, target: nil, nuclear: true, trail: trail,
                          track: track))
        events.append(.bombAway); events.append(.explosion(0.7, pitch: 0.8, far: 300))
        log.note(time, "NUCLEAR MISSILE AWAY")
        say("MISSILE AWAY - TURN AND RUN", 3)
    }
    func release(_ k: (point: V3, structure: Int?)?) {
        bombsLeft -= 1
        bombs.append(Bomb(pos: jet.pos - jet.up * 2, vel: jet.vel - jet.up * 3, aim: k?.point, target: k?.structure,
                          track: log.begin(.bomb, time, jet.pos)))
        bombsDropped += 1
        events.append(.bombAway)
    }

    static func bombStep(_ p: inout V3, _ v: inout V3, _ dt: Float) {
        v += (V3(0, -gravity, 0) - v * (length(v) * 1.6e-5)) * dt
        p += v * dt
    }

    /// Continuously computed impact point: the same ballistics as a real bomb, run ahead of time.
    func predictImpact() -> V3? { solveDrop()?.point }
    func solveDrop() -> (point: V3, time: Float)? {
        var p = jet.pos - jet.up * 2 + jet.vel * bayDelay, v = jet.vel - jet.up * 3
        for k in 0..<700 {
            Game.bombStep(&p, &v, 0.05)
            let s = terrain.surface(p)
            if p.y <= s { p.y = s; return (p, Float(k + 1) * 0.05 + bayDelay) }
        }
        return nil
    }

    static let bombSteer: Float = 18     // m/s2 the guidance fins can pull sideways

    /// The bomb can only correct so far while it falls, so higher releases get a wider window.
    static func lockRadius(_ fall: Float) -> Float { clamp(0.5 * bombSteer * fall * fall * 0.6, 45, 320) }

    /// Mission targets come first, then SAM sites, then guns. For a moving target, aiming
    /// at it or ahead of it both count; the bomb works out the lead.
    func lock(_ impact: V3, _ fall: Float) -> (point: V3, structure: Int?)? {
        let r = Game.lockRadius(fall)
        func nearest(_ pts: [V3]) -> V3? {
            pts.filter { flatLength($0 - impact) < r }.min { flatLength($0 - impact) < flatLength($1 - impact) }
        }
        var best: (Int, Float)?
        for i in structures.indices where structures[i].primary && structures[i].alive {
            let d = min(flatLength(place(i, at: time + fall).pos - impact), flatLength(structures[i].pos - impact))
            if d < r && d < best?.1 ?? .infinity { best = (i, d) }
        }
        if let (i, _) = best { return (structures[i].pos + V3(0, structures[i].half.y, 0), i) }
        return (nearest(sams.filter { $0.alive && $0.awake }.map(\.pos)) ?? nearest(guns.filter { !$0.dead }.map(\.pos))).map { ($0, nil) }
    }
    func lockTarget(_ impact: V3, _ fall: Float) -> V3? { lock(impact, fall)?.point }

    /// Would a bomb released now, steering for this target, fly into a building or a hillside first?
    func blocked(_ k: (point: V3, structure: Int?)) -> Bool {
        guard stage.map != .ocean else { return false }
        var b = Bomb(pos: jet.pos - jet.up * 2 + jet.vel * bayDelay, vel: jet.vel - jet.up * 3, aim: k.point, target: k.structure), t = bayDelay
        while t < 40 {
            guide(&b, 0.05, at: time + t); Game.bombStep(&b.pos, &b.vel, 0.05); b.age += 0.05; t += 0.05
            if b.pos.y <= terrain.surface(b.pos) || (k.structure == nil && b.pos.y < k.point.y - 5) {
                let goal = k.structure.map { place($0, at: time + t).pos } ?? k.point
                return flatLength(b.pos - goal) > 45
            }
        }
        return true
    }

    private func guide(_ b: inout Bomb, _ dt: Float, at now: Float) {
        guard var aim = b.aim, b.age > 0.4 else { return }
        func fall(to y: Float) -> Float { (b.vel.y + (b.vel.y * b.vel.y + 2 * gravity * max(b.pos.y - y, 0)).squareRoot()) / gravity }
        var t = fall(to: aim.y)
        if let i = b.target, structures[i].route != nil, structures[i].alive {      // steer to where it will be
            let top = V3(0, structures[i].half.y, 0)
            // Roads climb and drop, so the time to fall depends on how high the target will be by then.
            for _ in 0..<2 { aim = place(i, at: now + t).pos + top; t = fall(to: aim.y) }
            b.aim = structures[i].pos + top
        }
        guard b.pos.y - aim.y > 1 else { return }
        var a = V3((aim.x - b.pos.x) / max(t, 0.15) - b.vel.x, 0, (aim.z - b.pos.z) / max(t, 0.15) - b.vel.z) * 2.5
        let l = length(a); if l > Game.bombSteer { a *= Game.bombSteer / l }
        b.vel += a * dt
    }

    private func stepBombs(_ dt: Float) {
        var live: [Bomb] = []
        for var b in bombs {
            if b.nuclear {
                flyNuke(&b, dt); b.age += dt
                if let t = b.trail, b.age > 0.45 {
                    let tail = Trail.Point(pos: b.pos - normalize(b.vel) * 5, born: time, strength: 1)
                    t.head = tail
                    if t.points.isEmpty { trails.append(t) }       // empty trails are cleared away, so it joins with its first point
                    if t.points.last.map({ distance($0.pos, tail.pos) > 22 }) ?? true { t.points.append(tail) }
                }
                if let k = b.track { log.extend(k, time, b.pos) }
                let over = b.aim.map { flatLength($0 - b.pos) < 60 } ?? false
                if over || collides(b.pos) { if let k = b.track { log.finish(k, time, b.pos) }; b.trail?.head = nil; nuke(b.pos) } else { live.append(b) }
                continue
            }
            guide(&b, dt, at: time)
            Game.bombStep(&b.pos, &b.vel, dt)
            b.age += dt
            if let k = b.track { log.extend(k, time, b.pos) }
            if collides(b.pos) { if let k = b.track { log.finish(k, time, b.pos) }; detonate(V3(b.pos.x, max(b.pos.y, terrain.surface(b.pos)), b.pos.z)) } else { live.append(b) }
        }
        bombs = live
    }

    /// The big one: a flash that burns whatever is near, then a shockwave that levels the ground as it passes.
    private func nuke(_ p: V3) {
        flash = 1; shake = 1
        log.note(time, "NUCLEAR DETONATION")
        log.blasts.append(FlightLog.Blast(t: time, pos: p, size: 900))
        shocks.append(Shock(pos: V3(p.x, terrain.surface(p), p.z), born: time, nuclear: true))
        if distance(p, jet.pos) < 1600 { damageJet(400, armour: false) }
    }
    func shockForTest(_ p: V3) { shocks.append(Shock(pos: p, born: time, nuclear: true)) }
    private func stepShocks() {
        for s in shocks where s.nuclear {
            let r = s.radius(time), reach = min(r, Game.safeRadius)
            // The front blows up every missile it sweeps over. One launched later, behind it, is not touched.
            let swept = missiles.filter { let d = distance($0.pos, s.pos); return time - s.born < s.life && !$0.done && d <= r && d > r - 60 }
            for m in swept {
                if m.guiding && jet.alive && outcome == nil { say("MISSILE DESTROYED BY THE BLAST", 1.6) }
                m.done = true; m.trail.head = nil; explode(m.pos, 14, sound: 0.5)
                if let k = m.track { log.finish(k, time, m.pos) }
            }
            if !swept.isEmpty { missiles.removeAll { $0.done } }
            for i in structures.indices where structures[i].alive && flatLength(structures[i].pos - s.pos) < reach && flatLength(structures[i].pos - Airbase.center) > 3000 {
                structures[i].hp = 0; log.structureLost[i] = time
                if structures[i].primary {
                    log.note(time, "TARGET DESTROYED"); events.append(.targetDown); say("TARGET DESTROYED", 4)
                }
            }
            for (i, x) in sams.enumerated() where x.alive && flatLength(x.pos - s.pos) < reach {
                x.state = .dead; samsKilled += 1; log.siteLost[i] = time
                explode(x.pos + V3(0, 4, 0), 40, sound: 0.7)
            }
            for (i, g) in guns.enumerated() where !g.dead && flatLength(g.pos - s.pos) < reach { g.dead = true; gunsKilled += 1; log.gunLost[i] = time }
            let d = distance(s.pos, jet.pos)
            if !s.reachedJet && r >= d {
                s.reachedJet = true
                // So big that it stays sharp from much further away than a bomb does.
                events.append(.explosion(clamp(3.4 - d / 6000, 1, 2.8), pitch: 0.34 * Acoustics.doppler(source: s.pos, V3(), listener: jet.pos, jet.vel), far: d / 4))
                shake = max(shake, clamp(1.6 - d / 9000, 0.4, 1))
                // The wave throws the jet off its course: hard up close, a shove further out.
                let shove = lerp(0.5, 0.17, clamp((d - 2500) / 7000, 0, 1)) * clamp((16000 - d) / 5000, 0, 1), side: Float = rng.f() < 0.5 ? -1 : 1
                if !jet.onGround { jet.jolt = V3(shove * (agl < 600 ? 0.45 : rng.f(-0.4, 0.5)), shove * side * rng.f(0.85, 1.15), shove * side * rng.f(1.2, 1.8)) }
                if d < Game.safeRadius {
                    s.hit = true
                    damageJet(d < 2400 ? 300 : lerp(95, 8, (d - 2000) / (Game.safeRadius - 2000)), armour: false)
                } else if jet.alive { say("CLEAR OF THE BLAST", 2) }
            }
        }
        shocks.removeAll { !$0.nuclear && time - $0.born > $0.life }
    }

    private func detonate(_ p: V3) {
        explode(p, 52, sound: 1)
        shocks.append(Shock(pos: V3(p.x, terrain.surface(p.x, p.z), p.z), born: time, nuclear: false))
        for i in structures.indices where structures[i].alive && structures[i].kind != .plant {
            let s = structures[i]
            // Distance from the blast to the building's walls.
            let d = simd_max(simd_abs(s.local(p)) - s.half, V3())
            let r = flatLength(d)
            if r < Game.bombBlast { structures[i].hp -= r < 32 ? 100 : lerp(85, 25, (r - 32) / (Game.bombBlast - 32)) }
            if !structures[i].alive {
                log.structureLost[i] = time
                if s.primary { log.note(time, "TARGET DESTROYED") }
                explode(s.pos + V3(0, s.half.y, 0), 60, sound: 1)
                if s.primary {
                    events.append(.targetDown)
                    say("TARGET DESTROYED", 4)
                }
            } else if r < Game.bombBlast && s.primary { say("TARGET DAMAGED", 2) }
        }
        for s in sams where s.alive && flatLength(p - s.pos) < 120 {
            s.state = .dead; samsKilled += 1
            if let i = sams.firstIndex(where: { $0 === s }) { log.siteLost[i] = time }
            log.note(time, "SAM SITE DESTROYED")
            explode(s.pos + V3(0, 4, 0), 40, sound: 1)
            say("SAM SITE DESTROYED", 3)
        }
        for (i, g) in guns.enumerated() where !g.dead {
            guard distance(p, g.pos) < 110 || g.mount.map({ !structures[$0].alive }) == true else { continue }
            g.dead = true; gunsKilled += 1; log.gunLost[i] = time
            if g.mount == nil { explode(g.pos + V3(0, 2, 0), 22, sound: 0.8); say("CIWS DESTROYED", 2) }
        }
        let d = distance(p, jet.pos)
        if d < 170 { damageJet(lerp(90, 12, d / 170)) }
        shake = max(shake, clamp(1 - d / 1500, 0, 0.7))
    }

    // MARK: Damage and collision

    func collides(_ p: V3) -> Bool {
        if p.y <= terrain.surface(p) { return true }
        return structures.contains {
            guard $0.alive, p.y < $0.pos.y + $0.half.y * 2, abs(p.x - $0.pos.x) < 100, abs(p.z - $0.pos.z) < 100 else { return false }
            let d = $0.local(p)
            return abs(d.x) < $0.half.x && abs(d.z) < $0.half.z
        }
    }

    func damageJet(_ d: Float, armour: Bool = true) {
        guard jet.alive else { return }
        let d = d * difficulty.damage * (armour ? jet.kind.frailty : 1)
        damageTaken += min(d, jet.hp)
        log.note(time, "HIT")
        jet.hp -= d; shake = 1; hitFlash = 1
        events.append(.hit)
        if jet.hp <= 0 { killJet(.shotDown) } else { say("HIT - DAMAGE \(Int(100 - jet.hp))%" + (jet.hp < 60 && !survival ? " - BASE CAN REPAIR" : ""), 3) }
    }

    private func killJet(_ why: Outcome) {
        jet.alive = false; jet.hp = 0; shake = 1; hitFlash = 1
        explode(jet.pos, 26, sound: 1)
        for _ in 0..<16 {
            particles.append(Particle(pos: jet.pos, vel: jet.vel * 0.3 + V3(rng.f(-50, 50), rng.f(5, 60), rng.f(-50, 50)),
                                      life: 2.5, maxLife: 2.5, size: 1.6, grow: 0, color: [1, 0.7, 0.3, 1], look: .spark))
        }
        if outcome == nil { outcome = why }
        log.note(time, why == .shotDown ? "SHOT DOWN" : "CRASHED")
        events.append(.crash)
    }

    private func checkMission(_ dt: Float) {
        if survival { stepSurvival(dt); return }
        let away = flatLength(jet.pos - targetCenter), fromBase = flatLength(jet.pos - Airbase.center)
        if outcome == .success || (outcome == .escaped && jet.alive) { endTimer += dt; return }
        guard outcome == nil, jet.alive else { return }
        checkArrivals()
        guard outcome == nil else { return }
        if egress && !revealed, let k = stronghold {     // change of plan
            revealed = true; updatedAt = time; updateBearing = jet.pos - structures[k].pos
            structures[k].primary = true
            bombsSpared = bombsLeft; bombsLeft = 1; toldEmpty = false
            for s in sams where s.shield && s.alive { s.awake = true }
            log.note(time, "MISSION UPDATE")
            messageTime = 0
        }
        if egress && !exitCalled {
            exitCalled = true; chooseExit()
            for s in sams where s.ambush && s.alive { s.awake = true }
            log.note(time, "EGRESS")
            say(String(format: "TARGETS DOWN - EGRESS HEADING %03d", exitDegrees), 5)
        }
        if egress && throughExit {
            outcome = .success
            events.append(.won)
            say("MISSION COMPLETE", 4)
            log.note(time, "MISSION COMPLETE")
        } else if !egress && bombsLeft == 0 && bombs.isEmpty && !toldEmpty && !shocks.contains(where: { $0.nuclear && time - $0.born < 12 }) {
            toldEmpty = true
            say("OUT OF BOMBS - LAND AT BASE TO REARM", 5)
        } else if away > 23000 && fromBase > 12000 { outcome = .leftArea; endGame() }
        else if away > 18000 && fromBase > 9000 && messageTime <= 0 { say("LEAVING MISSION AREA - TURN BACK", 1.5) }
    }
    /// Once the nuclear target is gone: the way out that is furthest from both the side the jet came from and the
    /// way it is running now, so that turning round to flee the blast does not also end the mission.
    private func chooseExit() {
        guard let k = stronghold, exits.count > 1 else { return }
        let p = structures[k].pos
        func angle(_ a: V3, _ b: V3) -> Float { acosf(clamp(dot(normalize(V3(a.x, 0, a.z)), normalize(V3(b.x, 0, b.z))), -1, 1)) }
        func worth(_ h: Float) -> Float {
            egressHeading = h
            let runs = [updateBearing, jet.pos - p].compactMap { $0 }.filter { flatLength($0) > 1 }
            return (runs.flatMap { [angle($0, egressDir), angle($0, exitPoint - p)] } + [angle(jet.pos - p, exitPoint - jet.pos), flatLength(exitPoint - jet.pos) / 7000]).min() ?? 0
        }
        let best = exits.max { worth($0.heading) < worth($1.heading) }!
        egressHeading = best.heading
        // The blast is about to flatten part of the way out, so sites there stand elsewhere along it instead, on the
        // nearest cleared ground beyond the blast. They take the places of the ones waiting along the other ways.
        let from = SIMD2<Float>(jet.pos.x, jet.pos.z), to = SIMD2<Float>(exitPoint.x, exitPoint.z), way = to - from
        func off(_ q: SIMD2<Float>) -> Float { simd_distance(q, from + way * clamp(simd_dot(q - from, way) / max(simd_dot(way, way), 1), 0, 1)) }
        func safe(_ q: SIMD2<Float>) -> Bool { simd_distance(q, SIMD2<Float>(p.x, p.z)) > Game.safeRadius + 100 }
        var places = best.sites.filter(safe)
        for q in exits.flatMap(\.sites).filter({ safe($0) && off($0) < 6000 }).sorted(by: { off($0) < off($1) }) where places.count < best.sites.count {
            if places.allSatisfy({ simd_distance($0, q) > 1200 }) { places.append(q) }
        }
        places += best.sites.filter { !safe($0) }.prefix(best.sites.count - places.count)
        let waiting = sams.indices.filter { sams[$0].ambush && !sams[$0].shield }
        for (i, q) in zip(waiting, places) where sams[i].alive {
            let site = SAMSite(pos: V3(q.x, terrain.surface(q.x, q.y), q.y), yaw: Float(i), lockTime: sams[i].lockTime, ambush: true)
            site.cooldown = sams[i].cooldown; sams[i] = site
        }
    }
    var exitDegrees: Int { (Int((egressHeading * 180 / .pi).rounded()) + 360) % 360 }
    private func endGame() { endTimer = 2 }
    var finished: Bool {
        guard let o = outcome else { return false }
        return o == .leftArea || endTimer > (killer == nil ? 3 : 1.6)       // the kill cam follows soon after
    }

    var score: Int {
        if survival { return Survival.score(time: survived, dodged: evaded, difficulty) }
        var s = (structures.filter { $0.primary && !$0.alive }.count) * 1000 + evaded * 150 + samsKilled * 400 + gunsKilled * 200
        if outcome == .success { s += 1000 + min(8, bombsLeft + bombsSpared) * 100 + Int(jet.hp) * 5 + max(0, Int(parTime - time)) * 5 }
        return Int(Float(s) * difficulty.scoreFactor)
    }

    /// Seconds until the flight path meets the ground, if within `horizon`.
    func groundWarning(_ horizon: Float = 4) -> Bool {
        guard jet.alive, !jet.onGround else { return false }
        // A sensible descent onto the runway is not a ground threat; speed advice is shown separately.
        if jet.gear > 0.5 && jet.vel.y > -20 && abs(jet.bankAngle) < 0.3 && (0...5).contains(where: { Airbase.contains(jet.pos + jet.vel * Float($0)) }) { return false }
        var t: Float = 0.25
        while t < horizon {
            let p = jet.pos + jet.vel * t
            if p.y < terrain.surface(p) + 8 { return true }
            t += 0.25
        }
        return false
    }

    // MARK: Effects

    func puff(_ p: V3, _ v: V3, _ life: Float, _ size: Float, _ grow: Float, _ c: SIMD4<Float>) {
        guard particles.count < 1600 else { return }
        particles.append(Particle(pos: p, vel: v, life: life, maxLife: life, size: size, grow: grow, color: c, look: .smoke))
    }
    private func smokeColumn(_ p: V3, _ s: Float) {
        puff(p, V3(rng.f(1, 7), rng.f(18, 28), rng.f(-3, 3)), 7, s, s * 0.7, [0.13, 0.12, 0.12, 0.75])
        particles.append(Particle(pos: p + V3(rng.f(-s, s), 0, rng.f(-s, s)), vel: V3(0, 14, 0), life: 0.7, maxLife: 0.7,
                                  size: s, grow: -s * 0.6, color: [1, 0.55, 0.2, 1], look: .fire))
    }
    func explode(_ p: V3, _ s: Float, sound: Float) {
        log.blasts.append(FlightLog.Blast(t: time, pos: p, size: s))
        burst(p, s)
        waves.append(SoundWave(pos: p, born: time, loud: sound, reach: 8000))
    }
    /// The fire, smoke and sparks of an explosion, and nothing else.
    func burst(_ p: V3, _ s: Float) {
        for _ in 0..<12 {
            let v = V3(rng.f(-1, 1), rng.f(-0.2, 1.2), rng.f(-1, 1)) * s
            let l = rng.f(0.5, 1.1)
            particles.append(Particle(pos: p + v * 0.15, vel: v, life: l, maxLife: l, size: s * 0.6, grow: s * 0.7,
                                      color: [1, rng.f(0.5, 0.85), 0.25, 1], look: .fire))
        }
        for _ in 0..<8 {
            puff(p, V3(rng.f(-0.6, 0.6), rng.f(0.1, 0.9), rng.f(-0.6, 0.6)) * s, rng.f(2, 4), s * 0.5, s * 0.35, [0.2, 0.18, 0.17, 0.8])
        }
        for _ in 0..<10 {
            particles.append(Particle(pos: p, vel: V3(rng.f(-1, 1), rng.f(0.4, 2), rng.f(-1, 1)) * s * 1.6, life: 1.6, maxLife: 1.6,
                                      size: max(0.8, s * 0.05), grow: 0, color: [1, 0.8, 0.4, 1], look: .spark))
        }
    }
    /// Sound catches up with the jet at the speed of sound, so far-off blasts are seen first and heard later.
    private func stepSound() {
        if stage.sky == .storm, let s = Game.strike(time), bolt?.id != s.id {
            var k = RNG(s.id * 977 + 3); for _ in 0..<4 { _ = k.next() }
            let a = jet.heading + k.f(-1, 1), d = k.f(1500, 6500)
            let top = V3(jet.pos.x + sinf(a) * d, max(2600, jet.pos.y + 900), jet.pos.z - cosf(a) * d)
            bolt = (s.id, top)
            waves.append(SoundWave(pos: V3(top.x, min(top.y, jet.pos.y), top.z), born: time, loud: 1, reach: 10000, thunder: true))
        }
        waves.removeAll { w in
            let d = distance(w.pos, jet.pos), front = (time - w.born) * Acoustics.speed
            if front >= d {
                let v = w.loud * Acoustics.loudness(d, half: w.thunder ? 4000 : 2000, reach: w.reach), pitch = Acoustics.doppler(source: w.pos, V3(), listener: jet.pos, jet.vel)
                if v > 0.01 { events.append(w.thunder ? .thunder(v, pitch: pitch, far: d) : .explosion(v, pitch: pitch, far: d)) }
                return true
            }
            return front > w.reach
        }
    }
    func stepParticles(_ dt: Float) {
        for i in particles.indices {
            particles[i].life -= dt
            particles[i].pos += particles[i].vel * dt
            particles[i].size = max(0.1, particles[i].size + particles[i].grow * dt)
            if particles[i].look == .spark { particles[i].vel.y -= gravity * 2 * dt } else { particles[i].vel *= 1 - min(1, dt * 0.9) }
        }
        particles.removeAll { $0.life <= 0 }
    }
}
