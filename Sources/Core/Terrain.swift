import Foundation
import simd

typealias V3 = SIMD3<Float>
typealias Quat = simd_quatf

let gravity: Float = 9.81

@inline(__always) func clamp(_ x: Float, _ a: Float, _ b: Float) -> Float { min(max(x, a), b) }
@inline(__always) func lerp(_ a: Float, _ b: Float, _ t: Float) -> Float { a + (b - a) * t }
@inline(__always) func sstep(_ a: Float, _ b: Float, _ x: Float) -> Float {
    let t = clamp((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)
}
func flatLength(_ v: V3) -> Float { (v.x * v.x + v.z * v.z).squareRoot() }

/// Small deterministic generator so each sortie always has the same map.
struct RNG: RandomNumberGenerator {
    var s: UInt64
    init(_ seed: Int) { s = UInt64(truncatingIfNeeded: seed) &* 0x9E3779B97F4A7C15 | 1 }
    mutating func next() -> UInt64 {
        s ^= s << 13; s ^= s >> 7; s ^= s << 17
        return s &* 0x2545F4914F6CDD1D
    }
    mutating func f(_ a: Float = 0, _ b: Float = 1) -> Float { Float.random(in: a..<b, using: &self) }
}

/// `open` is how far city blocks keep away from the middle.
struct FlatSpot { var x: Float, z: Float, inner: Float, outer: Float; var level: Float? = nil; var open: Float = 340 }

/// Friendly airstrip behind the start point, out of reach of every SAM zone. Runs north-south.
enum Airbase {
    static let z: Float = 14000
    static let level: Float = 25
    static let halfLength: Float = 1400
    static let halfWidth: Float = 110           // forgiving: the grass beside the runway is fine too
    static let runwayHalfWidth: Float = 28
    static let restHeight: Float = level + 2.9      // jet centre when parked on its wheels
    static var center: V3 { V3(0, level, z) }
    /// Airfield plus its approach lanes, where no scenery may be placed.
    static func keepClear(_ x: Float, _ z: Float) -> Bool {
        let past = abs(z - Airbase.z) - halfLength
        return past < 1500 && abs(x) < (past < 150 ? 330 : 150)
    }
    static func contains(_ p: V3) -> Bool { abs(p.x) < halfWidth && abs(p.z - z) < halfLength }
}

/// Island heightfield. The collision surface is exactly the rendered triangles.
final class Terrain {
    static let cells = 200
    static let cell: Float = 200
    static let half: Float = Float(cells) * cell / 2
    private(set) var h: [Float]
    let seed: Int
    let map: MapKind
    static let cityRadius: Float = 3900
    static let districts: [SIMD2<Float>] = [[-1100, -1300], [1300, 1200]]
    private(set) var buildings: [Building] = []
    private var blocks: [Int: [Building]] = [:]      // by terrain cell; buildings never cross cells

    init(seed: Int, map: MapKind = .island, flats: [FlatSpot]) {
        self.seed = seed
        self.map = map
        let n = Terrain.cells + 1
        h = [Float](repeating: 0, count: n * n)
        let off = Terrain.offset(seed)
        for j in 0..<n { for i in 0..<n {
            let x = Float(i) * Terrain.cell - Terrain.half, z = Float(j) * Terrain.cell - Terrain.half
            h[j * n + i] = Terrain.raw(x, z, off, map)
        } }
        // Clear approach lanes along the runway: a gentle ceiling on the terrain at both ends.
        for j in 0..<n { for i in 0..<n {
            let x = Float(i) * Terrain.cell - Terrain.half, z = Float(j) * Terrain.cell - Terrain.half
            let dz = abs(z - Airbase.z)
            guard dz < 6500, map != .mountains else { continue }
            let ceiling = Airbase.level + max(0, dz - Airbase.halfLength) * 0.05 + max(0, abs(x) - 500) * 0.45
            h[j * n + i] = min(h[j * n + i], ceiling)
        } }
        for f in flats {
            let base = f.level ?? max(18, height(f.x, f.z))
            for j in 0..<n { for i in 0..<n {
                let x = Float(i) * Terrain.cell - Terrain.half, z = Float(j) * Terrain.cell - Terrain.half
                let d = hypotf(x - f.x, z - f.z)
                if d < f.outer { h[j * n + i] = lerp(base, h[j * n + i], sstep(f.inner, f.outer, d)) }
            } }
        }
        if map == .city { buildCity(flats) }
    }

    private func buildCity(_ flats: [FlatSpot]) {
        var r = RNG(seed + 4242)
        let c = Terrain.cell, m = Int(Terrain.cityRadius / c)
        for cj in -m..<m { for ci in -m..<m {
            let x = (Float(ci) + 0.5) * c, z = (Float(cj) + 0.5) * c
            // The main target sits in a plaza two blocks wide, with towers right up to its edge.
            let out = hypotf(x, z)
            if out > Terrain.cityRadius || max(abs(x), abs(z)) < 250 { continue }
            if flats.dropFirst().contains(where: { hypotf(x - $0.x, z - $0.z) < $0.open }) || r.f() < 0.12 { continue }
            // Two skyscraper districts, away from every target. Mid-height blocks stand around the targets themselves.
            let near = flats.map { $0.open < 340 ? hypotf(x - $0.x, z - $0.z) : 1e9 }.min() ?? 1e9
            let tall = Terrain.districts.map { 1 - sstep(250, 1050, hypotf(x - $0.x, z - $0.y)) }.max()! * sstep(450, 900, near), edge = lerp(1, 0.3, sstep(2600, 3900, out))
            let split = r.f() < 0.55
            var list: [Building] = []
            for k in 0..<(split ? 2 : 1) {
                let hx = split ? r.f(24, 34) : r.f(38, 66), hz = r.f(38, 66)
                let bx = split ? x + (k == 0 ? -40 : 40) : x
                let base = min(height(bx - hx, z - hz), height(bx + hx, z + hz), height(bx - hx, z + hz), height(bx + hx, z - hz)) - 2
                let h = lerp(r.f(90, 170), r.f(35, 100), sstep(350, 900, near)) + tall * r.f(110, 260)
                list.append(Building(x: bx, z: z, hx: hx, hz: hz, base: base, top: base + h * edge))
            }
            buildings += list
            blocks[key(x, z)] = list
        } }
    }
    private func key(_ x: Float, _ z: Float) -> Int {
        Int((z + Terrain.half) / Terrain.cell) * Terrain.cells + Int((x + Terrain.half) / Terrain.cell)
    }
    /// Winding river centreline for the river map.
    static func riverX(_ z: Float) -> Float { 1150 * cosf(z / 3000) + 280 * sinf(z / 1300) }

    private static func offset(_ seed: Int) -> Float { Float(seed % 97) * 13.7 }
    /// Ground height before any pads are levelled.
    static func natural(_ x: Float, _ z: Float, seed: Int, map: MapKind) -> Float { raw(x, z, offset(seed), map) }

    private static func hash(_ x: Int32, _ y: Int32) -> Float {
        var n = UInt32(bitPattern: x &* 374761393 &+ y &* 668265263)
        n = (n ^ (n >> 13)) &* 1274126177
        return Float((n ^ (n >> 16)) & 0xffff) / 65535
    }
    static func noise(_ x: Float, _ y: Float) -> Float {
        let xi = floorf(x), yi = floorf(y), a = Int32(xi), b = Int32(yi)
        var u = x - xi, v = y - yi
        u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v)
        return lerp(lerp(hash(a, b), hash(a + 1, b), u), lerp(hash(a, b + 1), hash(a + 1, b + 1), u), v)
    }
    private static func raw(_ x: Float, _ z: Float, _ off: Float, _ map: MapKind) -> Float {
        var ridge: Float = 0, amp: Float = 0.55, f: Float = 1 / 3600
        for o in 0..<4 {
            let k = Float(o) * 31.4
            let r = 1 - abs(noise(x * f + off + k, z * f - off + k) * 2 - 1)
            ridge += r * r * amp; amp *= 0.45; f *= 2.1
        }
        let d = hypotf(x, z)
        let coast = 11500 + (noise(x / 2600 + off, z / 2600 + 7) - 0.5) * 5000
        let mask = 1 - sstep(coast - 2600, coast + 600, d)
        let basin = lerp(0.18, 1, sstep(900, 4200, d))           // lower ground around the target
        let land = 1 - sstep(15500, 18500, d)                    // open country out to the map edge
        switch map {
        case .island:
            return mask * (25 + 1050 * ridge * ridge * basin) - 45 * (1 - mask)
        case .desert:
            let n = noise(x / 2300 + off, z / 2300 - off)
            let mesa = sstep(0.6, 0.67, n) * (230 + 260 * noise(x / 5000, z / 5000 + off)) * sstep(1300, 2600, d)
            let dune = 45 * (1 - abs(noise(x / 900 + off, z / 420) * 2 - 1)) + 22 * noise(x / 300, z / 300)
            return land * (12 + dune + mesa) - 45 * (1 - land)
        case .snow:
            return land * (40 + 1250 * ridge * ridge * basin) - 45 * (1 - land)
        case .river:
            let hills = 70 + 900 * ridge * ridge * lerp(0.45, 1, basin)
            return mask * lerp(-14, hills, sstep(130, 620, abs(x - riverX(z)))) - 45 * (1 - mask)
        case .ocean:
            let n = noise(x / 1700 + off, z / 1700 + 3)
            return -45 + 420 * sstep(0.74, 1, n) * sstep(1500, 3500, d) * (0.6 + ridge)
        case .mountains:         // sharp ridges with deep valleys between them, higher toward the rim
            return land * (60 + 2300 * ridge * ridge * lerp(0.75, 1.25, sstep(1500, 10500, d))) - 45 * (1 - land)
        case .city:
            return land * (22 + 14 * noise(x / 1500, z / 1500) + 700 * ridge * ridge * sstep(5000, 9500, d)) - 45 * (1 - land)
        }
    }

    @inline(__always) func vertex(_ i: Int, _ j: Int) -> Float {
        let n = Terrain.cells + 1
        return h[min(max(j, 0), n - 1) * n + min(max(i, 0), n - 1)]
    }
    func height(_ x: Float, _ z: Float) -> Float {
        let fx = (x + Terrain.half) / Terrain.cell, fz = (z + Terrain.half) / Terrain.cell
        if fx < 0 || fz < 0 || fx >= Float(Terrain.cells) || fz >= Float(Terrain.cells) { return -45 }
        let i = Int(fx), j = Int(fz), u = fx - Float(i), v = fz - Float(j)
        let b = vertex(i + 1, j), c = vertex(i, j + 1)
        if u + v <= 1 { let a = vertex(i, j); return a + u * (b - a) + v * (c - a) }
        let d = vertex(i + 1, j + 1)
        return d + (1 - u) * (c - d) + (1 - v) * (b - d)
    }
    /// Top of whatever solid thing is here: ground, sea or a city building.
    func surface(_ x: Float, _ z: Float) -> Float {
        let g = max(0, height(x, z))
        guard !blocks.isEmpty, abs(x) < Terrain.cityRadius, abs(z) < Terrain.cityRadius, let list = blocks[key(x, z)] else { return g }
        for b in list where abs(x - b.x) < b.hx && abs(z - b.z) < b.hz { return max(g, b.top) }
        return g
    }
    func surface(_ p: V3) -> Float { surface(p.x, p.z) }
    func normal(_ x: Float, _ z: Float) -> V3 {
        let e: Float = 30
        return normalize(V3(surface(x - e, z) - surface(x + e, z), 2 * e, surface(x, z - e) - surface(x, z + e)))
    }
    /// Terrain masking: can a radar at `a` see a target at `b`?
    func lineOfSight(_ a: V3, _ b: V3) -> Bool {
        let d = b - a, steps = max(8, Int(length(d) / 90))
        for k in 1..<steps {
            let p = a + d * (Float(k) / Float(steps))
            if surface(p) > p.y { return false }
        }
        return true
    }
}
