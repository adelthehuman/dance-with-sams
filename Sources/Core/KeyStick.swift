/// Turns on/off keys into a smooth stick. Holding a key runs from neutral to full deflection over a moment,
/// so quick taps give small, controlled movements; letting go springs back faster.
struct KeyStick {
    static let press: Float = 0.32, release: Float = 0.14      // seconds between neutral and full
    private(set) var x: Float = 0, y: Float = 0
    mutating func step(_ dt: Float, x wx: Float, y wy: Float) { x = KeyStick.move(x, wx, dt); y = KeyStick.move(y, wy, dt) }
    mutating func centre() { x = 0; y = 0 }
    private static func move(_ v: Float, _ want: Float, _ dt: Float) -> Float {
        // Springing back, whether to neutral or on the way to the other side, is quick.
        let back = want == 0 || v * want < 0
        if back {
            let n = max(0, abs(v) - dt / release)
            return v < 0 ? -n : n
        }
        return v < want ? min(want, v + dt / press) : max(want, v - dt / press)
    }
}
