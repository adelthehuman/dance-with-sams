import SwiftUI
import CoreMotion
import simd

enum Screen { case menu, title, playing, paused, debrief, replay, initials, scores, killcam }

/// Everything a controller can highlight in the menus.
enum MenuItem: Hashable {
    case mission, level, jet, fly, settings, trophies, resume, restart, quit, next, again, replay
    case gyro, firstPerson, sharp, invert, bombLeft, dither, wobble, sound, done
    case follow, play, speed, scrub
    case survival, scores
}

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
    /// The jet to fly. Changing it on the title screen swaps the one circling there.
    @Published var airframe: Airframe { didSet { save(airframe.rawValue, "airframe"); if airframe != oldValue && screen == .menu { game.refit(airframe) } } }
    /// The Ghost has to be earned by winning the last mission.
    var ghostEarned: Bool { medal(Game.finalSortie) != .none }
    func locked(_ k: Airframe) -> Bool { k == .ghost && !ghostEarned }
    private(set) var newJet = false         // the flight just finished unlocked the Ghost
    @Published var best: Int { didSet { save(best, "best") } }

    func medal(_ n: Int) -> Medal { Medal(rawValue: medals[Stage.number(n).id - 1]) ?? .none }
    /// Best medal per stage, by `Stage.id` so reordering the campaign keeps them right, and the awards earned so far.
    @Published private(set) var medals: [Int]
    @Published private(set) var trophies: Set<String>
    private(set) var newTrophies: [Trophy] = []
    // Survival: the scoreboard, the letters being entered, and where the last run landed on it.
    @Published private(set) var board = ScoreBoard()
    @Published var initials = Initials("AAA")
    private(set) var place: Int?
    private var survival = false             // the mode the next start uses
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
        external.typing = screen == .initials
        let f = external.read(dt)
        if f.style != style { style = f.style }
        let p = f.pressed
        if panel != lastPanel { entered(panel) }
        panelTime += dt
        let results = panel == .debrief || panel == .replay || panel == .initials || panel == .scores
        let go = f.go && (panelTime > 0.8 || !results)       // a last press in flight must not skip the results
        let back = f.back && (panelTime > 0.8 || !results)
        let inMenu = panel != .playing && panel != .title && panel != .killcam && panel != .initials && !loading
        if inMenu && f.style != .touch {
            let d = menuPad.step(dt, x: f.menu.x, y: f.menu.y)
            if d != (0, 0) { move(d.x, d.y) }
        }
        if settingsOpen || trophiesOpen {
            if back || p.menu { settingsOpen = false; trophiesOpen = false } else if go { activate(focus) }
            return (false, false, false)
        }
        switch screen {
        case .playing:
            guard f.style != .touch else { return (false, false, false) }
            stick = f.stick; stickHeld = f.stick != .zero; rudder = f.rudder
            let rate: Float = GameModel.isMac ? 1.8 : 0.75
            throttle = f.style.isPad ? PadPower.step(throttle, trigger: f.power, rate: rate, dt) : clamp(throttle + f.power * dt * rate, 0, 1)
            if p.menu { pause(); return (false, false, false) }
            if p.top { firstPerson.toggle() }
            if p.right { game.dropBomb() }
            if p.bottom { game.releaseChaff() }
            return (p.left, p.right, p.bottom)
        case .title:
            titleTime += dt
            if titleTime >= GameModel.titleLength || f.go || f.back || p.right || p.menu { skipTitle() }
        case .menu:
            if !loading && go { activate(focus) }
        case .paused:
            if back || p.menu { resume() } else if go { activate(focus) }
        case .debrief:
            if go { activate(focus) } else if p.left { openReplay() } else if back { toMenu() }
        case .replay:
            if back { closeReplay() } else if go { activate(focus) } else if p.left { replay?.follow.toggle() }
        case .scores:
            if go { activate(focus) } else if p.left && game.survival { openReplay() } else if back { game.survival ? toMenu() : (screen = .menu) }
        case .killcam:
            if panelTime > 0.4 && (f.go || f.back || p.bottom || p.right || p.menu) { endKillCam() }
        case .initials:
            guard panelTime > 0.8 else { return (false, false, false) }     // keys still down from flying must not enter anything
            for c in f.typed { initials.type(c) }
            let d = menuPad.step(dt, x: f.menu.x, y: f.menu.y)
            if d.y != 0 { initials.turn(-d.y) } else if d.x != 0 { initials.move(d.x) }
            if back { initials.move(-1) } else if go { if f.style.isPad && initials.slot < 2 { initials.move(1) } else { saveRun() } }
        }
        return (false, false, false)
    }

    // MARK: Menu cursor, for controllers and the keyboard

    /// The highlighted item, or nil while playing by touch.
    var cursor: MenuItem? { style == .touch ? nil : focus }
    @Published private(set) var focus = MenuItem.fly
    private var menuPad = MenuPad(), lastPanel = Panel.menu, panelTime: Float = 0
    private enum Panel { case menu, title, playing, paused, debrief, replay, initials, scores, killcam, settings, trophies }
    private var panel: Panel {
        if settingsOpen { return .settings }
        if trophiesOpen { return .trophies }
        switch screen {
        case .menu: return .menu
        case .title: return .title
        case .playing: return .playing
        case .paused: return .paused
        case .debrief: return .debrief
        case .replay: return .replay
        case .initials: return .initials
        case .scores: return .scores
        case .killcam: return .killcam
        }
    }
    private func entered(_ p: Panel) {
        let from = lastPanel
        lastPanel = p; panelTime = 0; menuPad.reset()
        switch p {          // coming back from a panel lands on the button that opened it
        case .menu, .paused: focus = from == .settings ? .settings : (from == .trophies ? .trophies : (p == .menu ? (from == .scores ? .scores : .fly) : .resume))
        case .debrief: focus = from == .replay ? .replay : (canContinue ? .next : .again)
        case .settings: focus = .firstPerson
        case .trophies: focus = .done
        case .replay: focus = from == .debrief || from == .scores ? .play : (canContinue ? .next : .again)
        case .scores: focus = from == .replay ? .replay : (game.survival ? .again : .survival)
        case .initials: focus = .done
        case .title, .playing, .killcam: break
        }
    }
    var canContinue: Bool { game.outcome == .success && !campaignDone && sortie < unlocked }
    /// What can be highlighted, laid out as on screen. nil is a switch that cannot be used right now.
    private var items: [[MenuItem?]] {
        switch panel {
        case .menu: return [[.survival, .scores], [.mission], [.level], [.jet], [.fly], [.settings, .trophies]]
        case .paused: return [[.resume], [.restart], [.settings], [.quit]]
        case .debrief: return (canContinue ? [[.next]] : []) + [[.again], [.replay], [.quit]]
        case .settings:
            let left: [MenuItem?] = GameModel.isMac ? [.firstPerson, .sharp, .invert] : [gyroAvailable ? .gyro : nil, .firstPerson, .invert, .bombLeft]
            let right: [MenuItem?] = [sharp ? nil : .dither, sharp ? nil : .wobble, .sound]
            return (0..<max(left.count, right.count)).map { [$0 < left.count ? left[$0] : nil, $0 < right.count ? right[$0] : nil] } + [[.done]]
        case .trophies: return [[.done]]
        case .replay: return [[.follow, .done]] + (canContinue ? [[.next]] : []) + [[.again], [.quit], [.play, .speed, .scrub]]
        case .scores: return game.survival ? [[.again], [.replay], [.quit]] : [[.survival], [.quit]]
        case .initials: return [[.done]]
        case .title, .playing, .killcam: return []
        }
    }
    private func move(_ dx: Int, _ dy: Int) {
        let rows = items
        guard let r = rows.firstIndex(where: { $0.contains(focus) }), let c = rows[r].firstIndex(of: focus) else {
            if let f = rows.joined().compactMap({ $0 }).first { focus = f }
            return
        }
        if dy != 0 {
            var k = r + dy
            while rows.indices.contains(k) {
                if let f = (c < rows[k].count ? rows[k][c] : nil) ?? rows[k].compactMap({ $0 }).last { focus = f; return }
                k += dy
            }
            return
        }
        switch focus {          // these take left and right themselves
        case .mission, .fly: select(sortie + dx)
        case .level: if let d = Difficulty(rawValue: difficulty.rawValue + dx) { difficulty = d }
        case .jet: airframe = dx < 0 ? .striker : .ghost
        case .scrub: if let r = replay { r.playing = false; r.time = clamp(r.time + Float(dx) * r.length / 40, 0, r.length) }
        default:
            var k = c + dx
            while rows[r].indices.contains(k) { if let f = rows[r][k] { focus = f; return }; k += dx }
            // Nothing usable beside it: take the nearest one in the next column.
            let near = rows.indices.filter { rows[$0].indices.contains(c + dx) && rows[$0][c + dx] != nil }.min { abs($0 - r) < abs($1 - r) }
            if let n = near, let f = rows[n][c + dx] { focus = f }
        }
    }
    private func activate(_ i: MenuItem) {
        switch i {
        case .mission, .level, .jet, .fly: fly()
        case .restart, .again: start()
        case .settings: settingsOpen = true
        case .trophies: trophiesOpen = true
        case .resume: resume()
        case .survival: startSurvival()
        case .scores: screen = .scores
        case .quit: if screen == .scores && !game.survival { screen = .menu } else { toMenu() }
        case .next: nextSortie()
        case .replay: openReplay()
        case .gyro: if gyroAvailable { gyro.toggle() }
        case .firstPerson: firstPerson.toggle()
        case .sharp: sharp.toggle()
        case .invert: invert.toggle()
        case .bombLeft: bombLeft.toggle()
        case .dither: if !sharp { dither.toggle() }
        case .wobble: if !sharp { wobble.toggle() }
        case .sound: sound.toggle()
        case .done: if settingsOpen || trophiesOpen { settingsOpen = false; trophiesOpen = false } else if screen == .initials { saveRun() } else { closeReplay() }
        case .follow: replay?.follow.toggle(); replay?.zoom = 1
        case .play, .scrub: replay?.toggle()
        case .speed: replay?.cycleSpeed()
        }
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
        let jet = Airframe(rawValue: d.integer(forKey: "airframe")) ?? .striker
        airframe = jet
        game = Game(sortie: u, difficulty: level, airframe: jet)
        game.attract = true
        if let b = d.data(forKey: "survivalBoard"), let v = try? JSONDecoder().decode(ScoreBoard.self, from: b) { board = v }
        initials = Initials(d.string(forKey: "initials") ?? "AAA")
        audio.muted = !sound
        if gyro { startGyro() }
    }
    private func save(_ v: Any, _ k: String) { UserDefaults.standard.set(v, forKey: k) }

    func select(_ n: Int) {
        guard n >= 1, n <= unlocked, n != sortie else { return }
        sortie = n; load(attract: true)
    }
    private func load(attract: Bool) {
        let g = Game(sortie: sortie, layout: Int.random(in: 1...1_000_000), difficulty: difficulty, airframe: airframe, survival: survival && !attract)     // new SAM sites on every try
        g.attract = attract
        game = g
        onNewGame?(g)
    }
    func start() {
        replay = nil
        if locked(airframe) {       // only looking at it on the title screen; anywhere else, fall back to a jet that is allowed
            if screen == .menu || (screen == .scores && !game.survival) { audio.click(); return }
            airframe = .striker
        }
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
    /// A campaign mission, or the nuclear strike alone.
    func fly() { survival = false; start() }
    func startSurvival() { survival = true; start(); if screen != .title { survival = false } }
    /// Puts the run on the scoreboard under the letters picked.
    func saveRun() {
        guard screen == .initials else { return }
        place = board.add(ScoreBoard.Entry(name: initials.text, score: game.score, seconds: Int(game.survived), dodged: game.evaded, jet: game.jet.kind.rawValue, level: game.difficulty.rawValue))
        if let d = try? JSONEncoder().encode(board) { save(d, "survivalBoard") }
        save(initials.text, "initials")
        initials.slot = 0
        screen = .scores
    }
    func toMenu() { replay = nil; survival = false; load(attract: true); screen = .menu; audio.silence() }
    /// The shot that ended the flight, while it is being shown.
    private(set) var killCam: KillCam?
    /// The flight is over: show the missile that did it, if one did, and then the results.
    func flightOver() {
        guard let k = KillCam(game) else { finish(); return }
        audio.silence(); killCam = k; screen = .killcam
    }
    func endKillCam() {
        guard screen == .killcam else { return }
        killCam?.end(); killCam = nil
        finish()
    }
    func finish() {
        audio.silence()
        newTrophies = []; newJet = false
        game.hitFlash = 0; game.flash = 0
        if game.survival { place = nil; initials.slot = 0; screen = board.accepts(game.score) ? .initials : .scores; return }
        defer { if game.outcome == .success { openReplay() } else { screen = .debrief } }      // a win goes straight to its replay
        best = max(best, game.score)
        let had = ghostEarned
        medals[game.stage.id - 1] = max(medals[game.stage.id - 1], game.medal.rawValue)
        newJet = ghostEarned && !had
        var won = game.trophies
        if medals.allSatisfy({ $0 == Medal.gold.rawValue }) { won.append(.ace) }
        newTrophies = won.filter { !trophies.contains($0.rawValue) }
        trophies.formUnion(newTrophies.map(\.rawValue))
        save(medals, "medals"); save(Array(trophies), "trophies")
        if game.outcome == .success { unlocked = min(max(unlocked, sortie + 1), Game.finalSortie) }
    }
    func openReplay() { replay = ReplayControl(game); screen = .replay }
    func closeReplay() { replay = nil; screen = game.survival ? .scores : .debrief }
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
