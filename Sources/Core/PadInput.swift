import Foundation

/// Turns a stick, d-pad or arrow keys into single menu steps: one at once, then repeating while held.
struct MenuPad {
    static let press: Float = 0.55, release: Float = 0.35, delay: Float = 0.42, every: Float = 0.16
    private var x = 0, y = 0, clock: Float = 0, waiting = false
    /// Whatever is held now does nothing until it has been let go, so flying input never leaks into a menu.
    mutating func reset() { x = 0; y = 0; waiting = true }
    /// `x` right, `y` down. Returns the step to take this frame.
    mutating func step(_ dt: Float, x ix: Float, y iy: Float) -> (x: Int, y: Int) {
        if waiting { if max(abs(ix), abs(iy)) < MenuPad.release { waiting = false }; return (0, 0) }
        // Keep the direction already held until it is let go, so a sloppy diagonal does not jump about.
        if ix * Float(x) + iy * Float(y) > MenuPad.release {
            clock -= dt
            guard clock <= 0 else { return (0, 0) }
            clock += MenuPad.every
            return (x, y)
        }
        x = 0; y = 0
        guard max(abs(ix), abs(iy)) > MenuPad.press else { return (0, 0) }
        if abs(ix) > abs(iy) { x = ix > 0 ? 1 : -1 } else { y = iy > 0 ? 1 : -1 }
        clock = MenuPad.delay
        return (x, y)
    }
}

/// Power on a controller: hold a trigger to speed up or slow down, let go and the slider eases back to idle.
enum PadPower {
    /// Flight idle, just enough thrust to stay above the stall in level flight.
    static let idle: Float = 0.22
    static let fall: Float = 0.2, rise: Float = 0.5      // slider lengths per second
    static func step(_ v: Float, trigger: Float, rate: Float, _ dt: Float) -> Float {
        if trigger != 0 { return clamp(v + trigger * rate * dt, 0, 1) }
        return v > idle ? max(idle, v - fall * dt) : min(idle, v + rise * dt)
    }
}
