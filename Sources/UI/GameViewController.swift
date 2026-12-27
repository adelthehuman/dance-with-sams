import SwiftUI
import MetalKit
import simd

final class GameViewController: UIViewController, MTKViewDelegate {
    private let model: GameModel
    private var renderer: Renderer!
    private let mtk = MTKView()
    private lazy var overlay = OverlayView(model: model)
    private var last = CACurrentMediaTime()
    private var camRot = Quat(ix: 0, iy: 0, iz: 0, r: 1)
    private var deathCam: V3?
    private var hissing: [FlightLog.Track?] = Array(repeating: nil, count: AudioEngine.voices)     // each missile keeps its own voice
    private let thump = UIImpactFeedbackGenerator(style: .heavy)

    init(model: GameModel) { self.model = model; super.init(nibName: nil, bundle: nil) }
    required init?(coder: NSCoder) { fatalError() }

    override var prefersHomeIndicatorAutoHidden: Bool { true }
    override var preferredScreenEdgesDeferringSystemGestures: UIRectEdge { .all }

    override func viewDidLoad() {
        super.viewDidLoad()
        guard let dev = MTLCreateSystemDefaultDevice() else { fatalError("This game needs a Metal-capable device") }
        mtk.device = dev; mtk.colorPixelFormat = .bgra8Unorm; mtk.preferredFramesPerSecond = 60
        for v in [mtk, overlay] {
            v.frame = view.bounds; v.autoresizingMask = [.flexibleWidth, .flexibleHeight]; view.addSubview(v)
        }
        view.backgroundColor = UIColor(red: 0.071, green: 0.129, blue: 0.2, alpha: 1)
        mtk.isPaused = true; mtk.isHidden = true
        model.audio.start()
        // First launch compiles the shaders, which can take seconds; the title art shows meanwhile.
        let format = mtk.colorPixelFormat
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let made = Result { try Renderer(device: dev, format: format) }
            DispatchQueue.main.async { self?.ready(made) }
        }
    }

    private func ready(_ made: Result<Renderer, Error>) {
        switch made {
        case .success(let r): renderer = r
        case .failure(let e): fatalError("Shader setup failed: \(e)")
        }
        renderer.load(model.game)
        model.onNewGame = { [weak self] g in
            self?.renderer.load(g); self?.deathCam = nil; self?.camRot = g.jet.rot; self?.overlay.releaseAll()
        }
        mtk.delegate = self
        last = CACurrentMediaTime()
        mtk.isHidden = false; mtk.isPaused = false
        model.loading = false
    }

    /// On a Mac the HUD is laid out for a phone-sized view and enlarged in half steps, which keeps its pixels square.
    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        guard GameModel.isMac, view.bounds.height > 0 else { return }
        let s = max(1, (min(view.bounds.height / 430, view.bounds.width / 740) * 2).rounded(.down) / 2)
        overlay.autoresizingMask = []
        overlay.transform = .identity
        overlay.bounds = CGRect(x: 0, y: 0, width: view.bounds.width / s, height: view.bounds.height / s)
        overlay.center = CGPoint(x: view.bounds.midX, y: view.bounds.midY)
        overlay.transform = CGAffineTransform(scaleX: s, y: s)
        overlay.topPad = view.safeAreaInsets.top / s
    }
    #if targetEnvironment(macCatalyst)
    override var canBecomeFirstResponder: Bool { true }
    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        becomeFirstResponder()
        guard let scene = view.window?.windowScene else { return }
        scene.titlebar?.titleVisibility = .hidden; scene.titlebar?.toolbar = nil
        let screen = scene.screen.bounds.size, w = min(1440, screen.width * 0.85), h = min(w * 0.58, screen.height * 0.85)
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { scene.requestGeometryUpdate(.Mac(systemFrame: CGRect(x: (screen.width - w) / 2, y: (screen.height - h) / 2, width: w, height: h))) }
        scene.sizeRestrictions?.minimumSize = CGSize(width: 860, height: 480)
        scene.sizeRestrictions?.maximumSize = CGSize(width: CGFloat.greatestFiniteMagnitude, height: .greatestFiniteMagnitude)
    }
    // Keys are read elsewhere; claiming them here stops the system beep.
    private func ours(_ p: Set<UIPress>) -> Bool { !p.contains { $0.key?.modifierFlags.contains(.command) ?? false } }
    override func pressesBegan(_ p: Set<UIPress>, with e: UIPressesEvent?) {
        guard ours(p) else { super.pressesBegan(p, with: e); return }
        for k in p { if let c = k.key?.keyCode { model.external.tap(Int(c.rawValue)) } }
    }
    override func pressesEnded(_ p: Set<UIPress>, with e: UIPressesEvent?) { if !ours(p) { super.pressesEnded(p, with: e) } }
    #endif

    func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {}

    func draw(in v: MTKView) {
        let now = CACurrentMediaTime(), dt = Float(min(now - last, 0.1)); last = now
        guard v.bounds.height > 0 else { return }
        let game = model.game
        if let o = view.window?.windowScene?.interfaceOrientation { model.interfaceOrientation = o }
        overlay.isUserInteractionEnabled = model.screen == .playing
        if GameModel.isMac { overlay.setSharp(model.sharp, zoom: overlay.transform.a) }
        overlay.pressed(model.readExternal(dt))
        guard model.game === game else { return }       // a new mission was loaded just now
        if model.screen == .playing || model.screen == .menu || (model.screen == .scores && game.attract) {
            if model.screen == .playing { game.input = model.flightInput() }
            game.update(dt)
            handleEvents(game)
            sound(game)
            if game.finished && model.screen == .playing { model.flightOver() }
        }
        if model.screen == .replay, let r = model.replay {
            for b in r.advance(dt, ear: overlay.camera.pos) { model.audio.boom(b.level, pitch: b.pitch, far: b.far) }
            let cam = r.camera(Float(v.bounds.width / v.bounds.height))
            overlay.camera = cam
            overlay.setNeedsDisplay()
            renderer.draw(game, cam, firstPerson: false, dither: model.dither, wobble: model.wobble, sharp: model.sharp, replay: (r.log, r.time, 1.2 + r.speed * 0.35), to: v)
            return
        }
        if model.screen == .killcam, let k = model.killCam {
            let before = k.view.pos
            for b in k.advance(dt) { model.audio.boom(b.level, pitch: b.pitch, far: b.far) }
            let e = k.view, s = k.shot
            // The missile's own roar, from the camera's place.
            let level = k.launched && !k.struck ? clamp(1.1 - distance(s.pos, e.pos) / 700, 0, 1) * (k.time - k.launch < Missile.boostTime ? 1 : 0.55) : 0
            model.audio.setHiss(0, level, Acoustics.doppler(source: s.pos, s.vel, listener: e.pos, (e.pos - before) / max(dt, 1e-3)), far: distance(s.pos, e.pos))
            var cam = Camera(); cam.aspect = Float(v.bounds.width / v.bounds.height)
            cam.pos = e.pos; cam.rot = Camera.look(e.look); cam.tanY = e.tanY
            overlay.camera = cam
            overlay.setNeedsDisplay()
            renderer.draw(game, cam, firstPerson: false, dither: model.dither, wobble: model.wobble, sharp: model.sharp, to: v)
            if k.over { model.endKillCam() }
            return
        }
        let fp = model.firstPerson && game.jet.alive && !game.attract
        let cam = camera(game, dt, fp, Float(v.bounds.width / v.bounds.height))
        overlay.camera = cam
        overlay.setNeedsDisplay()
        renderer.draw(game, cam, firstPerson: fp, dither: model.dither, wobble: model.wobble, sharp: model.sharp, to: v)
    }

    private func camera(_ g: Game, _ dt: Float, _ fp: Bool, _ aspect: Float) -> Camera {
        var c = Camera(); c.aspect = aspect
        let j = g.jet
        if g.attract {
            let a = g.time * 0.12
            let off = V3(cosf(a) * 30, 7 + 4 * sinf(a * 0.7), sinf(a) * 30)
            c.pos = j.pos + off; c.rot = Quat(angle: 0.36, axis: V3(0, 1, 0)) * Camera.look(-off) * Quat(angle: -0.13, axis: V3(1, 0, 0)); c.tanY = 0.46   // jet sits right of the menu and above the jet picker
            return c
        }
        if fp {
            c.rot = j.rot; c.pos = j.pos + j.fwd * 3.2 + j.up * 1.3
            c.tanY = tanf(0.5 * 52 * .pi / 180)
            camRot = j.rot
        } else if j.alive {
            // Looser rotation than the jet, so rolls and pulls read clearly.
            camRot = simd_slerp(camRot, j.rot, 1 - expf(-dt * 5.5)).normalized
            c.rot = camRot; c.tanY = tanf(0.5 * (56 + 8 * max(0, j.engine - 0.8) * 5) * .pi / 180)
            c.pos = j.pos - camRot.act([0, 0, -1]) * 24 + camRot.act([0, 1, 0]) * 8.6
        } else {
            if deathCam == nil { deathCam = j.pos - normalize(j.vel) * 90 + V3(0, 45, 0) }
            c.pos = deathCam!; c.rot = Camera.look(j.pos - c.pos); c.tanY = 0.5
        }
        c.pos.y = max(c.pos.y, g.terrain.surface(c.pos) + 2.5)
        let s = g.shake * g.shake * 0.05
        if s > 0 && model.screen == .playing {
            c.rot = c.rot * Quat(angle: Float.random(in: -s...s), axis: [1, 0, 0]) * Quat(angle: Float.random(in: -s...s), axis: [0, 0, 1])
        }
        return c
    }

    private func handleEvents(_ g: Game) {
        for e in g.events {
            switch e {
            case .bombAway: model.audio.click(); thump.impactOccurred(intensity: 0.7)
            case .noBombs: g.say("NO BOMBS LEFT", 1.5)
            case .explosion(let v, let pitch, let far): model.audio.boom(v, pitch: pitch, far: far)
            case .thunder(let v, let pitch, let far): model.audio.thunder(v, pitch: pitch, far: far)
            case .hit, .crash: thump.impactOccurred()
            case .chaff: model.audio.click(); thump.impactOccurred(intensity: 0.5)
            case .touchdown: model.audio.boom(0.25); thump.impactOccurred()
            case .serviced: model.audio.click()
            case .launch, .evaded, .targetDown, .won: break
            }
        }
        g.events.removeAll()
    }
    private func sound(_ g: Game) {
        let a = model.audio
        if g.attract || !g.jet.alive { a.silence(); hissing = Array(repeating: nil, count: AudioEngine.voices); return }
        let gun = g.guns.map { $0.heard(g.jet) }.max { $0.level < $1.level } ?? (0, 1, 0)
        a.hush = false
        a.guns = gun.level; if gun.level > 0 { a.gunPitch = gun.pitch; a.gunFar = gun.far }
        a.rain = g.stage.sky == .rain ? 1 : (g.stage.sky == .storm ? 1.7 : 0)
        a.engineLevel = 0.35 + g.jet.engine * 0.65; a.afterburner = g.jet.afterburner ? 1 : 0
        // Each missile, or the sound it left behind, keeps its own voice for as long as it can be heard.
        let heard = g.log.tracks.filter { $0.lit != nil && g.time - ($0.end ?? g.time) < Acoustics.hissRange / Acoustics.hissSpeed }
            .compactMap { k in Acoustics.hiss(k, now: g.time, g.jet).map { (track: k, level: $0.level, pitch: $0.pitch, far: $0.far) } }
            .sorted { $0.level > $1.level }.prefix(AudioEngine.voices)
        for i in hissing.indices where !heard.contains(where: { $0.track === hissing[i] }) { hissing[i] = nil }
        for h in heard where !hissing.contains(where: { $0 === h.track }) { if let i = hissing.firstIndex(where: { $0 == nil }) { hissing[i] = h.track } }
        for i in hissing.indices {
            if let h = heard.first(where: { $0.track === hissing[i] }) { a.setHiss(i, h.level, h.pitch, far: h.far) } else { a.setHiss(i, 0, 1) }
        }
        a.seeker = g.outcome == nil && (g.strikeCue == .locking || g.strikeCue == .ready) ? max(0.01, g.seeker) : 0
        if g.outcome != nil { a.tone = .none }
        else if g.groundWarning() { a.tone = .pullUp }
        else if !g.inbound.isEmpty { a.tone = .launch }
        else if g.sams.contains(where: { $0.alive && $0.state != .search }) { a.tone = .tracked }
        else { a.tone = .none }
    }
}

extension Camera {
    static func look(_ d: V3) -> Quat {
        let f = normalize(d), r = normalize(cross(f, V3(0, 1, 0))), u = cross(r, f)
        return Quat(simd_float3x3(columns: (r, u, -f)))
    }
}

struct GameView: UIViewControllerRepresentable {
    let model: GameModel
    func makeUIViewController(context: Context) -> GameViewController { GameViewController(model: model) }
    func updateUIViewController(_ c: GameViewController, context: Context) {}
}
