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
    var move: String { self == .keyboard ? "ARROWS" : "D-PAD / STICK" }
    var isPad: Bool { self != .touch && self != .keyboard }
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
        mutating func add(_ b: Buttons) {
            bottom = bottom || b.bottom; right = right || b.right; left = left || b.left; top = top || b.top; menu = menu || b.menu
            padLeft = padLeft || b.padLeft; padRight = padRight || b.padRight; padUp = padUp || b.padUp; padDown = padDown || b.padDown
        }
    }
    struct Frame {
        var style = ControlStyle.touch
        var stick = SIMD2<Float>(), rudder: Float = 0, power: Float = 0      // stick: x right, y toward the player
        var pressed = Buttons()                                             // went down this frame
        var go = false, back = false
        var typed: [Character] = []                                         // letters, only while `typing`
        var menu = SIMD2<Float>()                                           // held direction for menus: x right, y down
    }
    private(set) var style = ExternalInput.home
    private var keys = KeyStick()
    private var oldPad = Buttons(), oldKeys = Buttons(), oldGo = false

    private var tapped = Set<Int>()             // keys that went down since the last frame, even if already up again
    private weak var heard: GCKeyboardInput?
    // The same for a controller: anything touched between two frames counts, however briefly.
    private weak var heardPad: GCExtendedGamepad?
    private var quick = Buttons(), quickAim = SIMD2<Float>()
    var typing = false          // entering initials: letter keys are letters, not controls
    private var oldLetters = Set<Int>()
    func tap(_ code: Int) { tapped.insert(code) }

    func reset() { keys.centre() }
    /// A finger on the glass takes over from a controller.
    func touched() { if ExternalInput.home == .touch { style = .touch } }

    func read(_ dt: Float) -> Frame {
        var f = Frame()
        var pad = Buttons(), key = Buttons(), go = false
        var padStick = SIMD2<Float>(), padRudder: Float = 0, padPower: Float = 0, keyRudder: Float = 0, keyPower: Float = 0, keysUsed = false, aim = SIMD2<Float>()

        if let c = ([GCController.current].compactMap { $0 } + GCController.controllers()).first(where: { $0.extendedGamepad != nil }), let g = c.extendedGamepad {
            let kind = ExternalInput.kind(c)
            if g !== heardPad {
                heardPad = g
                c.handlerQueue = .main
                g.valueChangedHandler = { [weak self] g, _ in
                    guard let self = self else { return }
                    self.quick.add(ExternalInput.buttons(g, kind))
                    let a = ExternalInput.aim(g)
                    if length(a) > length(self.quickAim) { self.quickAim = a }
                }
            }
            pad = ExternalInput.buttons(g, kind)
            aim = ExternalInput.aim(g)
            pad.add(quick)
            if length(quickAim) > length(aim) { aim = quickAim }
            quick = Buttons(); quickAim = .zero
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
                // Letter codes run from A to Z in both key APIs.
                let held = Set((GCKeyCode.keyA.rawValue...GCKeyCode.keyZ.rawValue).filter { on(GCKeyCode(rawValue: $0)) })
                if typing { f.typed = held.subtracting(oldLetters).sorted().compactMap { UnicodeScalar(65 + $0 - GCKeyCode.keyA.rawValue).map(Character.init) } }
                oldLetters = held
                let wx: Float = typing ? 0 : (on(.keyD) ? 1 : 0) - (on(.keyA) ? 1 : 0), wy: Float = typing ? 0 : (on(.keyS) ? 1 : 0) - (on(.keyW) ? 1 : 0)
                keys.step(dt, x: wx, y: wy)
                keyRudder = (on(.rightArrow) ? 1 : 0) - (on(.leftArrow) ? 1 : 0)
                keyPower = (on(.upArrow) ? 1 : 0) - (on(.downArrow) ? 1 : 0)
                aim += SIMD2(wx + keyRudder, wy - keyPower)
                key.right = on(.spacebar); key.bottom = on(.leftShift, .rightShift); key.left = !typing && on(.keyM); key.top = !typing && on(.keyC)
                key.menu = typing ? on(.escape, .deleteOrBackspace) : on(.escape, .keyP); key.padLeft = on(.leftArrow); key.padRight = on(.rightArrow); key.padUp = on(.upArrow); key.padDown = on(.downArrow)
                go = on(.returnOrEnter, .keypadEnter)
                keysUsed = wx != 0 || wy != 0 || keyRudder != 0 || keyPower != 0 || go || !f.typed.isEmpty || key != Buttons()
            } else { keys.centre() }
        } else { keys.centre() }
        tapped.removeAll()
        if keysUsed { style = .keyboard }

        f.style = style
        f.menu = simd_clamp(aim, SIMD2(repeating: -1), SIMD2(repeating: 1))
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

    private static func buttons(_ g: GCExtendedGamepad, _ kind: ControlStyle) -> Buttons {
        let n = kind == .nintendo        // Apple reports these by label, and Nintendo swaps A/B and X/Y
        return Buttons(bottom: (n ? g.buttonB : g.buttonA).isPressed, right: (n ? g.buttonA : g.buttonB).isPressed,
                       left: (n ? g.buttonY : g.buttonX).isPressed, top: (n ? g.buttonX : g.buttonY).isPressed, menu: g.buttonMenu.isPressed,
                       padLeft: g.dpad.left.isPressed, padRight: g.dpad.right.isPressed, padUp: g.dpad.up.isPressed, padDown: g.dpad.down.isPressed)
    }
    /// Menu direction from the left stick and the d-pad together.
    private static func aim(_ g: GCExtendedGamepad) -> SIMD2<Float> {
        deadZone(SIMD2(g.leftThumbstick.xAxis.value, -g.leftThumbstick.yAxis.value)) + SIMD2(g.dpad.xAxis.value, -g.dpad.yAxis.value)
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
