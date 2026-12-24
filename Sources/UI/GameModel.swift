import SwiftUI
import CoreMotion
import simd

enum Screen { case menu, title, playing, paused, debrief, replay }

final class GameModel: ObservableObject {
    @Published var screen = Screen.menu
    @Published var sortie: Int
    @Published var gyro: Bool { didSet { save(gyro, "gyro"); gyro ? startGyro() : stopGyro() } }
    @Published var invert: Bool { didSet { save(invert, "invert") } }
    @Published var firstPerson: Bool { didSet { save(firstPerson, "firstPerson") } }
    @Published var bombLeft: Bool { didSet { save(bombLeft, "bombLeft") } }
    @Published var wobble: Bool { didSet { save(wobble, "wobble") } }
    /// Mac only: the 3D view and HUD at the window's own resolution instead of 240 lines.
    @Published var sharp: Bool { didSet { save(sharp, "sharp") } }
    @Published var dither: Bool { didSet { save(dither, "dither") } }
    @Published var sound: Bool { didSet { save(sound, "sound"); audio.muted = !sound } }
    @Published var unlocked: Int { didSet { save(unlocked, "unlocked") } }
    @Published var difficulty: Difficulty { didSet { save(difficulty.rawValue, "difficulty"); if difficulty != oldValue && screen == .menu { load(attract: true) } } }
    @Published var best: Int { didSet { save(best, "best") } }

    func medal(_ n: Int) -> Medal { Medal(rawValue: medals[Stage.number(n).id - 1]) ?? .none }
    /// Best medal per stage, by `Stage.id` so reordering the campaign keeps them right, and the awards earned so far.
    @Published private(set) var medals: [Int]
    @Published private(set) var trophies: Set<String>
    private(set) var newTrophies: [Trophy] = []
    @Published private(set) var replay: ReplayControl?

    private(set) var game: Game
    var onNewGame: ((Game) -> Void)?
    let audio = AudioEngine()

    // Live control state, written by the overlay.
    var stick = SIMD2<Float>()        // x right, y down, in -1...1
    var stickHeld = false
    var throttle: Float = 0.7
    var rudder: Float = 0             // -1 left, +1 right
    @Published var loading = true
    let external = ExternalInput()
    @Published private(set) var style = ExternalInput.home
    @Published var settingsOpen = false
    @Published var trophiesOpen = false
    static let isMac = ExternalInput.home == .keyboard

    /// Controller and keyboard: flying while playing, simple shortcuts on the other screens.
    /// Returns true when the map button was pressed in flight.
    func readExternal(_ dt: Float) -> (map: Bool, bomb: Bool, chaff: Bool) {
        let f = external.read(dt)
        if f.style != style { style = f.style }
        let p = f.pressed
        if settingsOpen || trophiesOpen {
            if f.back || p.menu { settingsOpen = false; trophiesOpen = false }
            return (false, false, false)
        }
        switch screen {
        case .playing:
            guard f.style != .touch else { return (false, false, false) }
            stick = f.stick; stickHeld = f.stick != .zero; rudder = f.rudder
            throttle = clamp(throttle + f.power * dt * (GameModel.isMac ? 1.8 : 0.75), 0, 1)
            if p.menu { pause(); return (false, false, false) }
            if p.top { firstPerson.toggle() }
            if p.right { game.dropBomb() }
            if p.bottom { game.releaseChaff() }
            return (p.left, p.right, p.bottom)
        case .title:
            titleTime += dt
            if titleTime >= GameModel.titleLength || f.go || f.back || p.right || p.menu { skipTitle() }
        case .menu:
            guard !loading else { break }
            if p.padLeft { select(sortie - 1) }
            if p.padRight { select(sortie + 1) }
            if p.padUp || p.padDown, let d = Difficulty(rawValue: difficulty.rawValue + (p.padUp ? 1 : -1)) { difficulty = d }
            if f.go { start() }
        case .paused:
            if f.go || p.menu { resume() }
        case .debrief:
            if f.go { if game.outcome == .success && !campaignDone { nextSortie() } else { start() } }
            else if p.left { openReplay() }
            else if f.back { toMenu() }
        case .replay:
            if f.back { closeReplay() } else if f.go { replay?.toggle() } else if p.left { replay?.follow.toggle() }
        }
        return (false, false, false)
    }

    private let motion = CMMotionManager()
    private var neutral: Float?
    var interfaceOrientation = UIInterfaceOrientation.landscapeRight { didSet { if oldValue != interfaceOrientation { neutral = nil } } }
    var gyroAvailable: Bool { motion.isDeviceMotionAvailable }

    init() {
        let d = UserDefaults.standard
        d.register(defaults: ["sound": true, "dither": true, "wobble": true, "unlocked": 1, "difficulty": Difficulty.medium.rawValue])
        gyro = d.bool(forKey: "gyro"); invert = d.bool(forKey: "invert"); firstPerson = d.bool(forKey: "firstPerson")
        bombLeft = d.bool(forKey: "bombLeft"); dither = d.bool(forKey: "dither"); sharp = GameModel.isMac && d.bool(forKey: "sharp"); wobble = d.bool(forKey: "wobble"); sound = d.bool(forKey: "sound"); best = d.integer(forKey: "best")
        let u = min(max(1, d.integer(forKey: "unlocked")), Game.finalSortie)
        let m = d.array(forKey: "medals") as? [Int] ?? []
        medals = (0..<Game.finalSortie).map { $0 < m.count ? m[$0] : 0 }
        trophies = Set(d.stringArray(forKey: "trophies") ?? [])
        unlocked = u; sortie = u
        let level = Difficulty(rawValue: d.integer(forKey: "difficulty")) ?? .medium
        difficulty = level
        game = Game(sortie: u, difficulty: level)
        game.attract = true
        audio.muted = !sound
        if gyro { startGyro() }
    }
    private func save(_ v: Any, _ k: String) { UserDefaults.standard.set(v, forKey: k) }

    func select(_ n: Int) {
        guard n >= 1, n <= unlocked, n != sortie else { return }
        sortie = n; load(attract: true)
    }
    private func load(attract: Bool) {
        let g = Game(sortie: sortie, layout: Int.random(in: 1...1_000_000), difficulty: difficulty)     // new SAM sites on every try
        g.attract = attract
        game = g
        onNewGame?(g)
    }
    func start() {
        stick = .zero; stickHeld = false; throttle = 0.7; rudder = 0; neutral = nil; external.reset()
        load(attract: false)
        audio.silence(); audio.boom(0.35)
        titleTime = 0; screen = .title
    }
    /// Seconds the mission title has been up. The mission waits behind it.
    private var titleTime: Float = 0
    static let titleLength: Float = 3
    func skipTitle() { if screen == .title { screen = .playing } }
    func pause() { if screen == .playing { screen = .paused; audio.silence() } }
    func resume() { neutral = nil; screen = .playing }
    func toMenu() { load(attract: true); screen = .menu; audio.silence() }
    func finish() {
        audio.silence()
        newTrophies = []
        game.hitFlash = 0
        best = max(best, game.score)
        medals[game.stage.id - 1] = max(medals[game.stage.id - 1], game.medal.rawValue)
        var won = game.trophies
        if medals.allSatisfy({ $0 == Medal.gold.rawValue }) { won.append(.ace) }
        newTrophies = won.filter { !trophies.contains($0.rawValue) }
        trophies.formUnion(newTrophies.map(\.rawValue))
        save(medals, "medals"); save(Array(trophies), "trophies")
        if game.outcome == .success { unlocked = min(max(unlocked, sortie + 1), Game.finalSortie) }
        screen = .debrief
    }
    func openReplay() { replay = ReplayControl(game); screen = .replay }
    func closeReplay() { replay = nil; screen = .debrief }
    var campaignDone: Bool { game.outcome == .success && sortie == Game.finalSortie }
    func nextSortie() { sortie = min(sortie + 1, unlocked); start() }

    // MARK: Input

    private func startGyro() {
        guard motion.isDeviceMotionAvailable else { return }
        neutral = nil
        motion.deviceMotionUpdateInterval = 1 / 60
        motion.startDeviceMotionUpdates()
    }
    private func stopGyro() { motion.stopDeviceMotionUpdates() }

    /// Steering-wheel tilt for roll and top-edge-toward-you for nose up, measured from how the phone was first held.
    private func tilt() -> SIMD2<Float>? {
        guard gyro, let g = motion.deviceMotion?.gravity else { return nil }
        let s: Double = interfaceOrientation == .landscapeRight ? 1 : -1
        let right = -g.y * s, up = g.x * s
        let roll = Float(atan2(right, (up * up + g.z * g.z).squareRoot()))
        let lean = Float(atan2(-g.z, -up))
        if neutral == nil { neutral = lean }
        func shape(_ a: Float, _ full: Float) -> Float {
            let dead: Float = 0.03
            return abs(a) < dead ? 0 : clamp((a - copysign(dead, a)) / full, -1, 1)
        }
        var d = neutral! - lean
        d = atan2f(sinf(d), cosf(d))
        return [shape(roll, 0.6), shape(d, 0.42)]
    }

    func flightInput() -> FlightInput {
        func curve(_ x: Float) -> Float { x * (0.45 + 0.55 * abs(x)) }          // roll: fine control near the centre
        func quick(_ x: Float) -> Float { x * (0.65 + 0.35 * abs(x)) }          // pitch: livelier
        var i = FlightInput(roll: curve(stick.x), pitch: quick(stick.y) * (invert ? -1 : 1), throttle: throttle, rudder: rudder)
        if !stickHeld, let t = tilt() { i.roll = t.x; i.pitch = t.y }
        return i
    }
}
