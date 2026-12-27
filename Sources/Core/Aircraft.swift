import simd

struct FlightInput {
    var roll: Float = 0      // +1 = roll right
    var pitch: Float = 0     // +1 = pull, nose up
    var throttle: Float = 0.7
    var rudder: Float = 0    // +1 = nose right
}

/// Load-factor-command flight model: the stick asks for G, and airspeed limits what the wing can give.
struct Aircraft {
    static let abThreshold: Float = 0.8
    /// Bottom slice of the power slider: engine at idle, speedbrake out.
    static let brakeZone: Float = 0.12
    /// Slowest speed that still gives full G, so also where the jet turns fastest (310 kt).
    static let cornerSpeed: Float = 160
    var kind = Airframe.striker { didSet { stealth = kind.signature; signature = stealth } }
    var stealth: Float = 1       // the same with the bomb bay shut
    var signature: Float = 1     // share of the normal range at which radars see it
    var pos = V3(0, 1000, 0)
    var vel = V3(0, 0, -280)
    var rot = Quat(ix: 0, iy: 0, iz: 0, r: 1)
    var engine: Float = 0.7
    var rollRate: Float = 0
    var g: Float = 1
    var hp: Float = 100
    var alive = true
    var stalled = false
    var stall: Float = 0         // 0 clean, 1 fully stalled; buffet in between
    var gear: Float = 0          // 0 up, 1 down
    var flaps: Float = 0         // follow the gear, and stay out while still slow after take-off
    var onGround = false
    /// Far beyond a real airframe, on purpose: the nose has to follow the thumb. `shownG` puts it on a familiar scale.
    static let maxG: Float = 22
    var shownG: Float { g > 1 ? 1 + (g - 1) * 8 / (Aircraft.maxG - 1) : g }
    var climbOut: Float = 0      // seconds left of take-off protection: no stall, no settling back
    /// Fraction of a full tank left. `tank` is how many seconds a full one lasts at cruise power.
    var fuel: Float = 1
    static let tank: Float = 1000
    mutating func burn(_ dt: Float) {
        let rate = engine <= Aircraft.abThreshold ? 0.3 + engine : 1.1 + (engine - Aircraft.abThreshold) / (1 - Aircraft.abThreshold) * 1.4
        fuel = max(0, fuel - rate * dt / Aircraft.tank)
    }
    var brake: Float = 0         // speedbrake, 0 stowed to 1 fully open
    /// Wing sweep, 0 spread wide to 1 fully back. Moves by itself with speed.
    var sweep: Float = 0
    static func sweepFor(_ v: Float) -> Float { sstep(165, 310, v) }
    var beta: Float = 0          // sideslip from the rudder
    /// Turn still to come from being thrown about by a blast: pitch, yaw and roll in radians.
    var jolt = V3()
    private var stallClock: Float = 0

    var fwd: V3 { rot.act(V3(0, 0, -1)) }
    var up: V3 { rot.act(V3(0, 1, 0)) }
    var right: V3 { rot.act(V3(1, 0, 0)) }
    var speed: Float { length(vel) }
    var afterburner: Bool { engine > Aircraft.abThreshold + 0.02 }
    var heading: Float { let f = fwd; return atan2f(f.x, -f.z) }
    var pitchAngle: Float { asinf(clamp(fwd.y, -1, 1)) }
    var bankAngle: Float { atan2f(-right.y, up.y) }

    var thrust: Float {
        if fuel <= 0 { return 0 }
        return (engine <= Aircraft.abThreshold
            ? 0.4 + max(0, engine - Aircraft.brakeZone) / (Aircraft.abThreshold - Aircraft.brakeZone) * 8.6
            : 9 + (engine - Aircraft.abThreshold) / (1 - Aircraft.abThreshold) * 6)
    }

    /// Rolling on the runway: rudder or stick steers, the brake zone of the power slider brakes.
    mutating func roll(_ dt: Float, _ i: FlightInput) {
        engine += (clamp(i.throttle, 0, 1) - engine) * dt / 0.7
        brake += ((i.throttle < Aircraft.brakeZone ? 1 : 0) - brake) * min(1, dt / 0.25)
        var v = flatLength(vel)
        v = max(0, v + (thrust - 0.7 - 2e-4 * v * v - brake * 12 - (i.throttle < 0.25 ? 2 : 0)) * dt)
        let steer = clamp(i.rudder + i.roll, -1, 1)
        let yaw = heading + steer * 0.6 * clamp(v / 6, 0, 1) * clamp(30 / max(v, 1), 0.12, 1) * dt
        let nose = v > 55 ? clamp(i.pitch, 0, 1) * 0.18 : 0
        let pitch = pitchAngle + (nose - pitchAngle) * min(1, dt * 3)
        rot = (Quat(angle: -yaw, axis: V3(0, 1, 0)) * Quat(angle: pitch, axis: V3(1, 0, 0))).normalized
        vel = V3(sinf(yaw), 0, -cosf(yaw)) * v
        pos += vel * dt
        sweep = max(0, sweep - 0.8 * dt)
        g = 1; rollRate = 0; beta = 0; stall = 0; stalled = false
    }

    mutating func step(_ dt: Float, _ i: FlightInput) {
        let v = max(speed, 30), f = fwd, u = up, r = right
        engine += (clamp(i.throttle, 0, 1) - engine) * dt / 0.7

        // Too slow, or slow and still hauling on the stick: the wing lets go.
        // Flaps lower both limits for landing and take-off.
        let flaps = self.flaps > 0.5
        let over = climbOut <= 0 && (v < (flaps ? 62 : 88) || (v < (flaps ? 72 : 115) && i.pitch > 0.7))
        stall = clamp(stall + (over ? dt / 0.6 : (v > (flaps ? 70 : 100) ? -dt / 0.8 : 0)), 0, 1)
        if stall >= 1 { stalled = true } else if stall <= 0 { stalled = false }
        stallClock = stalled ? stallClock + dt : 0

        brake += ((i.throttle < Aircraft.brakeZone ? 1 : 0) - brake) * min(1, dt / 0.25)

        let wantSweep = self.flaps > 0.1 || !kind.swings ? 0 : Aircraft.sweepFor(v)
        sweep += clamp(wantSweep - sweep, -0.8 * dt, 0.8 * dt)

        let rollAuthority = clamp(v / 180, 0.35, 1) * (stalled ? 0.4 : 1)
        let rock = stalled ? sinf(stallClock * 4.5) * 0.9 : 0
        rollRate += (clamp(i.roll, -1, 1) * (3.7 - 1.1 * gear) * kind.roll * rollAuthority + rock - rollRate) * min(1, dt / 0.1)

        // Neutral stick trims for level flight up to 60 degrees of bank, like a fly-by-wire jet.
        let cosPitch = max(0.05, (1 - f.y * f.y).squareRoot())
        let cb = clamp(u.y / cosPitch, -1, 1)
        let trim = cosPitch * (cb > 0.5 ? 1 / cb : (cb > 0 ? lerp(1, 2, cb * 2) : lerp(1, -1, -cb)))
        // Wheels and flaps out: more lift at low speed, but a heavier, draggier, less agile jet.
        let corner = lerp(Aircraft.cornerSpeed, 135, self.flaps)
        let nMax = kind.maxG * min(1, (v / corner) * (v / corner)) * (stalled ? 0.3 : 1) * (1 - 0.5 * gear)
        let p = clamp(i.pitch, -1, 1)
        let want = clamp(p >= 0 ? lerp(trim, kind.maxG, p) : lerp(trim, -7, -p), -min(7, nMax), nMax)
        g += (want - g) * min(1, dt / 0.11)

        let pitchRate = (g * gravity - gravity * u.y) / v
        let slip = clamp(i.rudder, -1, 1) * 0.11
        let dBeta = (slip - beta) * min(1, dt / 0.25)
        beta += dBeta
        let yawRate = -gravity * r.y / v + dBeta / dt + beta / 0.1 * 2.5 * gravity / v
        var dq = Quat(angle: rollRate * dt, axis: f) * Quat(angle: pitchRate * dt, axis: r) * Quat(angle: -yawRate * dt, axis: u)
        if stalled && f.y > -0.6 {
            let axis = cross(f, V3(0, -1, 0)), l = length(axis)
            if l > 0.05 { dq = Quat(angle: 0.8 * dt, axis: axis / l) * dq }
        }
        if length_squared(jolt) > 1e-6 {
            let now = jolt * min(1, dt / 0.22); jolt -= now
            dq = Quat(angle: now.x, axis: r) * Quat(angle: -now.y, axis: u) * Quat(angle: now.z, axis: f) * dq
        }
        rot = (dq * rot).normalized

        // Drag grows with G squared, so hard turns cost energy.
        let drag = 7.9e-5 * kind.drag * v * v + 1750 * kind.turnDrag * g * g / (v * v) + abs(beta) * 25 + brake * (3 + 2.2e-4 * v * v) + gear * (1.8 + 7e-5 * v * v)
        let thin = clamp(1 - (pos.y - 7000) / 6000, 0, 1)
        let aoa = clamp(0.03 * (g - 1) * (200 / v) * (200 / v), -0.1, 0.3)   // zero at 1 G, so level means level
        let wantDir = normalize(fwd * cosf(aoa) - up * sinf(aoa) - right * sinf(beta))
        let dir = normalize(simd_mix(vel / max(speed, 1), wantDir, V3(repeating: 1 - expf(-dt * 8))))
        let nv = max(30, v + (thrust * thin - drag - gravity * dir.y) * dt)
        vel = dir * nv
        pos += vel * dt
    }
}
