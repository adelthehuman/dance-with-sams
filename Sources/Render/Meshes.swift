import Metal
import simd

struct Vertex {
    var px, py, pz, nx, ny, nz, u, v, r, g, b, a, layer: Float
    init(_ p: V3, _ n: V3, _ uv: SIMD2<Float>, _ c: SIMD4<Float>, _ t: Tex) {
        px = p.x; py = p.y; pz = p.z; nx = n.x; ny = n.y; nz = n.z
        u = uv.x; v = uv.y; r = c.x; g = c.y; b = c.z; a = c.w; layer = t.rawValue
    }
}

struct Mesh { let buffer: MTLBuffer; let count: Int }

/// Flat-shaded polygon builder.
struct Builder {
    var v: [Vertex] = []

    mutating func tri(_ a: V3, _ b: V3, _ c: V3, _ col: V3, _ t: Tex, uv: [SIMD2<Float>] = [[0, 0], [1, 0], [1, 1]], out: V3? = nil) {
        var n = cross(b - a, c - a)
        let l = length(n); guard l > 1e-7 else { return }
        n /= l
        if let o = out, dot(n, o) < 0 { n = -n }
        let k = SIMD4<Float>(col.x, col.y, col.z, 1)
        v.append(Vertex(a, n, uv[0], k, t)); v.append(Vertex(b, n, uv[1], k, t)); v.append(Vertex(c, n, uv[2], k, t))
    }
    mutating func quad(_ a: V3, _ b: V3, _ c: V3, _ d: V3, _ col: V3, _ t: Tex, rep: SIMD2<Float> = [1, 1], out: V3? = nil) {
        tri(a, b, c, col, t, uv: [[0, 0], [rep.x, 0], rep], out: out)
        tri(a, c, d, col, t, uv: [[0, 0], rep, [0, rep.y]], out: out)
    }
    /// `tile` is metres per texture repeat.
    mutating func box(_ c: V3, _ h: V3, _ col: V3, _ t: Tex, top: Tex? = nil, lid: V3? = nil, tile: Float = 8, rot: Quat? = nil) {
        func p(_ x: Float, _ y: Float, _ z: Float) -> V3 { let o = V3(x, y, z) * h; return c + (rot?.act(o) ?? o) }
        func d(_ o: V3) -> V3 { rot?.act(o) ?? o }
        let s = h * 2 / tile
        quad(p(-1, 1, 1), p(1, 1, 1), p(1, -1, 1), p(-1, -1, 1), col, t, rep: [s.x, s.y], out: d([0, 0, 1]))
        quad(p(-1, 1, -1), p(1, 1, -1), p(1, -1, -1), p(-1, -1, -1), col, t, rep: [s.x, s.y], out: d([0, 0, -1]))
        quad(p(-1, 1, -1), p(-1, 1, 1), p(-1, -1, 1), p(-1, -1, -1), col, t, rep: [s.z, s.y], out: d([-1, 0, 0]))
        quad(p(1, 1, -1), p(1, 1, 1), p(1, -1, 1), p(1, -1, -1), col, t, rep: [s.z, s.y], out: d([1, 0, 0]))
        quad(p(-1, 1, -1), p(1, 1, -1), p(1, 1, 1), p(-1, 1, 1), lid ?? col, top ?? t, rep: [s.x, s.z], out: d([0, 1, 0]))
        quad(p(-1, -1, -1), p(1, -1, -1), p(1, -1, 1), p(-1, -1, 1), col, t, rep: [s.x, s.z], out: d([0, -1, 0]))
    }
    /// Skin through elliptical rings (z, half width, half height, y offset).
    mutating func loft(_ rings: [SIMD4<Float>], _ n: Int, _ col: V3, _ t: Tex, x: Float = 0, cap: V3? = nil) {
        func p(_ r: SIMD4<Float>, _ k: Int) -> V3 {
            let a = (Float(k) + 0.5) / Float(n) * 2 * .pi
            return V3(x + sinf(a) * r.y, r.w + cosf(a) * r.z, r.x)
        }
        for i in 0..<(rings.count - 1) { for k in 0..<n {
            let a = p(rings[i], k), b = p(rings[i], k + 1), c = p(rings[i + 1], k + 1), d = p(rings[i + 1], k)
            let mid = (a + b + c + d) / 4
            quad(a, b, c, d, col, t, rep: [0.5, abs(rings[i + 1].x - rings[i].x) / 5], out: mid - V3(x, (rings[i].w + rings[i + 1].w) / 2, mid.z))
        } }
        if let cc = cap, let r = rings.last {
            for k in 0..<n { tri(V3(x, r.w, r.x), p(r, k), p(r, k + 1), cc, .plain, out: [0, 0, 1]) }
        }
    }
    /// Thin two-sided plate.
    mutating func plate(_ a: V3, _ b: V3, _ c: V3, _ d: V3, _ th: Float, _ col: V3, _ t: Tex) {
        let n = normalize(cross(c - a, d - b)) * th
        quad(a + n, b + n, c + n, d + n, col, t, out: n)
        quad(a - n, b - n, c - n, d - n, col * 0.9, t, out: -n)
    }
    func mesh(_ d: MTLDevice) -> Mesh {
        Mesh(buffer: d.makeBuffer(bytes: v, length: max(1, v.count) * MemoryLayout<Vertex>.stride)!, count: v.count)
    }
}

enum Models {
    /// Twin-tailed swing-wing fighter. The outer wings are separate meshes that turn about `wingPivot`.
    static func jet() -> Builder {
        var b = Builder()
        let grey = V3(0.62, 0.66, 0.72), dark = V3(0.42, 0.46, 0.53), black = V3(0.05, 0.05, 0.06)
        b.loft([[-9.6, 0.03, 0.03, -0.12], [-7.6, 0.4, 0.42, -0.02], [-5.6, 0.62, 0.74, 0.06], [-3, 0.74, 0.92, 0.12], [0, 0.78, 0.8, 0.14], [4, 0.6, 0.46, 0.16], [7.4, 0.42, 0.16, 0.16]], 8, grey, .camo, cap: V3(0.2, 0.2, 0.22))
        b.loft([[-7.2, 0.05, 0.05, 0.42], [-6.0, 0.4, 0.5, 0.62], [-4.3, 0.48, 0.66, 0.74], [-2.4, 0.42, 0.52, 0.74], [-0.8, 0.14, 0.14, 0.8]], 6, V3(0.16, 0.24, 0.34), .plain)
        b.box(V3(0, 0.12, 2.6), V3(1.5, 0.24, 4.4), grey, .camo, tile: 5)                    // flat deck between the engines
        for s in [Float(-1), 1] {
            b.box(V3(s * 1.45, -0.32, -0.6), V3(0.56, 0.6, 2.7), dark, .panel, tile: 3)       // intake trunk
            b.quad([s * 1.45 - 0.48, 0.2, -3.32], [s * 1.45 + 0.48, 0.2, -3.32], [s * 1.45 + 0.48, -0.86, -3.32], [s * 1.45 - 0.48, -0.86, -3.32], black, .plain, out: [0, 0, -1])
            b.loft([[1.8, 0.6, 0.64, -0.3], [5, 0.66, 0.66, -0.22], [7, 0.58, 0.58, -0.18], [8, 0.46, 0.46, -0.16]], 8, dark, .panel, x: s * 1.45, cap: V3(0.12, 0.1, 0.1))
            b.plate([s * 0.7, 0.22, -4.9], [s * 2.6, 0.16, -0.9], [s * 2.6, 0.16, 2.5], [s * 0.7, 0.22, 2.9], 0.13, grey, .camo)      // fixed glove
            b.plate([s * 1.9, -0.05, 5.1], [s * 4.4, -0.12, 7.5], [s * 4.4, -0.12, 8.6], [s * 1.9, -0.05, 8.1], 0.06, dark, .camo)
            b.plate([s * 1.45, 0.3, 3.7], [s * 1.78, 3.2, 6.6], [s * 1.78, 3.2, 7.7], [s * 1.45, 0.3, 7.5], 0.07, dark, .camo)        // twin fins
            b.plate([s * 1.5, -0.8, 4.9], [s * 1.75, -1.5, 5.7], [s * 1.75, -1.5, 6.5], [s * 1.5, -0.8, 6.7], 0.04, dark, .camo)
        }
        return b
    }
    /// Stealth fighter: flat, sharp-edged, with canted fins and nothing hung outside.
    static func ghost() -> Builder {
        var b = Builder()
        let grey = V3(0.47, 0.51, 0.57), dark = V3(0.34, 0.37, 0.43), black = V3(0.05, 0.05, 0.06)
        b.loft([[-9.4, 0.03, 0.03, 0], [-7.4, 0.55, 0.36, 0.02], [-5.4, 0.92, 0.6, 0.1], [-3, 1.3, 0.72, 0.12], [1.5, 1.9, 0.62, 0.08], [5.6, 1.75, 0.42, 0.06], [7.6, 1.5, 0.3, 0.04]], 6, grey, .panel, cap: V3(0.14, 0.13, 0.13))
        b.loft([[-7.1, 0.05, 0.05, 0.4], [-6, 0.42, 0.46, 0.56], [-4.4, 0.5, 0.6, 0.68], [-2.3, 0.2, 0.2, 0.78]], 6, V3(0.4, 0.33, 0.16), .plain)
        for s in [Float(-1), 1] {
            b.box([s * 1.5, -0.18, -1.4], [0.5, 0.5, 2.2], dark, .panel, tile: 4)
            b.quad([s * 1.02, 0.3, -3.62], [s * 1.98, 0.3, -3.62], [s * 1.98, -0.66, -3.62], [s * 1.02, -0.66, -3.62], black, .plain, out: [0, 0, -1])
            b.plate([s * 1.4, 0.05, -2.6], [s * 6.6, -0.02, 2.3], [s * 6.6, -0.02, 3.5], [s * 1.4, 0.05, 4.9], 0.1, grey, .panel)      // clipped diamond wing
            b.plate([s * 1.5, 0.02, 4.9], [s * 4.3, -0.05, 6.9], [s * 4.1, -0.05, 8.1], [s * 1.5, 0.02, 8.4], 0.07, dark, .panel)
            b.plate([s * 1.5, 0.35, 3.3], [s * 3, 2.7, 5.3], [s * 3, 2.7, 6.9], [s * 1.5, 0.35, 6.6], 0.08, dark, .panel)               // fins lean outward
            b.box([s * 0.75, 0.04, 7.7], [0.55, 0.26, 0.7], V3(0.2, 0.19, 0.19), .plain)
        }
        return b
    }
    /// One bomb bay door, hinged along x = 0; `s` is the side it hangs on.
    static func bayDoor(_ s: Float) -> Builder {
        var b = Builder()
        b.plate([0, 0, -2.2], [-s * 0.62, 0, -2], [-s * 0.62, 0, 2], [0, 0, 2.2], 0.03, V3(0.8, 0.8, 0.78), .panel)
        return b
    }
    static let wingPivot = V3(2.1, 0.16, 0.7)
    /// Outer wing at its widest spread, relative to the pivot. `s` is +1 for the right wing.
    static func wing(_ s: Float) -> Builder {
        var b = Builder()
        b.plate([0, 0, -1.25], [s * 6.2, -0.06, 0.95], [s * 6.2, -0.06, 1.95], [0, 0, 1.75], 0.08, V3(0.6, 0.64, 0.7), .camo)
        return b
    }
    static func brakePanel() -> Builder {
        var b = Builder()
        b.plate([-0.55, 0, 0], [0.55, 0, 0], [0.45, 0, 2], [-0.45, 0, 2], 0.05, V3(0.75, 0.3, 0.24), .panel)
        return b
    }
    static func bomb() -> Builder {
        var b = Builder()
        b.loft([[-1.3, 0.03, 0.03, 0], [-0.8, 0.22, 0.22, 0], [0.4, 0.22, 0.22, 0], [1.2, 0.08, 0.08, 0]], 6, V3(0.32, 0.38, 0.24), .plain)
        b.plate([-0.35, 0, 0.8], [0.35, 0, 0.8], [0.35, 0, 1.3], [-0.35, 0, 1.3], 0.02, V3(0.28, 0.33, 0.2), .plain)
        b.plate([0, -0.35, 0.8], [0, 0.35, 0.8], [0, 0.35, 1.3], [0, -0.35, 1.3], 0.02, V3(0.28, 0.33, 0.2), .plain)
        return b
    }
    static func missile() -> Builder {
        var b = Builder()
        b.loft([[-3.2, 0.02, 0.02, 0], [-2.2, 0.2, 0.2, 0], [2.8, 0.2, 0.2, 0]], 6, V3(0.92, 0.92, 0.9), .plain, cap: V3(0.2, 0.1, 0.05))
        for z in [Float(-0.4), 2.1] {
            b.plate([-0.8, 0, z + 0.5], [0, 0, z - 0.3], [0.8, 0, z + 0.5], [0, 0, z + 0.6], 0.02, V3(0.75, 0.2, 0.15), .plain)
            b.plate([0, -0.8, z + 0.5], [0, 0, z - 0.3], [0, 0.8, z + 0.5], [0, 0, z + 0.6], 0.02, V3(0.75, 0.2, 0.15), .plain)
        }
        return b
    }
    static func samBase(_ dead: Bool) -> Builder {
        var b = Builder()
        let c = dead ? V3(0.16, 0.14, 0.13) : V3(0.42, 0.47, 0.28)
        b.box([0, 1.6, 0], [2.2, 1, 5], c, .camo, tile: 6)
        b.box([-2.1, 0.8, 0], [0.5, 0.8, 5], c * 0.5, .panel, tile: 3)
        b.box([2.1, 0.8, 0], [0.5, 0.8, 5], c * 0.5, .panel, tile: 3)
        // Radar van and mast stand beside the launcher.
        b.box([13, 2, 0], [2, 2, 4], c * 1.05, .camo, tile: 6)
        if !dead { b.box([13, 5.5, 0], [0.35, 2, 0.35], c * 0.8, .plain) }
        for (x, z) in [(Float(-9), Float(-9)), (22, -9), (22, 9), (-9, 9)] { b.box([x, 0.9, z], [5, 0.9, 1.3], V3(0.6, 0.52, 0.36), .sand, tile: 4) }
        return b
    }
    static func gunBase() -> Builder {
        var b = Builder()
        b.box([0, 0.8, 0], [1.9, 0.8, 1.9], V3(0.5, 0.52, 0.54), .panel, tile: 4)
        for x in [Float(-1.25), 1.25] { b.box([x, 2.5, 0.2], [0.22, 1.1, 0.7], V3(0.6, 0.62, 0.64), .plain) }
        for (x, z, w, d) in [(Float(0), Float(-5), Float(5), Float(0.9)), (0, 5, 5, 0.9), (-5, 0, 0.9, 5), (5, 0, 0.9, 5)] { b.box([x, 0.7, z], [w, 0.7, d], V3(0.6, 0.52, 0.36), .sand, tile: 4) }
        return b
    }
    static func gunBarrels() -> Builder {       // points along -Z, pivot at origin
        var b = Builder()
        b.box([0, 0, 0.3], [0.85, 0.6, 1.2], V3(0.55, 0.57, 0.6), .panel, tile: 3)
        b.box([0, -0.9, 0.2], [0.6, 0.35, 0.6], V3(0.4, 0.42, 0.45), .plain)            // ammunition drum
        b.loft([[-3.6, 0.2, 0.2, 0], [-3.3, 0.26, 0.26, 0], [-0.8, 0.26, 0.26, 0]], 6, V3(0.13, 0.14, 0.15), .plain, cap: V3(0.05, 0.05, 0.05))
        b.box([0, 1.7, 0.3], [0.8, 1.1, 0.8], V3(0.93, 0.94, 0.95), .plain)             // white radar housing
        b.box([0, 3, 0.3], [0.55, 0.25, 0.55], V3(0.93, 0.94, 0.95), .plain)
        return b
    }
    static func samLauncher() -> Builder {      // points along -Z, pivot at origin
        var b = Builder()
        b.box([0, -0.2, 0], [1.7, 0.2, 3], V3(0.3, 0.33, 0.22), .panel, tile: 3)
        return b
    }
    static func samDish() -> Builder {
        var b = Builder()
        let c = V3(0.72, 0.74, 0.66)
        for k in 0..<8 {
            let a = Float(k) / 8 * 2 * .pi, e = Float(k + 1) / 8 * 2 * .pi
            b.tri([0, 0, 0.6], [sinf(a) * 2.6, cosf(a) * 2, -0.5], [sinf(e) * 2.6, cosf(e) * 2, -0.5], c, .plain)
        }
        b.box([0, 0, -1.2], [0.15, 0.15, 0.8], c * 0.5, .plain)
        return b
    }
    static func structure(_ s: Structure) -> Builder {
        var b = Builder()
        let h = s.half
        switch s.kind {
        case .bunker:
            b.box([0, h.y * 0.75, 0], [h.x, h.y * 0.75, h.z], V3(0.68, 0.66, 0.6), .windows, top: .concrete, tile: 24)
            b.box([0, h.y * 1.75, 0], [h.x * 0.55, h.y * 0.25, h.z * 0.55], V3(0.6, 0.58, 0.52), .concrete, tile: 14)
            b.box([h.x * 0.75, h.y * 1.6, 0], [3, h.y * 0.1 + 1, h.z * 0.7], V3(1, 1, 1), .stripes, tile: 16)
            b.box([0, 4.5, h.z + 0.6], [7, 4.5, 0.6], V3(0.3, 0.32, 0.34), .panel, tile: 7)
        case .silo:
            b.loft([[0, h.x, h.x, 0], [h.y * 1.6, h.x, h.x, 0], [h.y * 2, h.x * 0.45, h.x * 0.45, 0]], 10, V3(0.8, 0.79, 0.74), .panel, cap: V3(0.6, 0.3, 0.2))
            b.v = b.v.map { var q = $0; q.py = $0.pz; q.pz = -$0.py; q.ny = $0.nz; q.nz = -$0.ny; return q }
        case .ship:
            let hull = V3(0.42, 0.46, 0.52), deck = V3(0.36, 0.38, 0.4), z = h.z, x = h.x
            let bow = V3(0, 11, -z), bowLow = V3(0, 0, -z + 14)
            for s in [Float(-1), 1] {
                b.quad([s * x, 9, -z * 0.5], [s * x, 9, z], [s * x * 0.8, -2, z], [s * x * 0.8, -2, -z * 0.45], hull, .panel, rep: [6, 1], out: [s, 0, 0])
                b.quad(bow, [s * x, 9, -z * 0.5], [s * x * 0.8, -2, -z * 0.45], bowLow, hull, .panel, rep: [2, 1], out: [s, 0, -0.3])
            }
            b.quad([-x, 9, z], [x, 9, z], [x * 0.8, -2, z], [-x * 0.8, -2, z], hull, .panel, out: [0, 0, 1])
            b.quad([-x, 9, -z * 0.5], [x, 9, -z * 0.5], [x, 9, z], [-x, 9, z], deck, .concrete, rep: [1, 5], out: [0, 1, 0])
            b.tri(bow, [-x, 9, -z * 0.5], [x, 9, -z * 0.5], deck, .concrete, out: [0, 1, 0])
            b.box([0, 15, 8], [10, 6, 22], V3(0.58, 0.61, 0.66), .windows, tile: 14)
            b.box([0, 24, 0], [7, 3.5, 9], V3(0.62, 0.65, 0.7), .windows, tile: 14)
            b.box([0, 31, 6], [0.8, 7, 0.8], V3(0.4, 0.42, 0.46), .plain)
            b.box([0, 23, 22], [4, 5, 4], V3(0.3, 0.3, 0.32), .panel, tile: 8)
            b.box([0, 11.5, -44], [5, 2.5, 6], V3(0.5, 0.53, 0.58), .panel, tile: 5)
            b.box([0, 12, -54], [0.6, 0.6, 7], V3(0.3, 0.32, 0.35), .plain)
            b.box([0, 9.3, 66], [11, 0.3, 14], V3(0.9, 0.9, 0.9), .stripes, tile: 14)
        case .plant:        // weapons works: a dome between two cooling towers, and halls in front
            func up(_ x: Float, _ z: Float, _ rings: [(Float, Float)], _ c: V3, _ t: Tex) {      // (height, radius) from the ground up
                for i in 0..<(rings.count - 1) { for k in 0..<12 {
                    func p(_ q: (Float, Float), _ k: Int) -> V3 { let a = Float(k) / 12 * 2 * .pi; return V3(x + cosf(a) * q.1, q.0, z + sinf(a) * q.1) }
                    let a = p(rings[i], k), e = p(rings[i], k + 1), d = p(rings[i + 1], k + 1), f = p(rings[i + 1], k), m = (a + d) / 2
                    b.quad(a, e, d, f, c, t, rep: [1, 2], out: V3(m.x - x, 2, m.z - z))
                } }
            }
            up(0, 6, [(0, 27), (22, 27), (36, 23), (46, 14), (50, 0.5)], V3(0.82, 0.82, 0.78), .concrete)
            for s in [Float(-1), 1] {
                up(s * 48, -18, [(0, 21), (26, 15), (48, 12), (68, 14)], V3(0.74, 0.72, 0.68), .concrete)
                b.box([s * 46, 8, 34], [20, 8, 15], V3(0.55, 0.57, 0.6), .windows, top: .concrete, tile: 16)
                b.box([s * 46, 61, -18], [14.6, 2, 14.6], V3(1, 1, 1), .stripes, tile: 12)
            }
            b.box([0, 6, 44], [22, 6, 9], V3(0.6, 0.58, 0.52), .windows, top: .concrete, tile: 12)
        case .hangar:
            let n = 6
            for k in 0..<n {
                let a = Float(k) / Float(n) * .pi, e = Float(k + 1) / Float(n) * .pi
                let p = V3(-cosf(a) * h.x, sinf(a) * h.y * 2, 0), q = V3(-cosf(e) * h.x, sinf(e) * h.y * 2, 0), z = V3(0, 0, h.z)
                b.quad(p - z, q - z, q + z, p + z, V3(0.5, 0.56, 0.48), .panel, rep: [1, 4], out: (p + q) / 2)
                for s in [Float(-1), 1] { b.tri(V3(0, 0, 0) + z * s, p + z * s, q + z * s, V3(0.32, 0.34, 0.34), .panel, out: [0, 0, s]) }
            }
        case .tank:
            let body = V3(0.36, 0.38, 0.24), dark = V3(0.16, 0.16, 0.15)
            for k in [Float(-1), 1] { b.box([k * h.x * 0.78, 1.1, 0], [h.x * 0.24, 1.1, h.z], dark, .panel, tile: 3) }
            b.box([0, 2.3, 0.4], [h.x * 0.7, 1, h.z * 0.92], body, .panel, tile: 6)
            b.box([0, 4.1, 1], [h.x * 0.48, 1, h.z * 0.4], body * 1.15, .panel, tile: 5)
            b.box([0, 4.2, -h.z * 0.75], [0.32, 0.32, h.z * 0.6], dark * 1.6, .plain)
        case .truck:
            let body = V3(0.42, 0.42, 0.3), dark = V3(0.14, 0.14, 0.14)
            for z in [Float(-0.62), 0.25, 0.65] { for k in [Float(-1), 1] { b.box([k * h.x * 0.75, 1, z * h.z], [0.7, 1, 1.2], dark, .plain) } }
            b.box([0, 2, 0], [h.x * 0.75, 0.5, h.z], dark * 1.6, .plain)
            b.box([0, 3.8, -h.z * 0.7], [h.x * 0.72, 1.6, h.z * 0.24], body, .windows, tile: 5)
            b.box([0, 4.6, h.z * 0.28], [h.x * 0.85, 2.3, h.z * 0.62], body * 1.1, .panel, tile: 5)
        case .tower:
            b.box([0, h.y * 0.8, 0], [h.x * 0.5, h.y * 0.8, h.x * 0.5], V3(0.72, 0.7, 0.66), .concrete, tile: 10)
            b.box([0, h.y * 1.75, 0], [h.x, h.y * 0.2, h.x], V3(0.35, 0.42, 0.45), .windows, tile: 14)
            b.box([0, h.y * 1.97, 0], [h.x * 1.1, h.y * 0.03, h.x * 1.1], V3(0.75, 0.25, 0.2), .plain)
        }
        return b
    }
    static func rubble(_ s: Structure) -> Builder {
        var b = Builder()
        var r = RNG(Int(s.pos.x) + 991)
        for _ in 0..<12 {
            let q = Quat(angle: r.f(0, 3), axis: normalize(V3(r.f(-1, 1), 1, r.f(-1, 1))))
            b.box([r.f(-0.8, 0.8) * s.half.x, r.f(0, 0.2) * s.half.y, r.f(-0.8, 0.8) * s.half.z],
                  [s.half.x * r.f(0.12, 0.35), s.half.y * r.f(0.1, 0.3), s.half.z * r.f(0.1, 0.3)], V3(0.2, 0.18, 0.17) * r.f(0.7, 1.4), .concrete, tile: 12, rot: q)
        }
        return b
    }
    /// Undercarriage, drawn lowered; wheels touch at y = -2.4.
    static func gear() -> Builder {
        var b = Builder()
        for (x, z) in [(Float(0), Float(-5)), (1.6, 1.6), (-1.6, 1.6)] {
            b.box([x, -1.3, z], [0.09, 0.75, 0.09], V3(0.85, 0.87, 0.9), .plain)
            b.box([x, -2.0, z], [0.17, 0.4, 0.4], V3(0.08, 0.08, 0.09), .plain)
        }
        return b
    }
    /// Runway, markings and apron, relative to the airbase centre.
    static func runway() -> Builder {
        var b = Builder()
        let L = Airbase.halfLength, W = Airbase.runwayHalfWidth, white = V3(0.92, 0.92, 0.88), up = V3(0, 1, 0)
        func slab(_ x0: Float, _ x1: Float, _ z0: Float, _ z1: Float, _ y: Float, _ c: V3, _ t: Tex, _ rep: SIMD2<Float> = [1, 1]) {
            b.quad([x0, y, z0], [x1, y, z0], [x1, y, z1], [x0, y, z1], c, t, rep: rep, out: up)
        }
        // Order matters: apron, then asphalt, then paint. The renderer keeps the last one drawn.
        slab(120, 182, -220, 120, 0.4, V3(0.46, 0.46, 0.46), .concrete, [2, 8])
        slab(W, 180, -20, 20, 0.45, V3(0.36, 0.37, 0.39), .concrete, [4, 1])
        for k in 0..<28 { let z = -L + Float(k) * 100; slab(-W, W, z, z + 100, 0.45, V3(0.3, 0.31, 0.34), .concrete, [2, 3]) }
        for k in 0..<28 {
            let z = -L + Float(k) * 100
            for s in [Float(-1), 1] { slab(s * (W - 2) - 0.6, s * (W - 2) + 0.6, z, z + 100, 0.45, white, .plain) }
            if k > 1 && k < 26 { slab(-0.8, 0.8, z + 20, z + 70, 0.45, white, .plain) }
        }
        for e in [Float(-1), 1] {
            for k in 0..<8 where k != 0 {
                for s in [Float(-1), 1] where k <= 4 { let x = s * (Float(k) * 5.2); slab(x - 1.3, x + 1.3, e * (L - 35) - 25, e * (L - 35) + 25, 0.45, white, .plain) }
            }
            for s in [Float(-1), 1] { slab(s * 11 - 3.5, s * 11 + 3.5, e * (L - 400) - 30, e * (L - 400) + 30, 0.45, white, .plain) }
        }
        return b
    }
}

/// Dirt or asphalt laid over the ground along the convoys' routes.
func buildRoads(_ t: Terrain, _ th: Theme, _ lanes: [Lane]) -> Builder {
    var b = Builder()
    let town = t.map == .city, step: Float = 16, half: Float = 7
    let dirt = simd_mix(th.sand, th.rock, V3(repeating: 0.5)) * 0.72, asphalt = V3(0.27, 0.27, 0.29) * (th.night ? 0.6 : 1)
    for l in lanes {
        var last: (V3, V3)?
        for s in stride(from: Float(0), through: l.length, by: step) {
            let p = l.at(s), d = simd_normalize(l.at(s + 6) - l.at(s - 6)), r = SIMD2<Float>(-d.y, d.x) * half
            func edge(_ q: SIMD2<Float>) -> V3 { V3(q.x, t.surface(q.x, q.y) + 0.4, q.y) }
            let e = (edge(p - r), edge(p + r))
            if let o = last { b.quad(o.0, o.1, e.1, e.0, town ? asphalt : dirt, town ? .concrete : .sand, rep: [2, 2], out: [0, 1, 0]) }
            last = e
        }
    }
    return b
}

struct Theme {
    var fog = V3(0.66, 0.77, 0.86), zenith = V3(0.16, 0.36, 0.7)
    var low = V3(0.34, 0.5, 0.2), high = V3(0.42, 0.45, 0.24), rock = V3(0.5, 0.45, 0.4), snow = V3(0.93, 0.95, 1)
    var sand = V3(0.78, 0.7, 0.48), water = V3(0.12, 0.33, 0.5)
    var ground = Tex.grass
    var snowLine: Float = 640
    var trees = true
    /// What fills the world below and beyond the heightfield: sea, or flat open country.
    var plane = Tex.water
    var sun = normalize(V3(0.55, 0.6, 0.45))
    var light: Float = 1
    var cover: Float = 0            // extra cloud: higher fills more of the sky
    var stars: Float = 0, glow: Float = 1
    var fogStart: Float = 3500, fogEnd: Float = 10500
    var rain = false, night = false, storm = false
    var streets: Float = 1          // brightness of the ground, on top of the light level

    static func make(_ s: Stage) -> Theme {
        var t = Theme()
        switch s.map {
        case .island: break
        case .river:
            t.low = [0.27, 0.46, 0.18]; t.water = [0.16, 0.34, 0.36]; t.sand = [0.6, 0.54, 0.38]; t.snowLine = 9000
        case .desert:
            t.fog = [0.9, 0.82, 0.66]; t.zenith = [0.3, 0.5, 0.76]; t.low = [0.86, 0.68, 0.42]; t.high = [0.8, 0.56, 0.34]; t.rock = [0.68, 0.38, 0.24]
            t.sand = t.low; t.ground = .sand; t.plane = .sand; t.water = t.low; t.trees = false; t.snowLine = 9000
        case .snow:
            t.fog = [0.78, 0.85, 0.92]; t.zenith = [0.3, 0.48, 0.74]; t.low = [0.84, 0.88, 0.94]; t.high = [0.92, 0.95, 1]; t.rock = [0.36, 0.38, 0.44]
            t.sand = t.low; t.ground = .snow; t.plane = .snow; t.water = t.low; t.snowLine = 260
        case .ocean:
            t.water = [0.07, 0.3, 0.52]; t.low = [0.34, 0.46, 0.22]
        case .mountains:
            t.low = [0.3, 0.4, 0.22]; t.high = [0.44, 0.43, 0.36]; t.rock = [0.44, 0.4, 0.38]; t.sand = t.low; t.plane = .grass; t.water = t.low; t.snowLine = 1050
        case .city:
            t.low = [0.38, 0.44, 0.26]; t.sand = t.low; t.plane = .grass; t.water = t.low; t.snowLine = 9000
        }
        switch s.sky {
        case .day: break
        case .dusk:
            t.fog = [0.96, 0.58, 0.36]; t.zenith = [0.24, 0.18, 0.46]; t.sun = normalize([-0.75, 0.24, -0.6]); t.light = 0.82; t.glow = 1.6
            t.tint([1.08, 0.82, 0.74])
        case .night:
            t.fog = [0.07, 0.1, 0.18]; t.zenith = [0.01, 0.015, 0.06]; t.sun = normalize([-0.4, 0.62, -0.66]); t.light = 0.66; t.stars = 1; t.glow = 0.3
            t.cover = 0.12; t.fogStart = 2400; t.fogEnd = 9500; t.night = true
            t.tint([0.72, 0.86, 1.25])
        case .rain:
            t.fog = [0.42, 0.47, 0.52]; t.zenith = [0.2, 0.24, 0.3]; t.light = 0.66; t.cover = -0.3; t.glow = 0; t.fogStart = 900; t.fogEnd = 6200; t.rain = true
            t.tint([0.86, 0.94, 1.05])
        case .storm:         // nothing to see but fires, lamps and lightning
            t.fog = [0.008, 0.01, 0.018]; t.zenith = [0.004, 0.005, 0.012]; t.light = 0.035; t.cover = -0.12; t.glow = -1; t.fogStart = 3000; t.fogEnd = 11000
            t.rain = true; t.night = true; t.storm = true
            t.tint([0.8, 0.9, 1.15])
        case .fog:
            t.fog = [0.76, 0.79, 0.82]; t.zenith = [0.62, 0.68, 0.75]; t.light = 0.86; t.cover = -0.1; t.glow = 0.2; t.fogStart = 250; t.fogEnd = 3400
        }
        if s.map == .city && s.sky == .night {      // a dark city: little more than its windows shows
            t.fog = [0.03, 0.04, 0.08]; t.zenith = [0.008, 0.012, 0.045]; t.light = 0.45; t.streets = 0.5
        }
        return t
    }
    private mutating func tint(_ k: V3) { low *= k; high *= k; rock *= k; snow *= k; sand *= k; water *= k }
}

struct Chunk { let ground: Mesh; let trees: Mesh?; let city: Mesh?; let center: V3; let radius: Float }

func buildTerrain(_ t: Terrain, _ th: Theme, _ dev: MTLDevice, base: V3, sams: [V3], depots: [V3], lanes: [Lane]) -> [Chunk] {
    // No trees on or beside a road: squares of 40 m that one passes through, and those around them.
    var paved = Set<SIMD2<Int32>>()
    for l in lanes { for s in stride(from: Float(0), to: l.length, by: 20) { let p = l.at(s) / 40; for x in -1...1 { for y in -1...1 { paved.insert([Int32(floorf(p.x)) + Int32(x), Int32(floorf(p.y)) + Int32(y)]) } } } }
    let size = 20, c = Terrain.cell
    var out: [Chunk] = []
    var rng = RNG(t.seed + 77)
    func pt(_ i: Int, _ j: Int) -> V3 { V3(Float(i) * c - Terrain.half, t.vertex(i, j), Float(j) * c - Terrain.half) }
    for cj in 0..<(Terrain.cells / size) { for ci in 0..<(Terrain.cells / size) {
        var b = Builder(), tr = Builder(), city = Builder()
        let plains = th.plane != .water
        var hi: Float = -1000
        for j in (cj * size)..<((cj + 1) * size) { for i in (ci * size)..<((ci + 1) * size) {
            let q = [pt(i, j), pt(i + 1, j), pt(i, j + 1), pt(i + 1, j + 1)]
            let top = q.map(\.y).max()!
            if top < -2 { continue }
            hi = max(hi, top)
            for (n, idx) in [[0, 1, 2], [3, 2, 1]].enumerated() {
                let a = q[idx[0]], d = q[idx[1]], e = q[idx[2]], m = (a + d + e) / 3
                let nrm = normalize(cross(d - a, e - a)), up = abs(nrm.y)
                var col = simd_mix(th.low, th.high, V3(repeating: sstep(80, 480, m.y))), tx = th.ground
                if m.y < 14 && !plains { col = th.sand; tx = .sand }
                if up < 0.86 { col = th.rock; tx = .rock }
                if t.map == .city && flatLength(m) < Terrain.cityRadius && tx != .rock { col = V3(0.5, 0.5, 0.52); tx = .road }
                if m.y > th.snowLine && up > 0.72 { col = th.snow; tx = .snow }
                if flatLength(m - base) < 520 { col = V3(0.56, 0.55, 0.5); tx = .concrete }
                else if sams.contains(where: { flatLength(m - $0) < 130 }) { col = V3(0.56, 0.47, 0.33); tx = .sand }
                col *= rng.f(0.9, 1.08)
                b.tri(a, d, e, col, tx, uv: (n == 0 ? [[0, 0], [3, 0], [0, 3]] : [[3, 3], [0, 3], [3, 0]]).map { tx == .road ? $0 / 3 : $0 }, out: [0, 1, 0])
                if th.trees && tx == th.ground && m.y < 420 && t.noiseTrees(m) {
                    for _ in 0..<3 {
                        var u = rng.f(), v = rng.f(); if u + v > 1 { u = 1 - u; v = 1 - v }
                        let p = a + (d - a) * u + (e - a) * v
                        if Airbase.keepClear(p.x, p.z) || paved.contains([Int32(floorf(p.x / 40)), Int32(floorf(p.z / 40))]) || depots.contains(where: { flatLength(p - $0) < 300 }) { continue }
                        let h = rng.f(13, 24), w = h * 0.3
                        let g = simd_mix(V3(0.14, 0.3, 0.13), th.low * 0.55, V3(repeating: 0.35)) * rng.f(0.8, 1.2)
                        let r = [V3(-w, 0, -w), V3(w, 0, -w), V3(w, 0, w), V3(-w, 0, w)]
                        for k in 0..<4 { tr.tri(p + V3(0, h, 0), p + r[k], p + r[(k + 1) % 4], g, .tree, out: r[k] + r[(k + 1) % 4] + V3(0, w, 0)) }
                    }
                }
            }
        } }
        if b.v.isEmpty { continue }
        let x0 = Float(ci * size) * c - Terrain.half, z0 = Float(cj * size) * c - Terrain.half, span = Float(size) * c
        for k in t.buildings where k.x >= x0 && k.x < x0 + span && k.z >= z0 && k.z < z0 + span {
            let shade = [V3(0.6, 0.58, 0.54), V3(0.5, 0.55, 0.62), V3(0.62, 0.5, 0.44), V3(0.44, 0.47, 0.5)].randomElement(using: &rng)! * rng.f(0.85, 1.1)
            city.box([k.x, (k.base + k.top) / 2, k.z], [k.hx, (k.top - k.base) / 2, k.hz], th.night ? V3(0.4, 0.35, 0.31) : shade, th.night ? .lit : .windows, top: .concrete, lid: th.night ? V3(0.1, 0.115, 0.155) : nil, tile: th.night ? 90 : 46)
            if k.top - k.base > 110 { city.box([k.x, k.top + 12, k.z], [1.2, 12, 1.2], V3(0.7, 0.2, 0.18), .plain) }
            hi = max(hi, k.top)
        }
        let mid = V3((Float(ci) + 0.5) * Float(size) * c - Terrain.half, max(0, hi / 2), (Float(cj) + 0.5) * Float(size) * c - Terrain.half)
        out.append(Chunk(ground: b.mesh(dev), trees: tr.v.isEmpty ? nil : tr.mesh(dev), city: city.v.isEmpty ? nil : city.mesh(dev), center: mid, radius: Float(size) * c * 0.72 + hi / 2))
    } }
    return out
}
extension Terrain {
    func noiseTrees(_ p: V3) -> Bool { Terrain.noise(p.x / 700 + 50, p.z / 700) > 0.56 }
}
