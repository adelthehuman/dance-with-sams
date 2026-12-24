import GameController
import UIKit
import simd

/// What the player is flying with, and what its buttons are called on screen.
enum ControlStyle: Equatable {
    case touch, keyboard, xbox, playstation, nintendo
    var bomb: String { ["", "SPACE", "B", "\u{25CB}", "A"][index] }
    var chaff: String { ["", "SHIFT", "A", "\u{2715}", "B"][index] }
    var map: String { ["", "M", "X", "\u{25A1}", "Y"][index] }
    var camera: String { ["", "C", "Y", "\u{25B3}", "X"][index] }
    var rudder: (String, String) { [("", ""), ("LEFT", "RIGHT"), ("LB", "RB"), ("L1", "R1"), ("L", "R")][index] }
    var power: String { ["", "UP / DOWN", "LT / RT", "L2 / R2", "ZL / ZR"][index] }
    var steer: String { self == .keyboard ? "WASD" : "LEFT STICK" }
    var go: String { self == .keyboard ? "RETURN" : chaff }
    var back: String { self == .keyboard ? "ESC" : bomb }
    var pause: String { self == .keyboard ? "ESC" : "MENU" }
    private var index: Int { switch self { case .touch: return 0; case .keyboard: return 1; case .xbox: return 2; case .playstation: return 3; case .nintendo: return 4 } }
}

/// Game controllers and the keyboard, read once per frame.
final class ExternalInput {
    #if targetEnvironment(macCatalyst)
    static let home = ControlStyle.keyboard
    #else
    static let home = ControlStyle.touch
    #endif

    /// Buttons by where they sit on the controller, so every brand feels the same under the thumb.
    struct Buttons: Equatable {
        var bottom = false, right = false, left = false, top = false, menu = false, padLeft = false, padRight = false, padUp = false, padDown = false
    }
    struct Frame {
        var style = ControlStyle.touch
        var stick = SIMD2<Float>(), rudder: Float = 0, power: Float = 0      // stick: x right, y toward the player
        var pressed = Buttons()                                             // went down this frame
        var go = false, back = false
    }
    private(set) var style = ExternalInput.home
    private var keys = KeyStick()
    private var oldPad = Buttons(), oldKeys = Buttons(), oldGo = false

    private var tapped = Set<Int>()             // keys that went down since the last frame, even if already up again
    private weak var heard: GCKeyboardInput?
    func tap(_ code: Int) { tapped.insert(code) }

    func reset() { keys.centre() }
    /// A finger on the glass takes over from a controller.
    func touched() { if ExternalInput.home == .touch { style = .touch } }

    func read(_ dt: Float) -> Frame {
        var f = Frame()
        var pad = Buttons(), key = Buttons(), go = false
        var padStick = SIMD2<Float>(), padRudder: Float = 0, padPower: Float = 0, keyRudder: Float = 0, keyPower: Float = 0, keysUsed = false

        if let c = GCController.current ?? GCController.controllers().first, let g = c.extendedGamepad {
            let kind = ExternalInput.kind(c)
            let nintendo = kind == .nintendo        // Apple reports these by label, and Nintendo swaps A/B and X/Y
            pad.bottom = (nintendo ? g.buttonB : g.buttonA).isPressed
            pad.right = (nintendo ? g.buttonA : g.buttonB).isPressed
            pad.left = (nintendo ? g.buttonY : g.buttonX).isPressed
            pad.top = (nintendo ? g.buttonX : g.buttonY).isPressed
            pad.menu = g.buttonMenu.isPressed
            pad.padLeft = g.dpad.left.isPressed; pad.padRight = g.dpad.right.isPressed; pad.padUp = g.dpad.up.isPressed; pad.padDown = g.dpad.down.isPressed
            padStick = ExternalInput.deadZone(SIMD2(g.leftThumbstick.xAxis.value, -g.leftThumbstick.yAxis.value))
            padRudder = (g.rightShoulder.isPressed ? 1 : 0) - (g.leftShoulder.isPressed ? 1 : 0)
            padPower = g.rightTrigger.value - g.leftTrigger.value
            if abs(padPower) < 0.06 { padPower = 0 }
            if pad != oldPad || length(padStick) > 0.2 || padRudder != 0 || abs(padPower) > 0.1 { style = kind }
        } else if style != .keyboard && style != .touch { style = ExternalInput.home }      // it was switched off

        let k = GCKeyboard.coalesced?.keyboardInput
        if let k = k, k !== heard {
            heard = k
            k.keyChangedHandler = { [weak self] _, _, code, down in
                if down { DispatchQueue.main.async { self?.tap(code.rawValue) } }
            }
        }
        if k != nil || !tapped.isEmpty {
            func on(_ c: GCKeyCode...) -> Bool { c.contains { tapped.contains($0.rawValue) || k?.button(forKeyCode: $0)?.isPressed ?? false } }
            if !on(.leftGUI, .rightGUI) {           // leave Command shortcuts to the system
                let wx: Float = (on(.keyD) ? 1 : 0) - (on(.keyA) ? 1 : 0), wy: Float = (on(.keyS) ? 1 : 0) - (on(.keyW) ? 1 : 0)
                keys.step(dt, x: wx, y: wy)
                keyRudder = (on(.rightArrow) ? 1 : 0) - (on(.leftArrow) ? 1 : 0)
                keyPower = (on(.upArrow) ? 1 : 0) - (on(.downArrow) ? 1 : 0)
                key.right = on(.spacebar); key.bottom = on(.leftShift, .rightShift); key.left = on(.keyM); key.top = on(.keyC)
                key.menu = on(.escape, .keyP); key.padLeft = on(.leftArrow); key.padRight = on(.rightArrow); key.padUp = on(.upArrow); key.padDown = on(.downArrow)
                go = on(.returnOrEnter, .keypadEnter)
                keysUsed = wx != 0 || wy != 0 || keyRudder != 0 || keyPower != 0 || go || key != Buttons()
            } else { keys.centre() }
        } else { keys.centre() }
        tapped.removeAll()
        if keysUsed { style = .keyboard }

        f.style = style
        // Both can be in use at once, so neither silences the other.
        f.stick = simd_clamp(padStick + SIMD2(keys.x, keys.y), SIMD2(repeating: -1), SIMD2(repeating: 1))
        f.rudder = clamp(padRudder + keyRudder, -1, 1)
        f.power = clamp(padPower + keyPower, -1, 1)
        func edge(_ p: KeyPath<Buttons, Bool>) -> Bool { (pad[keyPath: p] && !oldPad[keyPath: p]) || (key[keyPath: p] && !oldKeys[keyPath: p]) }
        f.pressed = Buttons(bottom: edge(\.bottom), right: edge(\.right), left: edge(\.left), top: edge(\.top), menu: edge(\.menu), padLeft: edge(\.padLeft), padRight: edge(\.padRight), padUp: edge(\.padUp), padDown: edge(\.padDown))
        f.go = (go && !oldGo) || (pad.bottom && !oldPad.bottom)
        f.back = (key.menu && !oldKeys.menu) || (pad.right && !oldPad.right)
        oldPad = pad; oldKeys = key; oldGo = go
        return f
    }

    private static func kind(_ c: GCController) -> ControlStyle {
        let n = c.productCategory + " " + (c.vendorName ?? "")
        if n.contains("Switch") || n.contains("Joy-Con") || n.contains("Nintendo") { return .nintendo }
        if n.contains("DualSense") || n.contains("DualShock") || n.contains("PlayStation") { return .playstation }
        return .xbox
    }
    private static func deadZone(_ v: SIMD2<Float>) -> SIMD2<Float> {
        let l = length(v), dead: Float = 0.1
        return l < dead ? .zero : v / l * min(1, (l - dead) / (0.95 - dead))
    }
}
