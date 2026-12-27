import MetalKit
import simd

struct Camera {
    var pos = V3()
    var rot = Quat(ix: 0, iy: 0, iz: 0, r: 1)
    var tanY: Float = 0.5
    var aspect: Float = 2
    /// Normalised device coordinates of a world direction or offset, nil when behind.
    func ndc(direction d: V3) -> SIMD2<Float>? {
        let v = rot.inverse.act(d)
        guard v.z < -0.01 * max(1, length(v)) else { return nil }
        return [v.x / -v.z / (tanY * aspect), v.y / -v.z / tanY]
    }
}

private struct Frame { var vp: simd_float4x4; var light, fog, range, right, up, fwd, zenith, cam, sky: SIMD4<Float> }
private struct DrawK { var m: simd_float4x4; var tint: SIMD4<Float>; var k: SIMD4<Float> }

final class Renderer {
    static let lines = 240, sharpLines = 1440        // PS1 look; sharp follows the window up to this
    let device: MTLDevice
    private let queue: MTLCommandQueue
    private struct Pipes { let world, blend, add, sky: MTLRenderPipelineState }
    private let retroPipes, sharpPipes: Pipes       // the sharp set smooths edges with 4 samples per pixel
    private var sharp = false
    private var pipes: Pipes { sharp ? sharpPipes : retroPipes }
    private var world: MTLRenderPipelineState { pipes.world }
    private var blend: MTLRenderPipelineState { pipes.blend }
    private var add: MTLRenderPipelineState { pipes.add }
    private var sky: MTLRenderPipelineState { pipes.sky }
    private let post: MTLRenderPipelineState
    private var samples: MTLTexture?                // multisampled colour, sharp only
    private let depthOn, depthRead, depthOff: MTLDepthStencilState
    private let textures: MTLTexture
    private var color: MTLTexture?, depth: MTLTexture?
    private let ghost, doorL, doorR, jet, wingL, wingR, bomb, missile, samBase, samDead, launcher, dish, shadow, brakePanel, gear, runway, gunBase, gunBarrels: Mesh
    private var plane: Mesh
    private var chunks: [Chunk] = []
    private var structures: [(Mesh, Mesh)] = []
    private var theme = Theme()
    private var spriteBuffers: [MTLBuffer]
    private var frameIndex = 0
    private let gate = DispatchSemaphore(value: 3)
    private static let maxSprites = 12000

    init(device: MTLDevice, format: MTLPixelFormat) throws {
        self.device = device
        queue = device.makeCommandQueue()!
        let lib = try device.makeLibrary(source: shaderSource, options: nil)
        func pipe(_ v: String, _ f: String, _ fmt: MTLPixelFormat, depth: Bool, blend: Int = 0, samples: Int = 1) throws -> MTLRenderPipelineState {
            let d = MTLRenderPipelineDescriptor()
            d.vertexFunction = lib.makeFunction(name: v); d.fragmentFunction = lib.makeFunction(name: f)
            d.colorAttachments[0].pixelFormat = fmt; d.rasterSampleCount = samples
            if depth { d.depthAttachmentPixelFormat = .depth32Float }
            if blend > 0 {
                let c = d.colorAttachments[0]!
                c.isBlendingEnabled = true
                c.sourceRGBBlendFactor = .sourceAlpha; c.sourceAlphaBlendFactor = .one
                c.destinationRGBBlendFactor = blend == 2 ? .one : .oneMinusSourceAlpha; c.destinationAlphaBlendFactor = .one
            }
            return try device.makeRenderPipelineState(descriptor: d)
        }
        func set(_ n: Int) throws -> Pipes {
            Pipes(world: try pipe("worldV", "worldF", .rgba8Unorm, depth: true, samples: n),
                  blend: try pipe("worldV", "worldF", .rgba8Unorm, depth: true, blend: 1, samples: n),
                  add: try pipe("worldV", "worldF", .rgba8Unorm, depth: true, blend: 2, samples: n),
                  sky: try pipe("screenV", "skyF", .rgba8Unorm, depth: true, samples: n))
        }
        retroPipes = try set(1)
        sharpPipes = GameModel.isMac ? try set(4) : retroPipes
        post = try pipe("screenV", "postF", format, depth: false)
        func ds(_ c: MTLCompareFunction, _ w: Bool) -> MTLDepthStencilState {
            let d = MTLDepthStencilDescriptor(); d.depthCompareFunction = c; d.isDepthWriteEnabled = w
            return device.makeDepthStencilState(descriptor: d)!
        }
        depthOn = ds(.lessEqual, true); depthRead = ds(.lessEqual, false); depthOff = ds(.always, false)
        textures = makeTextures(device)
        ghost = Models.ghost().mesh(device); doorL = Models.bayDoor(-1).mesh(device); doorR = Models.bayDoor(1).mesh(device)
        jet = Models.jet().mesh(device); wingL = Models.wing(-1).mesh(device); wingR = Models.wing(1).mesh(device); bomb = Models.bomb().mesh(device); missile = Models.missile().mesh(device)
        brakePanel = Models.brakePanel().mesh(device)
        samBase = Models.samBase(false).mesh(device); samDead = Models.samBase(true).mesh(device)
        launcher = Models.samLauncher().mesh(device); dish = Models.samDish().mesh(device); gear = Models.gear().mesh(device); runway = Models.runway().mesh(device)
        gunBase = Models.gunBase().mesh(device); gunBarrels = Models.gunBarrels().mesh(device)
        plane = Renderer.plane(.water, device)
        var sh = Builder()
        sh.tri([0, 0, -8], [-5, 0, 4], [5, 0, 4], V3(), .plain); sh.tri([0, 0, 2], [-3, 0, 8], [3, 0, 8], V3(), .plain)
        shadow = sh.mesh(device)
        spriteBuffers = (0..<3).map { _ in device.makeBuffer(length: Renderer.maxSprites * 6 * MemoryLayout<Vertex>.stride)! }
    }

    private static func plane(_ t: Tex, _ d: MTLDevice) -> Mesh {
        var s = Builder()
        let q: Float = 400, n = 30
        for j in -n..<n { for i in -n..<n {
            let a = V3(Float(i) * q, 0, Float(j) * q)
            s.quad(a, a + V3(q, 0, 0), a + V3(q, 0, q), a + V3(0, 0, q), [1, 1, 1], t, rep: t == .water ? [2, 2] : [6, 6], out: [0, 1, 0])
        } }
        return s.mesh(d)
    }

    private var roads: Mesh?
    func load(_ g: Game) {
        theme = Theme.make(g.stage)
        plane = Renderer.plane(theme.plane, device)
        let lanes = g.stage.map == .ocean ? [] : g.structures.filter(\.primary).compactMap(\.route?.lane)
        chunks = buildTerrain(g.terrain, theme, device, base: g.survival ? V3(1e6, 0, 0) : g.targetCenter, sams: g.sams.map(\.pos), depots: g.structures.compactMap(\.route?.end), lanes: lanes)
        let paved = buildRoads(g.terrain, theme, lanes)
        roads = paved.v.isEmpty ? nil : paved.mesh(device)
        structures = g.structures.map { (Models.structure($0).mesh(device), Models.rubble($0).mesh(device)) }
    }

    func draw(_ g: Game, _ cam: Camera, firstPerson: Bool, dither: Bool, wobble: Bool, sharp: Bool = false, replay: (log: FlightLog, t: Float, linger: Float)? = nil, to view: MTKView) {
        guard let pass = view.currentRenderPassDescriptor, let drawable = view.currentDrawable else { return }
        let h = sharp ? min(Renderer.sharpLines, max(Renderer.lines, Int(view.drawableSize.height))) : Renderer.lines, w = max(1, Int((Float(h) * cam.aspect).rounded()))
        self.sharp = sharp
        if (samples != nil) != sharp || color?.width != w || color?.height != h {
            let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .rgba8Unorm, width: w, height: h, mipmapped: false)
            d.usage = [.renderTarget, .shaderRead]; d.storageMode = .private
            color = device.makeTexture(descriptor: d)
            d.usage = .renderTarget
            if sharp { d.textureType = .type2DMultisample; d.sampleCount = 4 }
            samples = sharp ? device.makeTexture(descriptor: d) : nil
            d.pixelFormat = .depth32Float
            depth = device.makeTexture(descriptor: d)
        }
        gate.wait()
        let cb = queue.makeCommandBuffer()!
        cb.addCompletedHandler { [gate] _ in gate.signal() }
        frameIndex = (frameIndex + 1) % 3
        var f = scene(cb, g, cam, firstPerson: firstPerson, dither: dither && !sharp, wobble: wobble && !sharp, replay: replay, color!, depth!)

        let p = cb.makeRenderCommandEncoder(descriptor: pass)!
        p.setRenderPipelineState(post)
        p.setFragmentBytes(&f, length: MemoryLayout<Frame>.stride, index: 1)
        p.setFragmentTexture(color, index: 0)
        p.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        p.endEncoding()
        cb.present(drawable)
        cb.commit()
    }

    /// Encodes the whole world as seen from `cam` into a low-res colour texture.
    private func scene(_ cb: MTLCommandBuffer, _ g: Game, _ cam: Camera, firstPerson: Bool, dither: Bool, wobble: Bool,
                       replay: (log: FlightLog, t: Float, linger: Float)?, _ color: MTLTexture, _ depth: MTLTexture) -> Frame {
        let w = color.width, h = color.height
        // Lightning: a double flicker every so often during storms.
        let cycle = (g.time + 3).truncatingRemainder(dividingBy: 11.3)
        let bolt: Float = theme.storm ? (replay == nil ? Game.lightning(g.time) : 0) : theme.rain && replay == nil && (cycle < 0.09 || (cycle > 0.16 && cycle < 0.3)) ? 1 : 0
        let near: Float = replay == nil ? 1.5 : 20, far: Float = replay == nil ? 16000 : 90000
        // The replay map is seen from far above, so haze moves out and night is brightened.
        let fogStart = replay == nil ? theme.fogStart : 45000, fogEnd = replay == nil ? theme.fogEnd : 90000
        let proj = simd_float4x4(columns: ([1 / (cam.tanY * cam.aspect), 0, 0, 0], [0, 1 / cam.tanY, 0, 0],
                                           [0, 0, far / (near - far), -1], [0, 0, near * far / (near - far), 0]))
        let right = cam.rot.act([1, 0, 0]), up = cam.rot.act([0, 1, 0]), fwd = cam.rot.act([0, 0, -1])
        func v4(_ v: V3, _ w: Float) -> SIMD4<Float> { [v.x, v.y, v.z, w] }
        var f = Frame(vp: proj * simd_float4x4(cam.rot.inverse), light: v4(theme.sun, dither ? 1 : 0), fog: v4(theme.fog + (theme.storm ? V3(0.4, 0.44, 0.58) : V3(repeating: 0.35)) * bolt, wobble ? 1 : 0),
                      range: [fogStart, fogEnd, Float(w), Float(h)], right: v4(right, cam.tanY * cam.aspect), up: v4(up, cam.tanY),
                      fwd: v4(fwd, g.time), zenith: v4(theme.zenith, sharp ? 1 : 0), cam: v4(cam.pos, replay == nil ? (g.flash > 0.02 ? -min(1, g.flash * 1.3) : g.hitFlash) : 0),
                      sky: [theme.cover, theme.stars, theme.glow, (replay == nil ? theme.light : max(theme.light, 0.95)) + bolt * 0.9])

        let rp = MTLRenderPassDescriptor()
        rp.colorAttachments[0].texture = samples ?? color; rp.colorAttachments[0].loadAction = .dontCare; rp.colorAttachments[0].storeAction = .store
        if samples != nil { rp.colorAttachments[0].resolveTexture = color; rp.colorAttachments[0].storeAction = .multisampleResolve }
        rp.depthAttachment.texture = depth; rp.depthAttachment.loadAction = .clear; rp.depthAttachment.clearDepth = 1; rp.depthAttachment.storeAction = .dontCare
        let e = cb.makeRenderCommandEncoder(descriptor: rp)!
        e.setVertexBytes(&f, length: MemoryLayout<Frame>.stride, index: 1)
        e.setFragmentBytes(&f, length: MemoryLayout<Frame>.stride, index: 1)
        e.setFragmentTexture(textures, index: 0)
        e.setRenderPipelineState(sky); e.setDepthStencilState(depthOff)
        e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)

        func put(_ m: Mesh, _ p: V3, _ r: Quat? = nil, tint: SIMD4<Float> = [1, 1, 1, 1], k: SIMD4<Float> = [1, 1, 0, 1], scale: Float = 1) {
            guard m.count > 0 else { return }
            var mat = r.map { simd_float4x4($0) } ?? matrix_identity_float4x4
            for c in 0..<3 { mat[c] *= scale }
            mat.columns.3 = v4(p - cam.pos, 1)
            var d = DrawK(m: mat, tint: tint, k: k)
            e.setVertexBuffer(m.buffer, offset: 0, index: 0)
            e.setVertexBytes(&d, length: MemoryLayout<DrawK>.stride, index: 2)
            e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: m.count)
        }
        func putJet(_ p: V3, _ r: Quat, sweep: Float, scale: Float = 1) {
            guard g.jet.kind == .striker else {
                put(ghost, p, r, scale: scale)
                if g.jet.kind == .ghost && replay == nil {      // doors swing down and out
                    for (m, s) in [(doorL, Float(-1)), (doorR, 1)] { put(m, p + r.act(V3(s * 0.64, -0.62, 0.4)), r * Quat(angle: s * g.bay * 1.75, axis: V3(0, 0, 1))) }
                }
                return
            }
            put(jet, p, r, scale: scale)
            for (m, s) in [(wingL, Float(-1)), (wingR, 1)] {
                let hinge = Models.wingPivot * V3(s, 1, 1)
                put(m, p + r.act(hinge * scale), r * Quat(angle: -s * sweep * 0.84, axis: V3(0, 1, 0)), scale: scale)
            }
        }
        e.setRenderPipelineState(world); e.setDepthStencilState(depthOn)

        // Terrain polygons are huge, so only part of the affine warp is applied to them.
        let streets = replay == nil ? theme.streets : 1
        for c in chunks {
            let d = c.center - cam.pos, dist = length(d)
            if dist - c.radius > fogEnd || dot(d, fwd) < -c.radius { continue }
            put(c.ground, V3(), tint: v4(V3(repeating: streets), 1), k: [0.3, 1, 0, 1])
            if let b = c.city { put(b, V3(), k: [0.25, theme.night ? 0.35 : 1, 0, 1]) }
            if let t = c.trees, dist - c.radius < 2600 { put(t, V3(), k: [1, 1, 0, 1]) }
        }
        let snap: Float = 400
        put(plane, V3((cam.pos.x / snap).rounded() * snap, 0, (cam.pos.z / snap).rounded() * snap), tint: v4(theme.water * streets, 1),
            k: [0.2, 1, theme.plane == .water ? (g.time * 0.02).truncatingRemainder(dividingBy: 1) : 0, 1], scale: replay == nil ? 1 : 5)

        if let r = roads {       // a decal, like the runway below
            e.setDepthStencilState(depthRead); e.setDepthBias(-24, slopeScale: -2, clamp: 0)
            put(r, V3(), k: [0.2, 1, 0, 1])
            e.setDepthBias(0, slopeScale: 0, clamp: 0); e.setDepthStencilState(depthOn)
        }
        if !g.survival && flatLength(Airbase.center - cam.pos) < fogEnd + 2000 {
            // Drawn as a decal: pulled toward the eye so the ground never shows through, and without
            // writing depth, so later layers in the mesh (paint) always land on earlier ones (asphalt).
            e.setDepthStencilState(depthRead); e.setDepthBias(-48, slopeScale: -2, clamp: 0)
            put(runway, Airbase.center, k: [0.2, 1, 0, 1])
            e.setDepthBias(0, slopeScale: 0, clamp: 0); e.setDepthStencilState(depthOn)
        }
        for (i, s) in g.structures.enumerated() {
            var at = (pos: s.pos, yaw: s.yaw), up = s.alive
            if let r = replay {
                let lost = r.log.structureLost[i] ?? .infinity
                up = r.t < lost; at = s.route == nil ? at : g.place(i, at: min(r.t, lost))
            }
            var tilt: Quat?
            if s.route != nil {         // facing along the road, nose up or down with the slope
                let f = V3(sinf(at.yaw), 0, -cosf(at.yaw)) * 8, rise = s.kind == .ship ? 0 : g.terrain.surface(at.pos + f) - g.terrain.surface(at.pos - f)
                tilt = Quat(angle: -at.yaw, axis: V3(0, 1, 0)) * Quat(angle: atan2f(rise, 16), axis: V3(1, 0, 0))
            }
            // Vehicles are tiny from the replay's height, so they grow with distance there.
            let big = replay != nil && s.half.z < 12 ? max(1, distance(at.pos, cam.pos) * 0.0016) : 1
            put(up ? structures[i].0 : structures[i].1, at.pos, tilt, k: [1, theme.storm ? 0.93 : (theme.night ? 0.55 : 1), 0, 1], scale: big)
        }
        let y = V3(0, 1, 0), x = V3(1, 0, 0)
        for (i, s) in g.guns.enumerated() where distance(s.pos, cam.pos) < 9000 {
            let up = replay.map { $0.t < $0.log.gunLost[i] ?? .infinity } ?? !s.dead
            if up { put(gunBase, s.pos); put(gunBarrels, s.muzzlePos, Camera.look(s.aim)) }
        }
        for s in g.sams where distance(s.pos, cam.pos) < 9000 {
            put(s.alive ? samBase : samDead, s.pos)
            guard s.alive else { continue }
            let yaw = Quat(angle: -s.radarYaw, axis: y)
            put(dish, s.pos + V3(13, 9, 0), yaw * Quat(angle: s.elevation * 0.6, axis: x))
            let aim = yaw * Quat(angle: s.elevation, axis: x)
            put(launcher, s.pos + V3(0, 4, 0), aim)
            for k in 0..<s.rounds { put(missile, s.pos + V3(0, 4, 0) + aim.act(V3(Float(k - 1) * 1.1, 0.35, 0)), aim) }
        }
        if let r = replay {
            if let j = r.log.sample(r.t) { putJet(j.pos, j.rot, sweep: Aircraft.sweepFor(j.speed), scale: max(1, distance(j.pos, cam.pos) * 0.0042)) }
            replaySprites(r, cam, right, up, ground: { g.terrain.surface($0) }, e)
        } else {
        for m in g.missiles { put(missile, m.pos, Quat(from: V3(0, 0, -1), to: normalize(m.vel)), scale: 1.4) }
        for b in g.bombs { put(b.nuclear ? missile : bomb, b.pos, Quat(from: V3(0, 0, -1), to: normalize(b.vel)), scale: b.nuclear ? 1.6 : 1.5) }

        if g.jet.alive {
            if !firstPerson {
                if g.jet.gear > 0.02 { put(gear, g.jet.pos + g.jet.up * (1 - g.jet.gear) * 1.5, g.jet.rot) }
                putJet(g.jet.pos, g.jet.rot, sweep: g.jet.sweep)
                if g.jet.brake > 0.03 {
                    for s in [Float(-1), 1] {
                        let hinge = Quat(angle: -0.95 * g.jet.brake, axis: V3(1, 0, 0))
                        put(brakePanel, g.jet.pos + g.jet.rot.act(V3(s * 0.55, 0.42, 4.4)), g.jet.rot * hinge)
                    }
                }
                // Two pairs in the tunnel between the engines, two under each wing glove; none on the moving wings.
                let slots: [V3] = [[2.35, -0.35, 1.9], [-2.35, -0.35, 1.9], [2.35, -0.35, -0.6], [-2.35, -0.35, -0.6], [0.42, -0.6, 3.2], [-0.42, -0.6, 3.2], [0.42, -0.6, 0], [-0.42, -0.6, 0]]
                if g.jet.kind.hasBay {
                    if g.bay > 0.1 && g.bombsLeft > 0 { put(g.strikeOn ? missile : bomb, g.jet.pos + g.jet.rot.act([0, -0.5 - g.bay * 0.35, 0.4]), g.jet.rot, scale: g.strikeOn ? 0.75 : 1) }
                } else if g.strikeOn { if g.bombsLeft > 0 { put(missile, g.jet.pos + g.jet.rot.act([0, -0.95, 1.2]), g.jet.rot, scale: 1.25) } }
                else { for k in 0..<min(g.bombsLeft, slots.count) { put(bomb, g.jet.pos + g.jet.rot.act(slots[k]), g.jet.rot) } }
            }
            let ground = g.terrain.surface(g.jet.pos), agl = g.jet.pos.y - ground
            if agl < 600 && !g.attract {
                e.setRenderPipelineState(blend); e.setDepthStencilState(depthRead)
                let n = g.terrain.normal(g.jet.pos.x, g.jet.pos.z)
                put(shadow, V3(g.jet.pos.x, ground + 1 + agl * 0.004, g.jet.pos.z), Quat(from: y, to: n) * Quat(angle: -g.jet.heading, axis: y),
                    tint: [1, 1, 1, 0.5 * (1 - agl / 700)], k: [0, 0, 0, 0], scale: 1 + agl * 0.002)
            }
        }
        sprites(g, cam, right, up, firstPerson, e, put)
        }
        e.endEncoding()
        return f
    }

    private func v4s1(_ x: Float) -> SIMD4<Float> { [x, x, x, x] }

    /// The cloud, worked out from its age alone: a fireball that climbs, a rolling cap and the stem under it.
    private func mushroom(_ s: Shock, _ now: Float, _ cam: Camera, _ smoke: inout [(Float, V3, Float, SIMD4<Float>)], _ fire: inout [(V3, Float, SIMD4<Float>, Tex)]) {
        let t = now - s.born, fade = clamp(1 - (t - 70) / 40, 0, 1)
        guard fade > 0 else { return }
        let rise = 1 - expf(-t / 11), top = 160 + 1900 * rise, cap = 260 + 620 * rise, heat = expf(-t / 5)
        var r = RNG(4711)
        func add(_ o: V3, _ size: Float, _ hot: Float) {
            let p = s.pos + o, glow = clamp(hot * heat * 1.6, 0, 1), shade = 0.5 + 0.25 * clamp(o.y / max(top, 1), 0, 1) + r.f(-0.06, 0.06)
            smoke.append((distance(p, cam.pos), p, size, SIMD4(simd_mix(V3(shade, shade * 0.93, shade * 0.86), V3(1, 0.55, 0.2), V3(repeating: glow)), 0.9 * fade)))
            if glow > 0.04 { fire.append((p, size * 1.05, [1, 0.62, 0.28, glow * 0.75], .fire)) }
        }
        for k in 0..<46 {               // cap: puffs rolling outward and under
            let a = r.f(0, 2 * .pi), roll = r.f(0, 2 * .pi) + t * 0.35, ring = cap * 0.62
            let out = ring * (k < 14 ? r.f(0, 0.7) : 1) + cosf(roll) * cap * 0.3
            add(V3(cosf(a) * out, top + sinf(roll) * cap * 0.3 + (k < 14 ? cap * 0.2 : 0), sinf(a) * out), cap * r.f(0.3, 0.44), 1)
        }
        for k in 0..<22 {               // stem
            let f = Float(k) / 22, a = r.f(0, 2 * .pi), w = cap * (0.16 + 0.12 * powf(1 - f, 3))
            add(V3(cosf(a) * w * 0.5, top * f, sinf(a) * w * 0.5), w * r.f(1, 1.4), 0.7)
        }
        for _ in 0..<20 {               // dust boiling up around the foot
            let a = r.f(0, 2 * .pi), d = (300 + 900 * rise) * r.f(0.4, 1)
            add(V3(cosf(a) * d, 60 + 40 * rise, sinf(a) * d), 170 + 130 * rise, 0.4)
        }
        if t < 6 { fire.append((s.pos + V3(0, top * 0.7, 0), 1500 * expf(-t / 1.6), [1, 0.9, 0.7, 1], .fire)) }
    }
    private func v4s(_ x: Float) -> SIMD4<Float> { [x, x, x, 1] }

    /// Rain streaks in a box that wraps around the camera, slanted by the jet's own speed.
    private func rain(_ cam: Camera, _ g: Game, _ r: V3, _ n: inout Int, _ out: UnsafeMutablePointer<Vertex>) {
        let box: Float = 44, fall = V3(4, -38, 0)
        let motion = fall - (g.jet.alive ? g.jet.vel : V3())
        let streak = normalize(motion) * min(5, 1 + length(motion) * 0.014)
        func wrap(_ x: Float) -> Float { let m = x.truncatingRemainder(dividingBy: box); return (m < 0 ? m + box : m) - box / 2 }
        var seed = RNG(99)
        for _ in 0..<240 {
            let o = V3(seed.f(0, box), seed.f(0, box), seed.f(0, box)) + fall * g.time - cam.pos
            let p = V3(wrap(o.x), wrap(o.y), wrap(o.z)), d = length(p)
            guard d > 3, n + 6 <= Renderer.maxSprites * 6 else { continue }
            let side = cross(streak, p), l = length(side); guard l > 1e-3 else { continue }
            let w = side / l * max(0.012, d * 0.0024), z = V3(0, 1, 0), uv = SIMD2<Float>(), c = SIMD4<Float>(0.8, 0.87, 0.95, 0.4)
            let v = [Vertex(p - w, z, uv, c, .plain), Vertex(p + w, z, uv, c, .plain), Vertex(p + streak + w, z, uv, c, .plain), Vertex(p + streak - w, z, uv, c, .plain)]
            for i in [0, 1, 2, 0, 2, 3] { out[n] = v[i]; n += 1 }
        }
    }

    /// Flight paths, weapon tracks and explosions up to time `t`, for the replay map.
    private func replaySprites(_ r: (log: FlightLog, t: Float, linger: Float), _ cam: Camera, _ right: V3, _ up: V3, ground: (V3) -> Float, _ e: MTLRenderCommandEncoder) {
        let buf = spriteBuffers[frameIndex], out = buf.contents().bindMemory(to: Vertex.self, capacity: Renderer.maxSprites * 6)
        var n = 0
        let z = V3(0, 1, 0), o = SIMD2<Float>()
        func four(_ a: V3, _ b: V3, _ c: V3, _ d: V3, _ k: SIMD4<Float>, _ t: Tex = .plain, _ uv: [SIMD2<Float>]? = nil) {
            guard n + 6 <= Renderer.maxSprites * 6 else { return }
            let v = [Vertex(a, z, uv?[0] ?? o, k, t), Vertex(b, z, uv?[1] ?? o, k, t), Vertex(c, z, uv?[2] ?? o, k, t), Vertex(d, z, uv?[3] ?? o, k, t)]
            for i in [0, 1, 2, 0, 2, 3] { out[n] = v[i]; n += 1 }
        }
        func ribbon(_ pts: [V3], _ width: Float, _ c: SIMD4<Float>) {
            for i in 1..<max(1, pts.count) {
                let a = pts[i - 1] - cam.pos, b = pts[i] - cam.pos, s = cross(b - a, a), l = length(s)
                guard l > 1e-3 else { continue }
                let u = s / l
                four(a - u * length(a) * width, a + u * length(a) * width, b + u * length(b) * width, b - u * length(b) * width, c)
            }
        }
        // Nuclear blast: a see-through ball, brightest at its rim, growing to the edge of the deadly zone.
        if let b = r.log.fireball(r.t, linger: r.linger) {
            let c = b.pos - cam.pos, rows = 20, cols = 48, left = 1 - b.fade
            func ball(_ i: Int, _ k: Int) -> (V3, SIMD4<Float>) {
                let a = Float(i) / Float(rows) * .pi, h = Float(k % cols) / Float(cols) * 2 * .pi
                let u = V3(sinf(a) * cosf(h), cosf(a), sinf(a) * sinf(h)), p = c + u * b.radius
                let rim = 1 - abs(dot(u, p / max(length(p), 1)))
                return (p, [1, 0.62 + 0.3 * rim, 0.3 + 0.45 * rim, (0.13 + 0.5 * rim * rim * rim) * left])
            }
            for i in 0..<rows { for k in 0..<cols where n + 6 <= Renderer.maxSprites * 6 {
                let q = [ball(i, k), ball(i, k + 1), ball(i + 1, k + 1), ball(i + 1, k)]
                for j in [0, 1, 2, 0, 2, 3] { out[n] = Vertex(q[j].0, z, o, q[j].1, .plain); n += 1 }
            } }
            // Where it meets the ground.
            let ring = (0...96).map { k -> V3 in
                let h = Float(k) / 96 * 2 * .pi, d = b.radius
                let x = b.pos.x + cosf(h) * d, w = b.pos.z + sinf(h) * d
                return V3(x, ground(V3(x, 0, w)) + 40, w)
            }
            ribbon(ring, 0.0022, [1, 0.95, 0.8, 0.9 * left])
        }
        // Jet: a bright line with a faint curtain down to sea level, so height reads from any angle.
        let last = min(Int(r.t / FlightLog.jetStep), r.log.jet.count - 1)
        if last > 0 {
            let step = max(2, last / 1300)
            var path = stride(from: 0, to: last, by: step).map { r.log.jet[$0].pos }
            if let j = r.log.sample(r.t) { path.append(j.pos) }
            for i in 1..<path.count {
                let a = path[i - 1] - cam.pos, b = path[i] - cam.pos
                four(a, b, V3(b.x, -cam.pos.y, b.z), V3(a.x, -cam.pos.y, a.z), [0.35, 0.8, 1, 0.13])
            }
            ribbon(path, 0.0026, [0.45, 0.9, 1, 1])
        }
        let shown = r.log.tracks.filter { $0.born <= r.t }
        let thin = max(1, shown.reduce(0) { $0 + $1.points.count } / 4500 + 1)
        for k in shown {
            let count = min(k.points.count, Int((r.t - k.born) / FlightLog.trackStep) + 1)
            var pts = stride(from: 0, to: count, by: thin).map { k.points[$0] }
            if let e = k.end, e <= r.t { pts.append(k.points[k.points.count - 1]) } else if let p = k.pos(r.t) { pts.append(p) }
            let flying = r.t <= k.end ?? .infinity
            let c: SIMD4<Float> = k.kind == .bomb ? [1, 0.9, 0.2, flying ? 1 : 0.7] : (flying || k.hit ? [1, 0.25, 0.15, 1] : [1, 0.75, 0.65, 0.5])
            ribbon(pts, flying || k.hit ? 0.002 : 0.0014, c)
        }
        let split = n
        for b in r.log.blasts where b.t <= r.t && r.t - b.t < r.linger {
            let q = b.pos - cam.pos, f = (r.t - b.t) / r.linger, big: Float = b.size > 20 ? 0.03 : (b.size > 8 ? 0.013 : 0.007)
            let s = max(b.size, length(q) * big) * (0.5 + f), a = right * s, u = up * s
            four(q - a + u, q + a + u, q + a - u, q - a - u, [1, 0.75, 0.4, 1 - f], .fire, [[0, 0], [1, 0], [1, 1], [0, 1]])
        }
        for s in r.log.gunfire(r.t) where n + 6 <= Renderer.maxSprites * 6 && s.pos.y > ground(s.pos) {      // longer streaks when it plays faster
            let q = s.pos - cam.pos, back = q - s.vel * min(s.age, 0.045 * r.linger), side = cross(back - q, q), l = length(side)
            guard l > 1e-3 else { continue }
            let w = side / l * 0.0011
            four(q - w * length(q), q + w * length(q), back + w * length(back), back - w * length(back), s.orange ? [1, 0.55, 0.12, 1] : [1, 0.9, 0.35, 1])
        }
        guard n > 0 else { return }
        var d = DrawK(m: matrix_identity_float4x4, tint: [1, 1, 1, 1], k: [0, 0, 0, 0])
        e.setDepthStencilState(depthRead)
        e.setVertexBuffer(buf, offset: 0, index: 0)
        e.setVertexBytes(&d, length: MemoryLayout<DrawK>.stride, index: 2)
        if split > 0 { e.setRenderPipelineState(blend); e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: split) }
        if n > split { e.setRenderPipelineState(add); e.drawPrimitives(type: .triangle, vertexStart: split, vertexCount: n - split) }
    }

    private func sprites(_ g: Game, _ cam: Camera, _ r: V3, _ u: V3, _ fp: Bool, _ e: MTLRenderCommandEncoder,
                         _ put: (Mesh, V3, Quat?, SIMD4<Float>, SIMD4<Float>, Float) -> Void) {
        var smoke: [(Float, V3, Float, SIMD4<Float>)] = [], fire: [(V3, Float, SIMD4<Float>, Tex)] = []
        for p in g.particles {
            let f = p.life / p.maxLife
            var c = p.color
            switch p.look {
            case .smoke:
                // At least about a pixel wide, so distant contrails stay unbroken.
                let d = distance(p.pos, cam.pos)
                c.w *= min(1, f * 1.6); smoke.append((d, p.pos, max(p.size, d * 0.0042), c))
            case .fire: c.w = min(1, f * 1.5); fire.append((p.pos, p.size, c, .fire))
            case .spark: c.w = f; fire.append((p.pos, p.size, c, .plain))
            }
        }
        var tracers: [(V3, V3, V3, SIMD4<Float>)] = []
        let flick = 0.85 + 0.3 * abs(sinf(g.time * 47))
        for m in g.missiles where m.burning {
            // Never smaller than a couple of pixels, so launches stay visible at long range.
            let s = max(2.4, distance(m.pos, cam.pos) * 0.007) * flick
            fire.append((m.pos - normalize(m.vel) * 4.5, s, [1, 0.8, 0.45, 1], .fire))
        }
        for b in g.bombs where b.nuclear && b.age > 0.45 {
            fire.append((b.pos - normalize(b.vel) * 5.5, max(3.4, distance(b.pos, cam.pos) * 0.009) * flick, [1, 0.85, 0.55, 1], .fire))
        }
        if g.jet.alive && !fp {
            let ab = g.jet.afterburner, back = -g.jet.fwd, kind = g.jet.kind, tail = g.jet.pos + back * (kind == .ghost ? 8.5 : 8.1)
            for s in [Float(-1), 1] {
                let noz = tail + g.jet.right * (s * (kind == .ghost ? 0.75 : 1.45)) + g.jet.up * (kind == .ghost ? 0.04 : -0.16)
                if ab { for k in 0..<5 { fire.append((noz + back * Float(k) * 0.95, (0.68 - Float(k) * 0.1) * flick, [1, 0.62, 0.35, 1], .fire)) } }
                else { fire.append((noz, 0.4, [1, 0.35, 0.15, 0.3 + g.jet.engine * 0.6], .fire)) }
            }
        }
        // Gun tracers: thin bright lines, never thinner than about a pixel.
        for t in g.rounds {
            let q = t.pos - cam.pos, back = q - t.vel * min(t.age, 0.05)
            let side = cross(back - q, q), l = length(side)
            guard l > 1e-3 else { continue }
            tracers.append((q, back, side / l * 0.0019, t.orange ? [1, 0.5, 0.1, 1] : [1, 0.9, 0.3, 1]))
        }
        // The bolt itself: a jagged line from the cloud to the ground, somewhere ahead or to the side.
        if theme.storm, let s = g.bolt, Game.lightning(g.time) > 0.1 {
            var k = RNG(s.id * 977 + 3); for _ in 0..<6 { _ = k.next() }
            var p = s.top
            let ground = g.terrain.surface(p), c = SIMD4<Float>(0.8, 0.86, 1, Game.lightning(g.time))
            func seg(_ from: V3, _ to: V3, _ w: Float) {
                let x = from - cam.pos, y = to - cam.pos, side = cross(y - x, x), l = length(side)
                if l > 1e-3 { tracers.append((x, y, side / l * w, c)) }
            }
            while p.y > ground {
                let q = V3(p.x + k.f(-150, 150), p.y - k.f(90, 220), p.z + k.f(-150, 150))
                seg(p, q, 0.0045)
                if k.f() < 0.35 { var m = q; for _ in 0..<3 { let e = m + V3(k.f(-220, 220), -k.f(60, 160), k.f(-220, 220)); seg(m, e, 0.0022); m = e } }
                p = q
            }
        }
        // Runway edge lights, plus green lights leading in at both ends.
        let toBase = flatLength(Airbase.center - cam.pos)
        if !g.survival && toBase < min(9000, theme.fogEnd) {
            func lamp(_ x: Float, _ z: Float, _ c: SIMD4<Float>) {
                let p = Airbase.center + V3(x, 1.4, z)
                fire.append((p, max(0.5, distance(p, cam.pos) * 0.0016), c, .plain))
            }
            for k in 0...20 { for s in [Float(-1), 1] { lamp(s * (Airbase.runwayHalfWidth + 3), -Airbase.halfLength + Float(k) * 140, [1, 0.8, 0.4, 0.9]) } }
            for e in [Float(-1), 1] { for k in 0..<5 { lamp(Float(k - 2) * 12, e * (Airbase.halfLength + 6), [0.3, 1, 0.45, 0.95]) } }
        }
        for s in g.shocks where s.nuclear { mushroom(s, g.time, cam, &smoke, &fire) }
        smoke.sort { $0.0 > $1.0 }
        let buf = spriteBuffers[frameIndex]
        let out = buf.contents().bindMemory(to: Vertex.self, capacity: Renderer.maxSprites * 6)
        var n = 0
        func quad(_ p: V3, _ s: Float, _ c: SIMD4<Float>, _ t: Tex) {
            guard n + 6 <= Renderer.maxSprites * 6 else { return }
            let q = p - cam.pos, a = r * s, b = u * s, z = V3(0, 1, 0)
            let v = [Vertex(q - a + b, z, [0, 0], c, t), Vertex(q + a + b, z, [1, 0], c, t), Vertex(q + a - b, z, [1, 1], c, t), Vertex(q - a - b, z, [0, 1], c, t)]
            for i in [0, 1, 2, 0, 2, 3] { out[n] = v[i]; n += 1 }
        }
        // Shockwaves: dust racing outward over the ground, under a low wall of it.
        for s in g.shocks where g.time - s.born < s.life {
            let age = (g.time - s.born) / s.life, R = s.radius(g.time), fade = powf(1 - age, s.nuclear ? 0.5 : 1.2)
            let parts = s.nuclear ? 96 : 40, wide = s.nuclear ? min(R * 0.35, 900) : max(6, R * 0.4), wall: Float = s.nuclear ? 190 : 9
            let dust = SIMD4<Float>(0.93, 0.88, 0.78, (s.nuclear ? 0.95 : 0.85) * fade), none = SIMD4<Float>(dust.x, dust.y, dust.z, 0)
            func at(_ k: Int, _ r: Float, _ up: Float) -> V3 {
                let a = Float(k % parts) / Float(parts) * 2 * .pi, x = s.pos.x + cosf(a) * r, z = s.pos.z + sinf(a) * r
                return V3(x, g.terrain.surface(x, z) + 1.5 + up, z) - cam.pos
            }
            func strip(_ r0: Float, _ u0: Float, _ c0: SIMD4<Float>, _ r1: Float, _ u1: Float, _ c1: SIMD4<Float>) {
                let z = V3(0, 1, 0), o = SIMD2<Float>()
                var a = at(0, r0, u0), b = at(0, r1, u1)
                for k in 1...parts where n + 6 <= Renderer.maxSprites * 6 {
                    let c = at(k, r0, u0), d = at(k, r1, u1)
                    let v = [Vertex(a, z, o, c0, .plain), Vertex(b, z, o, c1, .plain), Vertex(d, z, o, c1, .plain), Vertex(c, z, o, c0, .plain)]
                    for i in [0, 1, 2, 0, 2, 3] { out[n] = v[i]; n += 1 }
                    a = c; b = d
                }
            }
            for k in 0..<3 {
                let f = Float(k) / 3, h = Float(k + 1) / 3
                strip(R - wide * (1 - f), 0, simd_mix(none, dust, v4s1(f)), R - wide * (1 - h), 0, simd_mix(none, dust, v4s1(h)))
            }
            strip(R, 0, dust, R + wall * 0.3, wall, none)
        }
        // Contrails: one continuous camera-facing ribbon per missile.
        for t in g.trails {
            var pts = t.points; if let h = t.head { pts.append(h) }
            guard pts.count > 1 else { continue }
            var prev: (V3, V3, SIMD4<Float>)?
            for i in pts.indices {
                let p = pts[i], q = p.pos - cam.pos
                let side = cross(pts[min(i + 1, pts.count - 1)].pos - pts[max(i - 1, 0)].pos, q), l = length(side)
                guard l > 1e-3 else { continue }
                let age = g.time - p.born, f = clamp(1 - age / Trail.life, 0, 1)
                let w = side / l * max(0.9 + age * 0.22, length(q) * 0.0026)
                let c = SIMD4<Float>(1, 1, 1, min(1, f * 1.5) * 0.92 * p.strength)
                if let (a, b, k) = prev, n + 6 <= Renderer.maxSprites * 6 {
                    let z = V3(0, 1, 0), o = SIMD2<Float>()
                    let v = [Vertex(a, z, o, k, .plain), Vertex(b, z, o, k, .plain), Vertex(q + w, z, o, c, .plain), Vertex(q - w, z, o, c, .plain)]
                    for j in [0, 1, 2, 1, 2, 3] { out[n] = v[j]; n += 1 }
                }
                prev = (q + w, q - w, c)
            }
        }
        for s in smoke { quad(s.1, s.2, s.3, .smoke) }
        if theme.rain { rain(cam, g, r, &n, out) }
        let split = n
        for s in fire { quad(s.0, s.1, s.2, s.3) }
        for (a, b, w, c) in tracers where n + 6 <= Renderer.maxSprites * 6 {
            let wa = w * length(a), wb = w * length(b)      // the same thin width on screen, near or far
            let z = V3(0, 1, 0), o = SIMD2<Float>()
            let v = [Vertex(a - wa, z, o, c, .plain), Vertex(a + wa, z, o, c, .plain), Vertex(b + wb, z, o, c, .plain), Vertex(b - wb, z, o, c, .plain)]
            for i in [0, 1, 2, 0, 2, 3] { out[n] = v[i]; n += 1 }
        }
        guard n > 0 else { return }
        var d = DrawK(m: matrix_identity_float4x4, tint: v4s(theme.storm ? 0.13 + 0.85 * Game.lightning(g.time) : theme.night ? 0.5 : (theme.rain ? 0.85 : 1)), k: [0, 0, 0, theme.fogEnd < 7000 ? 0.7 : 0.3])   // light haze only, so contrails stand out
        e.setDepthStencilState(depthRead)
        e.setVertexBuffer(buf, offset: 0, index: 0)
        if split > 0 {
            e.setVertexBytes(&d, length: MemoryLayout<DrawK>.stride, index: 2)
            e.setRenderPipelineState(blend); e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: split)
        }
        if n > split {
            d.k.w = 0; d.tint = [1, 1, 1, 1]
            e.setVertexBytes(&d, length: MemoryLayout<DrawK>.stride, index: 2)
            e.setRenderPipelineState(add); e.drawPrimitives(type: .triangle, vertexStart: split, vertexCount: n - split)
        }
    }
}
