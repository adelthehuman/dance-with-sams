import UIKit
import simd

/// HUD, radar and touch controls. Drawn at one pixel per point without smoothing, to match the 3D image.
final class OverlayView: UIView {
    unowned let model: GameModel
    var camera = Camera()
    var topPad: CGFloat = 0          // window title bar on a Mac

    private struct Layout {
        var stick = CGPoint.zero, stickR: CGFloat = 60
        var throttle = CGRect.zero
        var bomb = CGPoint.zero, bombR: CGFloat = 33
        var chaff = CGPoint.zero, chaffR: CGFloat = 24
        var radar = CGPoint.zero, radarR: CGFloat = 70
        var rudderL = CGRect.zero, rudderR = CGRect.zero
        var view = CGRect.zero, pause = CGRect.zero
    }
    private var lay = Layout()
    private enum Role { case stick, throttle, bomb, rudder, none }
    private var touches: [UITouch: Role] = [:]
    private var bombFlash: CGFloat = 0, chaffFlash: CGFloat = 0

    // Radar zoom: tapping the map steps through these, easing over 0.2 s.
    private static let ranges: [CGFloat] = [3, 5, 10].map { $0 * 1852 }     // nautical miles
    private var rangeIndex = 1, rangeFrom: CGFloat = 5 * 1852, rangeStart: CFTimeInterval = 0
    private var radarRange: CGFloat {
        let t = CGFloat(min(1, max(0, (CACurrentMediaTime() - rangeStart) / 0.2))), e = t * t * (3 - 2 * t)
        return rangeFrom + (OverlayView.ranges[rangeIndex] - rangeFrom) * e
    }
    func pressed(_ p: (map: Bool, bomb: Bool, chaff: Bool)) {
        if p.map { cycleRange() }
        if p.bomb { bombFlash = 1 }
        if p.chaff { chaffFlash = 1 }
    }
    private func cycleRange() {
        rangeFrom = radarRange; rangeStart = CACurrentMediaTime()
        rangeIndex = (rangeIndex + 1) % OverlayView.ranges.count
    }

    private let green = UIColor(red: 0.35, green: 1, blue: 0.45, alpha: 1)
    private let amber = UIColor(red: 1, green: 0.75, blue: 0.2, alpha: 1)
    private let red = UIColor(red: 1, green: 0.27, blue: 0.2, alpha: 1)
    private let blue = UIColor(red: 0.35, green: 0.75, blue: 1, alpha: 1)
    private let dim = UIColor(white: 1, alpha: 0.55)
    private let panel = UIColor(red: 0.03, green: 0.07, blue: 0.09, alpha: 0.55)

    init(model: GameModel) {
        self.model = model
        super.init(frame: .zero)
        backgroundColor = .clear; isOpaque = false; isMultipleTouchEnabled = true
        contentScaleFactor = 1
        layer.magnificationFilter = .nearest
    }
    required init?(coder: NSCoder) { fatalError() }
    override func didMoveToWindow() { super.didMoveToWindow(); contentScaleFactor = 1 }

    private var sharp = false
    func setSharp(_ on: Bool, zoom: CGFloat) {
        let want = on ? zoom * (window?.screen.scale ?? 2) : 1
        guard on != sharp || contentScaleFactor != want else { return }
        sharp = on; contentScaleFactor = want
        layer.magnificationFilter = on ? .linear : .nearest
    }

    private func computeLayout() {
        let s = safeAreaInsets, w = bounds.width, h = bounds.height
        let l = max(s.left, 14) + 4, r = w - max(s.right, 14) - 4, b = h - max(s.bottom, 14) - 6
        let k = clampC(h / 390, 1, 1.5)
        lay.stickR = 58 * k; lay.bombR = 32 * k; lay.radarR = 68 * k
        let tw = 42 * k
        lay.stick = CGPoint(x: l + lay.stickR + 12, y: b - lay.stickR - 8)
        lay.throttle = CGRect(x: r - tw, y: b - 210 * k, width: tw, height: 210 * k)
        lay.radar = CGPoint(x: r - tw - 22 - lay.radarR, y: b - lay.radarR)
        lay.bomb = model.bombLeft
            ? CGPoint(x: lay.stick.x, y: lay.stick.y - lay.stickR - 22 - lay.bombR)
            : CGPoint(x: lay.radar.x + lay.radarR - lay.bombR, y: lay.radar.y - lay.radarR - 12 - lay.bombR)
        lay.chaffR = 24 * k
        lay.chaff = CGPoint(x: lay.bomb.x + (model.bombLeft ? 1 : -1) * (lay.bombR + 22 * k + lay.chaffR), y: lay.bomb.y)
        let rw = 46 * k, rh = 40 * k, ry = lay.bomb.y - lay.bombR - 10 - rh
        lay.rudderL = CGRect(x: lay.bomb.x - rw - 3, y: ry, width: rw, height: rh)
        lay.rudderR = CGRect(x: lay.bomb.x + 3, y: ry, width: rw, height: rh)
        if GameModel.isMac {        // nothing to press here, so small counters stacked over the power slider do
            lay.bombR = 17 * k; lay.chaffR = 17 * k
            lay.chaff = CGPoint(x: lay.throttle.midX, y: lay.throttle.minY - 20 - lay.chaffR)
            lay.bomb = CGPoint(x: lay.throttle.midX, y: lay.chaff.y - lay.chaffR - 5 - lay.bombR)
        }
        lay.pause = CGRect(x: r - 40, y: 10 + topPad, width: 40, height: 32)
        lay.view = CGRect(x: lay.pause.minX - 62, y: 10 + topPad, width: 54, height: 32)
    }
    private func clampC(_ x: CGFloat, _ a: CGFloat, _ b: CGFloat) -> CGFloat { min(max(x, a), b) }

    // MARK: Touch

    override func touchesBegan(_ ts: Set<UITouch>, with event: UIEvent?) {
        model.external.touched()
        let fingers = ExternalInput.home == .touch           // on a Mac the mouse only presses the corner buttons and the map
        for t in ts {
            let p = t.location(in: self)
            var role = Role.none
            if lay.pause.insetBy(dx: -8, dy: -8).contains(p) { model.pause() }
            else if lay.view.insetBy(dx: -4, dy: -8).contains(p) { model.firstPerson.toggle() }
            else if !fingers { if hypot(p.x - lay.radar.x, p.y - lay.radar.y) < lay.radarR { cycleRange() } }
            else if lay.rudderL.union(lay.rudderR).insetBy(dx: -8, dy: -4).contains(p) { role = .rudder }
            else if hypot(p.x - lay.chaff.x, p.y - lay.chaff.y) < lay.chaffR + 4 { role = .bomb; model.game.releaseChaff(); chaffFlash = 1 }
            else if hypot(p.x - lay.bomb.x, p.y - lay.bomb.y) < lay.bombR + 8 {
                role = .bomb; model.game.dropBomb(); bombFlash = 1
            }
            else if lay.throttle.insetBy(dx: -12, dy: -16).contains(p) { role = .throttle; setThrottle(p) }
            else if hypot(p.x - lay.stick.x, p.y - lay.stick.y) < lay.stickR * 1.45, !touches.values.contains(.stick) { role = .stick; setStick(p) }
            else if hypot(p.x - lay.radar.x, p.y - lay.radar.y) < lay.radarR { cycleRange() }
            touches[t] = role
        }
        updateRudder()
    }
    override func touchesMoved(_ ts: Set<UITouch>, with event: UIEvent?) {
        for t in ts {
            switch touches[t] {
            case .stick: setStick(t.location(in: self))
            case .throttle: setThrottle(t.location(in: self))
            default: break
            }
        }
        updateRudder()
    }
    override func touchesEnded(_ ts: Set<UITouch>, with event: UIEvent?) { release(ts) }
    override func touchesCancelled(_ ts: Set<UITouch>, with event: UIEvent?) { release(ts) }
    private func release(_ ts: Set<UITouch>) {
        for t in ts { if touches.removeValue(forKey: t) == .stick { model.stick = .zero; model.stickHeld = false } }
        updateRudder()
    }
    /// Hold to apply; a thumb can slide from one button to the other.
    private func updateRudder() {
        var v: Float = 0
        for (t, role) in touches where role == .rudder { v += t.location(in: self).x < lay.bomb.x ? -1 : 1 }
        guard model.style == .touch else { return }
        model.rudder = v < 0 ? -1 : (v > 0 ? 1 : 0)
    }
    func releaseAll() { touches.removeAll(); model.stick = .zero; model.stickHeld = false; model.rudder = 0 }
    private func setStick(_ p: CGPoint) {
        var v = SIMD2<Float>(Float((p.x - lay.stick.x) / lay.stickR), Float((p.y - lay.stick.y) / lay.stickR))
        let l = length(v); if l > 1 { v /= l }
        if l < 0.08 { v = .zero }
        model.stick = v; model.stickHeld = true
    }
    private func setThrottle(_ p: CGPoint) {
        model.throttle = Float(clampC((lay.throttle.maxY - 6 - p.y) / (lay.throttle.height - 12), 0, 1))
    }

    // MARK: Drawing

    private func text(_ s: String, _ p: CGPoint, _ c: UIColor, size: CGFloat = 11, align: CGFloat = 0, back: Bool = false) {
        let a: [NSAttributedString.Key: Any] = [.font: UIFont(name: "Menlo-Bold", size: size)!, .foregroundColor: c]
        let str = s as NSString, sz = str.size(withAttributes: a)
        let o = CGPoint(x: (p.x - sz.width * align).rounded(), y: (p.y - sz.height / 2).rounded())
        if back { panel.setFill(); UIRectFill(CGRect(x: o.x - 5, y: o.y - 2, width: sz.width + 10, height: sz.height + 4)) }
        else { str.draw(at: CGPoint(x: o.x + 1, y: o.y + 1), withAttributes: [.font: a[.font]!, .foregroundColor: UIColor(white: 0, alpha: 0.6)]) }
        str.draw(at: o, withAttributes: a)
    }
    private func line(_ g: CGContext, _ pts: [CGPoint], _ c: UIColor, _ w: CGFloat = 1) {
        g.setStrokeColor(c.cgColor); g.setLineWidth(w); g.addLines(between: pts); g.strokePath()
    }
    private func screen(_ n: SIMD2<Float>) -> CGPoint {
        CGPoint(x: bounds.midX + CGFloat(n.x) * bounds.midX, y: bounds.midY - CGFloat(n.y) * bounds.midY)
    }
    private func project(_ world: V3) -> CGPoint? { camera.ndc(direction: world - camera.pos).map(screen) }

    override func draw(_ rect: CGRect) {
        guard let g = UIGraphicsGetCurrentContext() else { return }
        g.setShouldAntialias(sharp); g.setShouldSmoothFonts(false)
        if model.screen == .replay, let r = model.replay { replayLabels(g, r); return }
        if model.screen == .killcam, let k = model.killCam { killLabels(g, k); return }
        guard model.screen == .playing || model.screen == .paused else { return }
        computeLayout()
        let game = model.game
        if game.jet.alive {
            symbology(g, game)
            threats(g, game)
        }
        radar(g, game)
        controls(g, game)
        banner(game)
    }

    /// Over the kill cam: where the jet is, and how far the missile still has to go.
    private func killLabels(_ g: CGContext, _ k: KillCam) {
        guard !k.struck, let p = project(k.jet.pos) else { return }
        let away = distance(k.jet.pos, k.launched ? k.shot.pos : k.site.pos), size = max(9, min(60, CGFloat(9000 / max(distance(k.jet.pos, camera.pos), 1)))), c = CGFloat(5)
        for (x, y) in [(CGFloat(-1), CGFloat(-1)), (1, -1), (-1, 1), (1, 1)] {
            let q = CGPoint(x: p.x + x * size, y: p.y + y * size)
            line(g, [CGPoint(x: q.x - x * c, y: q.y), q, CGPoint(x: q.x, y: q.y - y * c)], green, 1)
        }
        text("YOU", CGPoint(x: p.x, y: p.y - size - 9), green, size: 10, align: 0.5)
        text(String(format: "%.1f NM", away / 1852), CGPoint(x: p.x, y: p.y + size + 9), green, size: 10, align: 0.5)
    }

    /// Map symbols over the replay: targets, sites, guns, base, the jet and the latest event.
    private func replayLabels(_ g: CGContext, _ r: ReplayControl) {
        let log = r.log, t = r.time
        func cross(_ p: CGPoint, _ c: UIColor) {
            line(g, [CGPoint(x: p.x - 5, y: p.y - 5), CGPoint(x: p.x + 5, y: p.y + 5)], c, 2)
            line(g, [CGPoint(x: p.x + 5, y: p.y - 5), CGPoint(x: p.x - 5, y: p.y + 5)], c, 2)
        }
        for (i, s) in r.game.guns.enumerated() {
            guard let p = project(s.pos) else { continue }
            if t < log.gunLost[i] ?? .infinity { text("CIWS", p, UIColor(red: 1, green: 0.6, blue: 0.2, alpha: 1), size: 9, align: 0.5) } else { cross(p, dim) }
        }
        for (i, s) in r.game.sams.enumerated() {
            guard let p = project(s.pos) else { continue }
            let up = t < log.siteLost[i] ?? .infinity
            text("SAM", CGPoint(x: p.x, y: p.y - 11), up ? red : dim, size: 10, align: 0.5)
            if up { g.setStrokeColor(red.cgColor); g.strokeEllipse(in: CGRect(x: p.x - 4, y: p.y - 4, width: 8, height: 8)) } else { cross(p, dim) }
        }
        for (i, s) in r.game.structures.enumerated() where s.primary {
            guard let p = project(r.game.place(i, at: min(t, log.structureLost[i] ?? .infinity)).pos) else { continue }
            if t < log.structureLost[i] ?? .infinity { g.setStrokeColor(amber.cgColor); g.stroke(CGRect(x: p.x - 6, y: p.y - 6, width: 12, height: 12), width: 2) } else { cross(p, amber) }
        }
        if !r.game.survival, let p = project(Airbase.center) { text("BASE", p, blue, size: 11, align: 0.5) }
        if t <= log.jetEnd + 0.2, let j = log.sample(t), let p = project(j.pos) {
            text("\(Int(j.speed * 1.944)) KT  \(Int(j.pos.y * 3.281)) FT", CGPoint(x: p.x + 16, y: p.y - 14), .white, size: 11)
        }
        if let n = log.notes.last(where: { $0.t <= t }), t - n.t < 2 + r.speed * 0.8 {
            text(n.text, CGPoint(x: bounds.midX, y: bounds.height - 92), .white, size: 14, align: 0.5, back: true)
        }
    }

    private func symbology(_ g: CGContext, _ game: Game) {
        let j = game.jet, c = CGPoint(x: bounds.midX, y: bounds.midY)
        let fp = model.firstPerson
        if fp { ladder(g, j) }

        // Boresight and flight path marker
        if let p = camera.ndc(direction: j.fwd).map(screen) {
            line(g, [CGPoint(x: p.x - 9, y: p.y), CGPoint(x: p.x - 3, y: p.y + 4), CGPoint(x: p.x, y: p.y), CGPoint(x: p.x + 3, y: p.y + 4), CGPoint(x: p.x + 9, y: p.y)], green)
        }
        if fp, let p = camera.ndc(direction: j.vel).map(screen) {
            g.setStrokeColor(green.cgColor); g.strokeEllipse(in: CGRect(x: p.x - 5, y: p.y - 5, width: 10, height: 10))
            line(g, [CGPoint(x: p.x - 13, y: p.y), CGPoint(x: p.x - 5, y: p.y)], green)
            line(g, [CGPoint(x: p.x + 5, y: p.y), CGPoint(x: p.x + 13, y: p.y)], green)
            line(g, [CGPoint(x: p.x, y: p.y - 5), CGPoint(x: p.x, y: p.y - 11)], green)
        }

        // Speed and altitude
        let dx = min(bounds.width * 0.13, 132)
        text(String(format: "%3d", Int(j.speed * 1.944)), CGPoint(x: c.x - dx, y: c.y), j.stalled ? red : green, size: 15, align: 1, back: true)
        text("KTS", CGPoint(x: c.x - dx, y: c.y - 17), dim, size: 9, align: 1)
        text(String(format: "G %.1f", j.shownG), CGPoint(x: c.x - dx, y: c.y + 19), green, align: 1)
        let agl = game.agl * 3.281
        text(String(format: "%d", Int(j.pos.y * 3.281)), CGPoint(x: c.x + dx, y: c.y), green, size: 15, back: true)
        text("ALT FT", CGPoint(x: c.x + dx, y: c.y - 17), dim, size: 9)
        text("R \(Int(agl))", CGPoint(x: c.x + dx, y: c.y + 19), agl < 500 ? amber : green)

        // Heading tape
        let hdg = CGFloat(j.heading * 180 / .pi), y: CGFloat = 26 + topPad
        for k in stride(from: -40, through: 40, by: 10) {
            let deg = ((hdg / 10).rounded() * 10 + CGFloat(k)), x = c.x + (deg - hdg) * 2.6
            let d = (Int(deg) % 360 + 360) % 360
            line(g, [CGPoint(x: x, y: y), CGPoint(x: x, y: y + (d % 30 == 0 ? 7 : 4))], green)
            if d % 30 == 0 { text(["N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33"][d / 30], CGPoint(x: x, y: y - 8), green, size: 10, align: 0.5) }
        }
        line(g, [CGPoint(x: c.x - 4, y: y + 14), CGPoint(x: c.x, y: y + 9), CGPoint(x: c.x + 4, y: y + 14)], amber)

        if j.hp < 100 { text("DMG \(Int(100 - j.hp))%", CGPoint(x: c.x - dx, y: c.y + 34), j.hp < 60 ? red : amber, align: 1) }

        if j.kind.hasBay {
            let up = game.bay > 0
            text(up ? "BAY OPEN" : "STEALTH", CGPoint(x: c.x - dx, y: c.y + (j.hp < 100 ? 49 : 34)), up ? (Int(game.time * 8) % 2 == 0 ? red : .white) : green, align: 1)
        }

        // Friendly base
        let toBase = flatLength(Airbase.center - j.pos)
        if !j.onGround && !game.survival && (game.needsBase || toBase < 9000) {
            let w = Airbase.center + V3(0, 8, 0)
            if let p = project(w), bounds.insetBy(dx: 30, dy: 45).contains(p) {
                line(g, [CGPoint(x: p.x - 9, y: p.y - 14), CGPoint(x: p.x + 9, y: p.y - 14), CGPoint(x: p.x, y: p.y - 5), CGPoint(x: p.x - 9, y: p.y - 14)], blue, 2)
                text(String(format: "BASE %.1f", toBase / 1852), CGPoint(x: p.x, y: p.y - 23), blue, align: 0.5)
            } else if game.needsBase { edgeArrow(g, w, blue, "BASE") }
        }
        if game.showGuides { landingAids(g, game) }
        if let a = game.approachAdvice {
            text(a.speed + "  /  " + a.height, CGPoint(x: c.x, y: bounds.height - 46), a.good ? green : amber, size: 13, align: 0.5, back: true)
        }

        // Targets
        var shown = false, hidden: [V3] = [], labels: [CGPoint] = []
        // Those on the move come first, so theirs is the label that shows where several are bunched together.
        for s in game.structures.filter({ $0.primary && $0.alive }).sorted(by: { $0.route != nil && $1.route == nil }) {
            let w = s.pos + V3(0, s.half.y, 0), moving = s.route != nil, strike = s.kind == .plant
            if let p = project(w), bounds.insetBy(dx: 30, dy: 45).contains(p) {
                let r: CGFloat = max(9, min(40, CGFloat(26000 / max(distance(w, camera.pos), 1))))
                g.setStrokeColor((strike ? red : amber).cgColor); g.stroke(CGRect(x: p.x - r, y: p.y - r, width: r * 2, height: r * 2), width: strike ? 2 : 1)
                if moving, let q = project(w + V3(sinf(s.yaw), 0, -cosf(s.yaw)) * 120) {       // an arrow on the side it is heading for
                    let l = max(hypot(q.x - p.x, q.y - p.y), 0.01), u = CGPoint(x: (q.x - p.x) / l, y: (q.y - p.y) / l), o = r / max(abs(u.x), abs(u.y)) + 4
                    let b = CGPoint(x: p.x + u.x * o, y: p.y + u.y * o)
                    g.setFillColor(amber.cgColor)
                    g.addLines(between: [CGPoint(x: b.x + u.x * 9, y: b.y + u.y * 9), CGPoint(x: b.x - u.y * 6, y: b.y + u.x * 6), CGPoint(x: b.x + u.y * 6, y: b.y - u.x * 6)]); g.fillPath()
                }
                if labels.allSatisfy({ hypot($0.x - p.x, $0.y - p.y) > 26 }) {      // one distance per cluster
                    labels.append(p)
                    let name = strike ? "STRIKE TARGET " : (moving ? (s.kind == .ship ? "SHIP " : "CONVOY ") : "")
                    text(name + String(format: "%.1f", flatLength(s.pos - j.pos) / 1852), CGPoint(x: p.x, y: p.y + r + (moving ? 17 : 9)), strike ? red : amber, align: 0.5)
                }
                shown = true
            } else { hidden.append(w) }
        }
        // One arrow is enough: the nearest target, and only when none is in view.
        // Unless one is about to get away: then that is the one to find.
        if let m = game.movers.first, m.left < 60, case let w = game.structures[m.index].pos, hidden.contains(where: { flatLength($0 - w) < 1 }) { edgeArrow(g, w, red, "DEST IN " + toGo(game, m.index)) }
        else if !shown, let w = hidden.min(by: { distance($0, j.pos) < distance($1, j.pos) }) { edgeArrow(g, w, game.strikeOn ? red : amber, game.strikeOn ? "STRIKE" : "TGT") }
        for m in game.movers {      // where it is heading
            guard let d = game.structures[m.index].route?.end, flatLength(d - j.pos) < 7000, let p = project(d + V3(0, 60, 0)), bounds.insetBy(dx: 30, dy: 45).contains(p) else { continue }
            line(g, [CGPoint(x: p.x - 5, y: p.y - 9), CGPoint(x: p.x + 5, y: p.y - 9), CGPoint(x: p.x, y: p.y), CGPoint(x: p.x - 5, y: p.y - 9)], .white)
            text("DEST", CGPoint(x: p.x, y: p.y - 16), .white, size: 9, align: 0.5)
        }
        if game.egress && game.outcome == nil {
            let e = game.exitPoint, w = V3(e.x, max(j.pos.y, 300), e.z), left = flatLength(e - j.pos) / 1852
            if let p = project(w), bounds.insetBy(dx: 30, dy: 45).contains(p) {
                line(g, [CGPoint(x: p.x - 9, y: p.y), CGPoint(x: p.x, y: p.y - 9), CGPoint(x: p.x + 9, y: p.y)], amber, 2)
                line(g, [CGPoint(x: p.x - 9, y: p.y + 7), CGPoint(x: p.x, y: p.y - 2), CGPoint(x: p.x + 9, y: p.y + 7)], amber, 2)
                text(String(format: "EXIT %.1f", left), CGPoint(x: p.x, y: p.y - 18), amber, size: 11, align: 0.5)
            } else { edgeArrow(g, w, amber, "EXIT") }
            text(String(format: "EGRESS %03d  %.1f NM", game.exitDegrees, left), CGPoint(x: c.x, y: bounds.height - 24), amber, size: 13, align: 0.5, back: true)
        }

        strikeCues(g, game)
        // Bomb fall line and pipper
        // Always there while bombs are left. Only the last part of a landing, wheels down, hides it when there is nothing to hit.
        if let ip = game.impactPoint, game.bombLock != nil || j.gear < 0.5, let p = project(ip) {
            if let v = camera.ndc(direction: j.vel).map(screen) { line(g, [v, p], green.withAlphaComponent(0.5)) }
            let hot = game.bombLock != nil, wall = game.bombBlocked
            let col = hot ? (wall ? amber : red) : green
            g.setStrokeColor(col.cgColor); g.setLineWidth(hot ? 2 : 1)
            g.strokeEllipse(in: CGRect(x: p.x - 12, y: p.y - 12, width: 24, height: 24))
            g.setFillColor(col.cgColor); g.fill(CGRect(x: p.x - 1, y: p.y - 1, width: 3, height: 3))
            if let t = game.bombLock, let q = project(t) {       // the bomb will steer from the pipper to here
                g.setLineDash(phase: 0, lengths: [4, 3]); line(g, [p, q], red); g.setLineDash(phase: 0, lengths: [])
                line(g, [CGPoint(x: q.x, y: q.y - 9), CGPoint(x: q.x + 9, y: q.y), CGPoint(x: q.x, y: q.y + 9), CGPoint(x: q.x - 9, y: q.y), CGPoint(x: q.x, y: q.y - 9)], red, 2)
            }
            if hot { text(wall ? "BLOCKED - GO STEEPER" : "RELEASE", CGPoint(x: p.x, y: p.y + 22), col, size: 13, align: 0.5) }
        }
    }

    /// The nuclear strike: how far to go, when to let go, and then how far to run.
    private func strikeCues(_ g: CGContext, _ game: Game) {
        guard game.outcome == nil, let s = game.strikeTarget else { return }
        let x = bounds.midX, y = bounds.height - 24, d = flatLength(s.pos - game.jet.pos), nm = { (m: Float) in String(format: "%.1f NM", m / 1852) }
        let blink = Int(game.time * 5) % 2 == 0
        if let cue = game.strikeCue {
            switch cue {
            case .tooFar: text("LOCK RANGE \(nm(game.jet.kind.lockRange))  -  NOW \(nm(d))", CGPoint(x: x, y: y), amber, size: 13, align: 0.5, back: true)
            case .turnIn: text("POINT AT THE TARGET TO LOCK", CGPoint(x: x, y: y), amber, size: 13, align: 0.5, back: true)
            case .locking: text("LOCKING", CGPoint(x: x, y: y), green, size: 14, align: 0.5, back: true)
            case .ready: text("LOCK  -  FIRE", CGPoint(x: x, y: y), blink ? red : .white, size: 18, align: 0.5, back: true)
            case .tooClose: text("TOO CLOSE  -  TURN AWAY", CGPoint(x: x, y: y), red, size: 13, align: 0.5, back: true)
            }
            seekerBox(g, game, s.pos + V3(0, s.half.y, 0))
        } else if let t = game.fuse {
            let safe = d > Game.safeRadius
            text((safe ? "KEEP GOING" : "RUN") + "  -  BLAST IN \(Int(t.rounded(.up)))  -  \(nm(d)) OF \(nm(Game.safeRadius))", CGPoint(x: x, y: y), safe ? green : (blink ? red : .white), size: 14, align: 0.5, back: true)
        } else if let w = game.shocks.last(where: { $0.nuclear && !$0.reachedJet }), game.time - w.born < 25 {
            let gap = max(0, distance(w.pos, game.jet.pos) - w.radius(game.time)) / 1852, left = Game.safeRadius - distance(w.pos, game.jet.pos)
            text(String(format: "SHOCKWAVE %.1f BEHIND  -  ", gap) + (left > 0 ? "SAFE IN \(nm(left))" : "CLEAR"), CGPoint(x: x, y: y - 22), left > 0 ? (blink ? red : .white) : green, size: 13, align: 0.5, back: true)
        }
    }

    /// The lock-on: brackets leave the nose, turning and closing in on the target, then snap shut in red.
    private func seekerBox(_ g: CGContext, _ game: Game, _ target: V3) {
        let k = CGFloat(game.seeker)
        guard k > 0, let q = project(target), let nose = camera.ndc(direction: game.jet.fwd).map(screen) else { return }
        let locked = k >= 1, ease = k * k * (3 - 2 * k), pulse = locked ? CGFloat(2 * sin(Double(game.time) * 22)) : 0
        let c = CGPoint(x: nose.x + (q.x - nose.x) * ease, y: nose.y + (q.y - nose.y) * ease)
        if model.firstPerson {      // through the pilot's own HUD: one diamond sliding from the centre onto the target
            let e = 24 - 6 * ease + pulse, d = locked ? red : green
            line(g, [CGPoint(x: c.x, y: c.y - e), CGPoint(x: c.x + e, y: c.y), CGPoint(x: c.x, y: c.y + e), CGPoint(x: c.x - e, y: c.y), CGPoint(x: c.x, y: c.y - e)], d, 2)
            if locked { text("LOCK", CGPoint(x: c.x, y: c.y - e - 12), red, size: 13, align: 0.5) }
            return
        }
        let r = 74 + (19 - 74) * ease + pulse, turn = (1 - ease) * .pi, col = locked ? red : (Int(game.time * (6 + 14 * game.seeker)) % 2 == 0 ? green : .white)
        func at(_ x: CGFloat, _ y: CGFloat, _ a: CGFloat) -> CGPoint { CGPoint(x: c.x + x * cos(a) - y * sin(a), y: c.y + x * sin(a) + y * cos(a)) }
        for s in 0..<4 {        // four corners
            let a = turn + CGFloat(s) * .pi / 2
            line(g, [at(r, r * 0.45, a), at(r, r, a), at(r * 0.45, r, a)], col, 2)
        }
        if locked {             // a diamond inside, like a missile seeker's own symbol
            let e = r * 1.0
            line(g, [at(0, -e, 0), at(e, 0, 0), at(0, e, 0), at(-e, 0, 0), at(0, -e, 0)], red, 2)
            text("LOCK", CGPoint(x: c.x, y: c.y - r - 12), red, size: 13, align: 0.5)
        } else {
            g.setLineDash(phase: CGFloat(game.time * 20), lengths: [3, 4]); line(g, [c, q], col.withAlphaComponent(0.6)); g.setLineDash(phase: 0, lengths: [])
        }
    }

    /// Landing guidance like a real jet's HUD: the runway outlined on the ground, and two lines around the flight
    /// path marker. The vertical one is the runway centreline, the horizontal one the glide path. Fly toward them
    /// until they cross on the marker. A dashed line is off the scale.
    private func landingAids(_ g: CGContext, _ game: Game) {
        func seg(_ a: V3, _ b: V3) { if let p = project(a), let q = project(b) { line(g, [p, q], green.withAlphaComponent(0.7)) } }
        let y = Airbase.level + 1, w = Airbase.runwayHalfWidth, near = Airbase.z - Airbase.halfLength, far = Airbase.z + Airbase.halfLength
        let q = [V3(-w, y, near), V3(w, y, near), V3(w, y, far), V3(-w, y, far)]
        for i in 0..<4 { seg(q[i], q[(i + 1) % 4]) }

        guard let ils = game.ils else { return }
        let v = camera.ndc(direction: game.jet.vel).map(screen) ?? CGPoint(x: bounds.midX, y: bounds.midY)
        let c = CGPoint(x: min(max(v.x, bounds.midX - 50), bounds.midX + 50), y: min(max(v.y, bounds.midY - 40), bounds.midY + 30))
        let full: CGFloat = 44, arm: CGFloat = 52
        for k in [-1, -0.5, 0.5, 1] as [CGFloat] {      // deviation marks
            g.setFillColor(dim.cgColor)
            g.fill(CGRect(x: c.x + k * full - 1, y: c.y - 1, width: 2, height: 2)); g.fill(CGRect(x: c.x - 1, y: c.y + k * full - 1, width: 2, height: 2))
        }
        if !model.firstPerson {                         // the pilot view already draws the marker
            g.setStrokeColor(green.cgColor); g.setLineWidth(1); g.strokeEllipse(in: CGRect(x: c.x - 5, y: c.y - 5, width: 10, height: 10))
        }
        func needle(_ a: CGPoint, _ b: CGPoint, _ off: Float) {
            g.setLineDash(phase: 0, lengths: abs(off) >= 1 ? [6, 5] : [])
            line(g, [a, b], green, 2)
            g.setLineDash(phase: 0, lengths: [])
        }
        let x = c.x + CGFloat(ils.course) * full, h = c.y - CGFloat(ils.slope) * full
        needle(CGPoint(x: x, y: c.y - arm), CGPoint(x: x, y: c.y + arm), ils.course)
        needle(CGPoint(x: c.x - arm, y: h), CGPoint(x: c.x + arm, y: h), ils.slope)
    }

    /// Distance a convoy or ship has left before it arrives, in nautical miles.
    private func toGo(_ game: Game, _ i: Int) -> String { String(format: "%.1f", (game.structures[i].route?.toGo(game.time) ?? 0) / 1852) }

    private func ladder(_ g: CGContext, _ j: Aircraft) {
        let c = CGPoint(x: bounds.midX, y: bounds.midY), focal = bounds.midY / CGFloat(camera.tanY)
        let pitch = j.pitchAngle * 180 / .pi
        g.saveGState()
        g.clip(to: CGRect(x: c.x - 125, y: 44, width: 250, height: bounds.height - 88))
        g.translateBy(x: c.x, y: c.y); g.rotate(by: CGFloat(-j.bankAngle))
        for d in stride(from: -90, through: 90, by: 5) {
            let off = Float(d) - pitch
            guard abs(off) < 30 else { continue }
            let y = -CGFloat(tanf(off * .pi / 180)) * focal, half: CGFloat = d == 0 ? 110 : (d % 10 == 0 ? 62 : 44), gap: CGFloat = 24
            let tick: CGFloat = d == 0 ? 0 : (d > 0 ? 6 : -6)
            for s in [CGFloat(-1), 1] {
                g.setLineDash(phase: 0, lengths: d < 0 ? [6, 4] : [])
                line(g, [CGPoint(x: s * gap, y: y), CGPoint(x: s * half, y: y)], green)
                g.setLineDash(phase: 0, lengths: [])
                line(g, [CGPoint(x: s * half, y: y), CGPoint(x: s * half, y: y + tick)], green)
                if d % 10 == 0 && d != 0 { text("\(abs(d))", CGPoint(x: s * (half + 13), y: y), green, size: 10, align: 0.5) }
            }
        }
        g.restoreGState()
    }

    private func edgeArrow(_ g: CGContext, _ w: V3, _ c: UIColor, _ label: String) {
        let v = camera.rot.inverse.act(w - camera.pos)
        var d = CGPoint(x: CGFloat(v.x), y: CGFloat(-v.y))
        let l = max(hypot(d.x, d.y), 0.001); d.x /= l; d.y /= l
        let r: CGFloat = 105, p = CGPoint(x: bounds.midX + d.x * r, y: bounds.midY + d.y * r)
        let n = CGPoint(x: -d.y, y: d.x)
        g.setFillColor(c.cgColor)
        g.addLines(between: [CGPoint(x: p.x + d.x * 11, y: p.y + d.y * 11), CGPoint(x: p.x + n.x * 6, y: p.y + n.y * 6), CGPoint(x: p.x - n.x * 6, y: p.y - n.y * 6)])
        g.fillPath()
        text(label, CGPoint(x: p.x - d.x * 14, y: p.y - d.y * 14), c, size: 10, align: 0.5)
    }

    private func threats(_ g: CGContext, _ game: Game) {
        for m in game.inbound {
            let dist = distance(m.pos, game.jet.pos)
            // Flashes, and faster once it is close enough that a break or chaff should be under way.
            let on = Int(game.time * (Game.timeToImpact(m, game.jet) < 3.5 ? 16 : 7)) % 2 == 0
            if let p = project(m.pos), bounds.insetBy(dx: 10, dy: 30).contains(p) {
                if on { line(g, [CGPoint(x: p.x, y: p.y - 10), CGPoint(x: p.x + 10, y: p.y), CGPoint(x: p.x, y: p.y + 10), CGPoint(x: p.x - 10, y: p.y), CGPoint(x: p.x, y: p.y - 10)], red, 2) }
                if m.homing { g.setFillColor(red.cgColor); g.fill(CGRect(x: p.x - 3, y: p.y - 3, width: 6, height: 6)) }       // on its own radar: hiding no longer helps
                text(String(format: "%.1f", dist / 1852), CGPoint(x: p.x, y: p.y + 17), red, size: 10, align: 0.5)
            } else { edgeArrow(g, m.pos, red, String(format: "%.1f", dist / 1852)) }
        }
        let orange = UIColor(red: 1, green: 0.6, blue: 0.2, alpha: 1)
        for s in game.guns where !s.dead && distance(s.pos, camera.pos) < 4600 {
            if let p = project(s.muzzlePos), bounds.insetBy(dx: 20, dy: 40).contains(p) {
                line(g, [CGPoint(x: p.x - 4, y: p.y + 3), CGPoint(x: p.x, y: p.y - 4), CGPoint(x: p.x + 4, y: p.y + 3), CGPoint(x: p.x - 4, y: p.y + 3)], orange)
                text("CIWS", CGPoint(x: p.x, y: p.y - 11), orange, size: 9, align: 0.5)
            }
        }
        for s in game.sams where s.alive && s.state != .search {
            if let p = project(s.antenna), distance(s.pos, camera.pos) < 9000 {
                g.setStrokeColor(red.withAlphaComponent(0.8).cgColor)
                g.stroke(CGRect(x: p.x - 5, y: p.y - 5, width: 10, height: 10))
                text("SAM", CGPoint(x: p.x, y: p.y - 12), red, size: 9, align: 0.5)
            }
        }
    }

    /// Heading-up threat display; tap to change its range.
    private func radar(_ g: CGContext, _ game: Game) {
        let c = lay.radar, r = lay.radarR, j = game.jet, range = radarRange, scale = r / range
        g.setFillColor(UIColor(red: 0.01, green: 0.09, blue: 0.05, alpha: 0.78).cgColor)
        g.fillEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2))
        g.setStrokeColor(green.withAlphaComponent(0.45).cgColor); g.setLineWidth(1)
        g.strokeEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2))
        g.strokeEllipse(in: CGRect(x: c.x - r / 2, y: c.y - r / 2, width: r, height: r))
        let h = j.heading
        func plot(_ w: V3) -> (CGPoint, Bool) {
            let d = w - j.pos
            var x = CGFloat(d.x * cosf(h) + d.z * sinf(h)) * scale, y = CGFloat(-d.x * sinf(h) + d.z * cosf(h)) * scale
            let l = hypot(x, y), lim = r - 7
            if l > lim { x *= lim / l; y *= lim / l }
            return (CGPoint(x: c.x + x, y: c.y + y), l <= lim)
        }
        let n = plot(j.pos + V3(0, 0, -90000)).0
        text("N", n, dim, size: 9, align: 0.5)
        let blink = Int(game.time * 6) % 2 == 0
        if game.egress && game.outcome == nil {      // the way out
            let p = plot(game.exitPoint).0
            line(g, [c, p], amber.withAlphaComponent(0.6))
            text("E", p, amber, size: 12, align: 0.5)
        }
        if j.kind.hasBay {       // how close each radar has to be to see the stealth jet right now
            g.saveGState(); g.addEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2)); g.clip()
            g.setStrokeColor((game.bay > 0 ? red : green).withAlphaComponent(game.bay > 0 ? 0.5 : 0.35).cgColor)
            for s in game.sams where s.alive && s.awake {
                let m = s.pos - j.pos, q = CGFloat(SAMSite.detectRange * game.visibility) * scale
                let at = CGPoint(x: c.x + CGFloat(m.x * cosf(h) + m.z * sinf(h)) * scale, y: c.y + CGFloat(-m.x * sinf(h) + m.z * cosf(h)) * scale)
                g.strokeEllipse(in: CGRect(x: at.x - q, y: at.y - q, width: q * 2, height: q * 2))
            }
            g.restoreGState()
        }
        for s in game.sams where s.alive && s.awake {
            let (p, inside) = plot(s.pos)
            let col = s.state == .search ? green : (s.state == .track ? amber : red)
            if s.state != .search {
                if inside { g.setStrokeColor(col.cgColor); g.strokeEllipse(in: CGRect(x: p.x - 8, y: p.y - 8, width: 16, height: 16)) }
            }
            text("S", p, col, size: 11, align: 0.5)
        }
        for s in game.guns where !s.dead {        // small orange marks: close-in guns
            let (p, inside) = plot(s.pos)
            if inside { g.setFillColor(UIColor(red: 1, green: 0.55, blue: 0.1, alpha: 1).cgColor); g.fill(CGRect(x: p.x - 1, y: p.y - 3, width: 3, height: 6)) }
        }
        for m in game.movers {      // the road or sea lane still ahead of each convoy and ship, and where it ends
            guard let w = game.structures[m.index].route else { continue }
            let urgent = m.left < 60, col = urgent ? red : UIColor(white: 1, alpha: 0.4)
            var last: CGPoint?
            for s in stride(from: w.travelled(game.time), to: w.lane.length + 150, by: 150) {
                let q = w.lane.at(s), (p, inside) = plot(V3(q.x, 0, q.y))
                if inside, let l = last { line(g, [l, p], col) }
                last = inside ? p : nil
            }
            let (p, inside) = plot(w.end)
            if inside { g.setFillColor((urgent ? red : UIColor.white).cgColor); g.fillEllipse(in: CGRect(x: p.x - 2.5, y: p.y - 2.5, width: 5, height: 5)) }
        }
        for s in game.structures where s.primary && s.alive {
            let (tp, _) = plot(s.pos)
            if s.kind == .plant {       // red: the ground the blast will sweep; dashed: where the seeker can lock
                g.saveGState(); g.addEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2)); g.clip()
                let m = s.pos - j.pos, at = CGPoint(x: c.x + CGFloat(m.x * cosf(h) + m.z * sinf(h)) * scale, y: c.y + CGFloat(-m.x * sinf(h) + m.z * cosf(h)) * scale)
                func ring(_ radius: Float, _ col: UIColor) { let q = CGFloat(radius) * scale; g.setStrokeColor(col.cgColor); g.strokeEllipse(in: CGRect(x: at.x - q, y: at.y - q, width: q * 2, height: q * 2)) }
                ring(Game.safeRadius, red)
                if game.bombsLeft > 0 { g.setLineDash(phase: 0, lengths: [4, 4]); ring(game.jet.kind.lockRange, amber); g.setLineDash(phase: 0, lengths: []) }
                g.restoreGState()
                g.setFillColor(red.cgColor); g.fill(CGRect(x: tp.x - 4, y: tp.y - 4, width: 8, height: 8))
            } else if s.route != nil {        // on the move: an arrowhead along its heading
                let a = CGFloat(s.yaw - h), u = CGPoint(x: sin(a), y: -cos(a))
                line(g, [CGPoint(x: tp.x + u.x * 6, y: tp.y + u.y * 6), CGPoint(x: tp.x - u.x * 4 - u.y * 4, y: tp.y - u.y * 4 + u.x * 4), CGPoint(x: tp.x - u.x * 4 + u.y * 4, y: tp.y - u.y * 4 - u.x * 4), CGPoint(x: tp.x + u.x * 6, y: tp.y + u.y * 6)], amber)
            } else { g.setStrokeColor(amber.cgColor); g.stroke(CGRect(x: tp.x - 3, y: tp.y - 3, width: 6, height: 6)) }
        }
        if game.survival {      // the edge of the arena
            g.saveGState(); g.addEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2)); g.clip()
            let m = -j.pos, q = CGFloat(Survival.radius) * scale
            let at = CGPoint(x: c.x + CGFloat(m.x * cosf(h) + m.z * sinf(h)) * scale, y: c.y + CGFloat(-m.x * sinf(h) + m.z * cosf(h)) * scale)
            g.setStrokeColor(blue.cgColor); g.strokeEllipse(in: CGRect(x: at.x - q, y: at.y - q, width: q * 2, height: q * 2)); g.restoreGState()
        }
        // Base: a line along the strip, with the arrow showing which way to land from here.
        if !game.survival {
        let b = plot(Airbase.center).0, way = CGFloat(game.landingDirection)
        let u = CGPoint(x: CGFloat(sinf(h)) * way, y: CGFloat(cosf(h)) * way), len = max(10, CGFloat(Airbase.halfLength) * scale)
        let tip = CGPoint(x: b.x + u.x * len, y: b.y + u.y * len), tail = CGPoint(x: b.x - u.x * len, y: b.y - u.y * len)
        line(g, [tail, tip], blue, 2)
        line(g, [CGPoint(x: tip.x - u.x * 6 - u.y * 5, y: tip.y - u.y * 6 + u.x * 5), tip, CGPoint(x: tip.x - u.x * 6 + u.y * 5, y: tip.y - u.y * 6 - u.x * 5)], blue, 2)
        }
        text("\(Int(OverlayView.ranges[rangeIndex] / 1852)) NM", CGPoint(x: c.x, y: c.y + r / 2 + 8), dim, size: 9, align: 0.5)
        for m in game.missiles {
            let (p, _) = plot(m.pos)
            if m.guiding && !m.fooled { line(g, [p, c], red) }        // who it is after: you
            g.setFillColor((m.guiding ? (blink ? red : UIColor.white) : dim).cgColor)
            g.fill(CGRect(x: p.x - 2, y: p.y - 2, width: 5, height: 5))
        }
        g.setFillColor(UIColor.white.cgColor)
        for b in game.bombs { let p = plot(b.pos).0; g.fill(CGRect(x: p.x.rounded() - 1, y: p.y.rounded() - 1, width: 3, height: 3)) }        // bombs and the nuclear missile
        line(g, [CGPoint(x: c.x, y: c.y - 5), CGPoint(x: c.x + 4, y: c.y + 4), CGPoint(x: c.x - 4, y: c.y + 4), CGPoint(x: c.x, y: c.y - 5)], .white)
    }

    private func controls(_ g: CGContext, _ game: Game) {
        g.setLineWidth(1)
        // Power
        let t = lay.throttle, v = CGFloat(model.throttle)
        g.setFillColor(panel.cgColor); g.fill(t)
        let inner = t.insetBy(dx: 6, dy: 6), ab = CGFloat(Aircraft.abThreshold), bz = CGFloat(Aircraft.brakeZone), braking = v < bz
        let seg = 16, sh = inner.height / CGFloat(seg)
        for k in 0..<seg {
            let f = (CGFloat(k) + 0.5) / CGFloat(seg)
            let lit = f <= v || (braking && f < bz)
            let c = f < bz ? blue.withAlphaComponent(braking ? 1 : 0.35) : (lit ? (f > ab ? amber : green) : UIColor(white: 1, alpha: 0.13))
            g.setFillColor(c.cgColor)
            g.fill(CGRect(x: inner.minX, y: inner.maxY - CGFloat(k + 1) * sh + 1, width: inner.width, height: sh - 2))
        }
        if !braking { text("BRK", CGPoint(x: t.midX, y: inner.maxY - bz * inner.height / 2), .white, size: 10, align: 0.5) }
        let ky = inner.maxY - v * inner.height
        g.setFillColor(UIColor.white.cgColor); g.fill(CGRect(x: t.minX - 3, y: ky - 4, width: t.width + 6, height: 8))
        g.setStrokeColor(dim.cgColor); g.stroke(t)
        text(braking ? "BRAKE" : (v > ab ? "BURNER" : "PWR"), CGPoint(x: t.midX, y: t.minY - 10), braking ? blue : (v > ab ? amber : .white), size: 10, align: 0.5)

        if game.survival {
            let x = lay.stick.x - lay.stickR, y = 20 + topPad, best = model.board.entries.first?.score ?? 0, t = Int(game.survived)
            text(String(format: "%d:%02d", t / 60, t % 60), CGPoint(x: x, y: y), .white, size: 18)
            text("WAVE \(max(1, game.wave))", CGPoint(x: x + 62, y: y + 1), amber, size: 12)
            text("SCORE \(game.score)", CGPoint(x: x, y: y + 19), game.score > best ? green : .white, size: 12)
            if best > 0 { text("BEST \(best)", CGPoint(x: x, y: y + 34), dim, size: 10) }
        } else {
        // Fuel, with a mark at the level where it is time to head home
        let f = CGFloat(game.jet.fuel), low = game.jet.fuel < Game.lowFuel, fc = game.jet.fuel < 0.1 ? red : (low ? amber : green)
        let fr = CGRect(x: lay.stick.x - lay.stickR + 34, y: 16 + topPad, width: 112, height: 14)
        text("FUEL", CGPoint(x: fr.minX - 6, y: fr.midY), low ? fc : .white, size: 11, align: 1)
        g.setFillColor(panel.cgColor); g.fill(fr)
        if !low || Int(game.time * 3) % 2 == 0 { g.setFillColor(fc.cgColor); g.fill(CGRect(x: fr.minX + 2, y: fr.minY + 2, width: (fr.width - 4) * f, height: fr.height - 4)) }
        let mx = fr.minX + 2 + (fr.width - 4) * CGFloat(Game.lowFuel)
        line(g, [CGPoint(x: mx, y: fr.minY), CGPoint(x: mx, y: fr.maxY)], .white)
        g.setStrokeColor(dim.cgColor); g.stroke(fr)

        // Time left before each moving target arrives, most urgent first
        if game.outcome == nil {
            for (n, m) in game.movers.enumerated() {
                let c = m.left < 60 ? (m.left < 30 && Int(game.time * 4) % 2 == 0 ? UIColor.white : red) : (n == 0 ? amber : dim)
                text((game.structures[m.index].kind == .ship ? "SHIP " : "CONVOY ") + toGo(game, m.index) + " NM" + (n == 0 ? " TO GO" : ""), CGPoint(x: fr.minX, y: fr.maxY + 14 + CGFloat(n) * 16), c, size: 12)
            }
        }
        }

        let hint = model.style
        if hint == .touch {
        // Stick
        let c = lay.stick, r = lay.stickR
        g.setFillColor(panel.cgColor); g.fillEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2))
        g.setStrokeColor(dim.cgColor); g.strokeEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2))
        line(g, [CGPoint(x: c.x - r, y: c.y), CGPoint(x: c.x + r, y: c.y)], UIColor(white: 1, alpha: 0.2))
        line(g, [CGPoint(x: c.x, y: c.y - r), CGPoint(x: c.x, y: c.y + r)], UIColor(white: 1, alpha: 0.2))
        var s = model.stick
        if model.gyro && !model.stickHeld { s = [game.input.roll, game.input.pitch * (model.invert ? -1 : 1)] }
        let k = CGPoint(x: c.x + CGFloat(s.x) * r * 0.8, y: c.y + CGFloat(s.y) * r * 0.8), kr = r * 0.36
        g.setFillColor(UIColor(white: 0.92, alpha: model.stickHeld ? 0.95 : 0.65).cgColor)
        g.fillEllipse(in: CGRect(x: k.x - kr, y: k.y - kr, width: kr * 2, height: kr * 2))
        } else { legend(g, hint) }

        if hint != .touch { text(hint.map, CGPoint(x: lay.radar.x - lay.radarR + 6, y: lay.radar.y - lay.radarR + 8), dim, size: 10, align: 0.5) }
        if !game.survival {
        // Chaff
        chaffFlash = max(0, chaffFlash - 0.08)
        let q = lay.chaff, qr = lay.chaffR
        g.setFillColor((game.chaffLeft == 0 ? panel : blue.withAlphaComponent(0.5 + chaffFlash * 0.5)).cgColor)
        g.fillEllipse(in: CGRect(x: q.x - qr, y: q.y - qr, width: qr * 2, height: qr * 2))
        g.setStrokeColor(UIColor.white.withAlphaComponent(0.8).cgColor); g.strokeEllipse(in: CGRect(x: q.x - qr, y: q.y - qr, width: qr * 2, height: qr * 2))
        if hint != .touch {
            for (label, p, r) in [(hint.chaff, q, qr), (hint.bomb, lay.bomb, lay.bombR)] {
                if GameModel.isMac { text(label, CGPoint(x: p.x - r - 7, y: p.y), .white, size: 10, align: 1) }
                else { text(label, CGPoint(x: p.x, y: p.y - r - 8), .white, size: 10, align: 0.5) }
            }
        }
        let small = GameModel.isMac
        text("CHAFF", CGPoint(x: q.x, y: q.y - 6), .white, size: small ? 9 : 10, align: 0.5)
        text("x\(game.chaffLeft)", CGPoint(x: q.x, y: q.y + 7), .white, size: 11, align: 0.5)

        // Bomb release
        bombFlash = max(0, bombFlash - 0.08)
        let b = lay.bomb, br = lay.bombR, empty = game.bombsLeft == 0
        g.setFillColor((empty ? panel : red.withAlphaComponent(0.6 + bombFlash * 0.4)).cgColor)
        g.fillEllipse(in: CGRect(x: b.x - br, y: b.y - br, width: br * 2, height: br * 2))
        g.setStrokeColor(UIColor.white.withAlphaComponent(0.8).cgColor); g.strokeEllipse(in: CGRect(x: b.x - br, y: b.y - br, width: br * 2, height: br * 2))
        text(game.strikeOn ? "NUKE" : "BOMB", CGPoint(x: b.x, y: b.y - (small ? 6 : 7)), .white, size: small ? 9 : 12, align: 0.5)
        text("x\(game.bombsLeft)", CGPoint(x: b.x, y: b.y + (small ? 6 : 8)), .white, size: small ? 11 : 12, align: 0.5)

        }

        // Rudder
        if hint == .touch { for (rc, dir) in [(lay.rudderL, CGFloat(-1)), (lay.rudderR, 1)] {
            let on = model.rudder == Float(dir), c = on ? UIColor.black : .white
            g.setFillColor((on ? green : panel).cgColor); g.fill(rc)
            g.setStrokeColor(dim.cgColor); g.stroke(rc)
            g.setFillColor(c.cgColor)
            let y = rc.midY - 5
            g.addLines(between: [CGPoint(x: rc.midX + dir * 9, y: y), CGPoint(x: rc.midX - dir * 6, y: y - 7), CGPoint(x: rc.midX - dir * 6, y: y + 7)]); g.fillPath()
            text("RUD", CGPoint(x: rc.midX, y: rc.maxY - 9), c, size: 9, align: 0.5)
        } }

        for (rc, label) in [(lay.view, model.firstPerson ? "CHASE" : "PILOT"), (lay.pause, "II")] {
            g.setFillColor(panel.cgColor); g.fill(rc); g.setStrokeColor(dim.cgColor); g.stroke(rc)
            text(label, CGPoint(x: rc.midX, y: rc.midY), .white, size: 11, align: 0.5)
        }
    }

    /// Without touch controls: a small stick and rudder indicator, and the controls for the first seconds of a mission.
    private func legend(_ g: CGContext, _ s: ControlStyle) {
        let r: CGFloat = 26, c = CGPoint(x: lay.stick.x - lay.stickR + r, y: lay.stick.y + lay.stickR - r - 10)
        g.setFillColor(panel.cgColor); g.fill(CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2))
        g.setStrokeColor(dim.cgColor); g.stroke(CGRect(x: c.x - r, y: c.y - r, width: r * 2, height: r * 2))
        line(g, [CGPoint(x: c.x - r, y: c.y), CGPoint(x: c.x + r, y: c.y)], UIColor(white: 1, alpha: 0.2))
        line(g, [CGPoint(x: c.x, y: c.y - r), CGPoint(x: c.x, y: c.y + r)], UIColor(white: 1, alpha: 0.2))
        g.setFillColor(UIColor.white.cgColor)
        g.fill(CGRect(x: c.x + CGFloat(model.stick.x) * (r - 4) - 3, y: c.y + CGFloat(model.stick.y) * (r - 4) - 3, width: 6, height: 6))
        g.fill(CGRect(x: c.x + CGFloat(model.rudder) * (r - 4) - 2, y: c.y + r + 3, width: 4, height: 6))
        guard model.game.time < 14 else { return }
        let rows = [(s.steer, "FLY"), (s.power, "POWER"), (s.rudder.0 + " / " + s.rudder.1, "RUDDER"), (s.bomb, "BOMB"), (s.chaff, "CHAFF"), (s.map, "MAP RANGE"), (s.camera, "CAMERA"), (s.pause, "PAUSE")].filter { !model.game.survival || ($0.1 != "BOMB" && $0.1 != "CHAFF") }
        let x = c.x - r, top = c.y - r - 18 - CGFloat(rows.count) * 15
        g.setFillColor(panel.cgColor); g.fill(CGRect(x: x, y: top - 6, width: 168, height: CGFloat(rows.count) * 15 + 12))
        for (i, k) in rows.enumerated() {
            let y = top + CGFloat(i) * 15 + 7
            text(k.0, CGPoint(x: x + 82, y: y), .white, size: 10, align: 1); text(k.1, CGPoint(x: x + 92, y: y), green, size: 10)
        }
    }

    private func banner(_ game: Game) {
        let x = bounds.midX, blink = Int(game.time * 5) % 2 == 0
        var y: CGFloat = 92 + topPad
        if game.survival && game.countdown > 0 && game.outcome == nil {      // free flight until they may fire
            text("ENEMIES FIRE IN", CGPoint(x: x, y: 124 + topPad), .white, size: 13, align: 0.5, back: true)
            text("\(Int(game.countdown.rounded(.up)))", CGPoint(x: x, y: 158 + topPad), game.countdown < 3 ? red : amber, size: 44, align: 0.5)
        }
        if game.messageTime > 0 { text(game.message, CGPoint(x: x, y: y), .white, size: 14, align: 0.5, back: true) }
        guard game.jet.alive, game.outcome == nil else { return }
        let news = game.time - game.updatedAt
        if news < 7 && game.bombsLeft > 0 {
            let on = news > 1.6 || Int(news * 6) % 2 == 0
            if on { text("MISSION UPDATE", CGPoint(x: x, y: 96 + topPad), red, size: 24, align: 0.5, back: true) }
            if news > 0.8 { text("NEW TARGET FOUND - HEAVY SAM DEFENCES", CGPoint(x: x, y: 122 + topPad), .white, size: 13, align: 0.5, back: true) }
            if news > 1.8 { text("ONE NUCLEAR MISSILE: LOCK ON, FIRE, THEN RUN", CGPoint(x: x, y: 142 + topPad), .white, size: 13, align: 0.5, back: true) }
        }
        if game.jet.stall > 0.25 { text(game.jet.stalled ? "STALL - EASE OFF, ADD POWER" : "SLOW", CGPoint(x: x, y: bounds.height * 0.66), game.jet.stalled ? red : amber, size: 14, align: 0.5, back: true) }
        y = 62 + topPad                       // above the jet, below the heading tape
        if game.servicing { text("BOMBS \(game.bombsLeft)/\(game.fullLoad)   CHAFF \(game.chaffLeft)/\(game.chaffLoad)   REPAIR \(Int(game.jet.hp))%   FUEL \(Int(game.jet.fuel * 100))%", CGPoint(x: x, y: y), blue, size: 14, align: 0.5, back: true) }
        else if game.groundWarning() && blink { text("PULL UP", CGPoint(x: x, y: y), red, size: 20, align: 0.5, back: true) }
        else if let m = game.closestMissile {
            let d = m.pos - game.jet.pos
            let rel = (atan2f(d.x, -d.z) - game.jet.heading) * 6 / .pi
            var clock = Int(rel.rounded()) % 12; if clock <= 0 { clock += 12 }
            let n = game.inbound.count
            text(n > 1 ? "\(n) MISSILES - NEAREST \(clock) O'CLOCK" : "MISSILE \(clock) O'CLOCK", CGPoint(x: x, y: y), blink ? red : .white, size: 14, align: 0.5, back: true)
        } else if game.sams.contains(where: { $0.alive && $0.state != .search }) { text("RADAR LOCK", CGPoint(x: x, y: y), amber, size: 12, align: 0.5, back: true) }
    }
}
