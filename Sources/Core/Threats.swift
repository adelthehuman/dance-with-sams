import simd

/// Radar battery. It must keep the jet illuminated until its missile is close enough to home in by itself.
final class SAMSite {
    enum State { case search, track, guide, dead }
    static let detectRange: Float = 10000
    static let launchRange: Float = 8200
    static let minRange: Float = 900

    let pos: V3
    var state = State.search
    var radarYaw: Float
    var elevation: Float = 0.6
    var seen: Float = 0          // seconds of continuous radar contact
    var lost: Float = 9          // seconds since last contact
    var notch: Float = 0
    var los = false
    private(set) var inReach = false      // could be seen and shot at, were it an ordinary jet
    var losTimer: Float
    var rounds = 3
    var spares = 0               // full reloads left; a battery can be run dry
    var cooldown: Float = 0
    var reload: Float = 0
    let lockTime: Float
    /// Guards the way out: radar off and unseen until the last target is destroyed.
    let ambush: Bool
    /// One of the ring around the hidden target of the last missions.
    let shield: Bool
    var awake: Bool

    var alive: Bool { state != .dead }
    var antenna: V3 { pos + V3(0, 9, 0) }
    /// A short dropout is bridged by the tracker; a longer one leaves missiles without guidance.
    var illuminating: Bool { alive && seen > 0 && lost < 1.0 }

    init(pos: V3, yaw: Float, lockTime: Float, ambush: Bool = false, shield: Bool = false) {
        self.ambush = ambush; self.shield = shield; awake = !ambush
        self.pos = pos; radarYaw = yaw; self.lockTime = lockTime; losTimer = abs(yaw) * 0.03
    }

    /// Returns true when the battery wants to launch.
    func step(_ dt: Float, _ jet: Aircraft, _ terrain: Terrain) -> Bool {
        guard alive, awake else { return false }
        cooldown -= dt
        if rounds == 0 && spares > 0 { reload -= dt; if reload <= 0 { rounds = 3; spares -= 1 } }
        let rel = jet.pos - antenna, range = length(rel), dir = rel / max(range, 1)
        losTimer -= dt
        if losTimer <= 0 { losTimer = 0.1; los = range < SAMSite.detectRange * 1.1 && terrain.lineOfSight(antenna, jet.pos) }

        // Ground clutter: low jets are seen later, and a low jet flying side-on hides in the Doppler notch.
        let agl = jet.pos.y - terrain.surface(jet.pos)
        let normal = SAMSite.detectRange * lerp(0.5, 1, sstep(40, 250, agl))
        // A stealthy jet is only seen up close. Once a missile is on its way the radar stays on it.
        let detect = normal * (state == .guide ? 1 : jet.signature), hidden = range > normal * jet.stealth
        if abs(dot(jet.vel, dir)) < 32 && dir.y < 0.1 { notch += dt } else { notch = 0 }

        inReach = jet.alive && los && range < normal && notch < 0.8 && range > SAMSite.minRange && range < SAMSite.launchRange
        if jet.alive && los && range < detect && notch < 0.8 { seen += dt; lost = 0 }
        else { lost += dt; if lost > 1.0 { seen = 0 } }

        if seen > 0.8 {
            if state == .search { state = .track }
            let want = atan2f(rel.x, -rel.z)
            var d = want - radarYaw
            d = atan2f(sinf(d), cosf(d))
            radarYaw += clamp(d, -2.5 * dt, 2.5 * dt)
            elevation += (clamp(asinf(dir.y), 0.3, 1.2) - elevation) * dt * 2
        } else { state = .search; radarYaw += dt * 1.6 }

        // Seen only through the open bomb bay: `Game.stepBay` decides that by chance.
        return state != .search && seen > lockTime && lost == 0 && !hidden && cooldown <= 0 && rounds > 0
            && range > SAMSite.minRange && range < SAMSite.launchRange
    }
}

extension SAMSite {
    /// A shot from the hip: the radar is on the jet from this moment.
    func snap() { seen = max(seen, 1); lost = 0; state = .track }
}

/// A cloud of chaff: it stops almost dead in the air and hangs there for a few seconds.
final class Decoy {
    var pos: V3, vel: V3, age: Float = 0
    init(pos: V3, vel: V3) { self.pos = pos; self.vel = vel }
    func step(_ dt: Float) { age += dt; vel *= 1 - min(1, dt * 2.5); vel.y -= 2 * dt; pos += vel * dt }
}

/// Smoke line left behind by a missile. It outlives the missile and fades with age.
final class Trail {
    static let life: Float = 14
    struct Point { var pos: V3; var born: Float; var strength: Float }
    var points: [Point] = []
    var head: Point?             // follows the missile between stored points
}

/// Proportional-navigation missile: it steers to null line-of-sight rotation, so it flies to where
/// the jet is going to be. Motor burns out, then it coasts and can pull less and less G.
final class Missile {
    static let boostTime: Float = 3.6
    static let boostAccel: Float = 290
    static let maxG: Float = 60
    /// Fins only push as hard as the air they bite: turning ability grows with speed squared and fades with height.
    static let grip: Float = 0.55e-3, turnDrag: Float = 380
    static let navConstant: Float = 2.6      // calm enough not to chase every twist of a corkscrew
    static let finLag: Float = 0.12
    static let fuzeRadius: Float = 12
    /// Inside this distance (1.5 nautical miles) its own radar takes over, and hiding from the site no longer helps.
    static let homingRange: Float = 2780

    var pos: V3
    var vel: V3
    var age: Float = 0
    var guiding = true
    private(set) var homing = false
    var lostFor: Float = 0
    var done = false
    var passed = false
    var hit = false
    var decoy: Decoy?            // chaff cloud the seeker is following instead of the jet
    var distracted: Float = 0    // seconds until it sees through chaff released too early
    var fooled: Bool { decoy != nil && distracted <= 0 }
    let trail = Trail()
    var path: [FlightFrame] = []            // for the kill cam: finer than the replay track
    var fired = (yaw: Float(0), elevation: Float(0), rounds: 0)       // how its launcher stood
    var track: FlightLog.Track?
    unowned let site: SAMSite
    private var accel = V3()

    var speed: Float { length(vel) }
    /// Most the missile can pull right now, m/s2: ferocious at burnout, sluggish once it has coasted down.
    var turnLimit: Float { min(Missile.maxG * gravity, Missile.grip * speed * speed * expf(-max(0, pos.y) / 9000)) }
    var burning: Bool { age < Missile.boostTime }

    /// Independent copy, so a test pilot can try manoeuvres against it without touching the real one.
    func copy() -> Missile {
        let m = Missile(site: site, aim: pos + vel)
        m.pos = pos; m.vel = vel; m.age = age; m.guiding = guiding; m.homing = homing; m.lostFor = lostFor; m.passed = passed; m.accel = accel; m.decoy = decoy; m.distracted = distracted
        return m
    }
    init(site: SAMSite, aim: V3) {
        self.site = site
        pos = site.pos + V3(0, 7, 0)
        var d = normalize(aim - pos)
        d.y = max(d.y, 0.32)
        vel = normalize(d) * 45
    }

    /// Solve |target + v t - origin| = missileSpeed * t for the lead point.
    static func intercept(from o: V3, target p: V3, vel v: V3, speed s: Float) -> V3 {
        let r = p - o
        let a = dot(v, v) - s * s, b = 2 * dot(r, v), c = dot(r, r)
        let disc = b * b - 4 * a * c
        guard disc > 0, abs(a) > 1 else { return p }
        let q = disc.squareRoot()
        let ts = [(-b - q) / (2 * a), (-b + q) / (2 * a)].filter { $0 > 0 }
        return p + v * min(ts.min() ?? 0, 20)
    }

    /// Advances the missile. Returns the closest distance to the jet during this step.
    func step(_ dt: Float, _ jet: Aircraft) -> Float {
        age += dt
        let v = max(speed, 1), dir = vel / v
        if distracted > 0 { distracted -= dt; if distracted <= 0 { decoy = nil } }
        let goal = decoy?.pos ?? jet.pos, goalVel = decoy?.vel ?? jet.vel
        let r = goal - pos, range = max(length(r), 0.1), rv = goalVel - vel
        let closing = -dot(r, rv) / range

        if guiding {
            if distance(jet.pos, pos) < Missile.homingRange && dot(r / range, dir) > 0.42 && (site.illuminating || homing) { homing = true }
            if !(homing || site.illuminating) || (age > 1.2 && dot(r / range, dir) < 0.42) { guiding = false }
        }
        if !guiding { lostFor += dt }

        var cmd = V3()
        if guiding && age > 0.35 {
            let omega = cross(r, rv) / (range * range)
            cmd = cross(omega, r / range) * (Missile.navConstant * max(closing, 150))
            cmd.y += gravity
            cmd -= dir * dot(cmd, dir)
            let limit = turnLimit
            let l = length(cmd)
            if l > limit { cmd *= limit / l }
        }
        accel += (cmd - accel) * min(1, dt / Missile.finLag)    // airframe and autopilot lag

        let lat2 = length_squared(accel)
        var axial = -4e-5 * v * v - Missile.turnDrag * lat2 / max(v * v, 1e4)
        if burning { axial += Missile.boostAccel }
        vel += (accel + dir * axial + V3(0, -gravity, 0)) * dt
        pos += vel * dt

        // Closest approach within the step, so fast passes cannot tunnel through the fuze.
        let q = jet.pos - pos + (vel - jet.vel) * dt, qv = jet.vel - vel
        let t = clamp(-dot(q, qv) / max(length_squared(qv), 1), 0, dt)
        return length(q + qv * t)
    }
}
