import Metal
import simd

/// Texture layers, 64x64, drawn in code. Mid-grey is neutral: vertex colour supplies the hue.
enum Tex: Float, CaseIterable {
    case plain, grass, rock, sand, snow, water, panel, cloud, concrete, windows, camo, smoke, fire, tree, stripes, road, lit
}

func makeTextures(_ device: MTLDevice) -> MTLTexture {
    let n = 64
    let d = MTLTextureDescriptor()
    d.textureType = .type2DArray; d.pixelFormat = .rgba8Unorm
    d.width = n; d.height = n; d.arrayLength = Tex.allCases.count
    d.mipmapLevelCount = 7; d.usage = [.shaderRead, .renderTarget]        // smaller copies are for the sharp look only
    let tex = device.makeTexture(descriptor: d)!
    // Tiling value noise.
    func noise(_ x: Int, _ y: Int, _ cell: Int, _ seed: Int) -> Float {
        let p = n / cell
        func h(_ a: Int, _ b: Int) -> Float { var r = RNG((a % p) * 131 + (b % p) * 7177 + seed * 99991 + 3); _ = r.next(); return r.f() }
        let i = x / cell, j = y / cell
        let u = Float(x % cell) / Float(cell), v = Float(y % cell) / Float(cell)
        return lerp(lerp(h(i, j), h(i + 1, j), u), lerp(h(i, j + 1), h(i + 1, j + 1), u), v)
    }
    for t in Tex.allCases {
        var px = [UInt8](repeating: 255, count: n * n * 4)
        var r = RNG(Int(t.rawValue) + 5)
        for y in 0..<n { for x in 0..<n {
            var v: Float = 0.5, a: Float = 1
            var c = V3(1, 1, 1)
            let big = noise(x, y, 16, 1), mid = noise(x, y, 8, 2), small = noise(x, y, 4, 3), g = r.f()
            let fx = (Float(x) + 0.5) / Float(n) * 2 - 1, fy = (Float(y) + 0.5) / Float(n) * 2 - 1
            let rad = (fx * fx + fy * fy).squareRoot()
            switch t {
            case .plain: break
            case .grass: v = 0.32 + 0.2 * big + 0.12 * small + 0.1 * g
            case .rock: v = 0.28 + 0.3 * abs(mid * 2 - 1) + 0.14 * g + (y % 16 < 2 ? -0.08 : 0)
            case .sand: v = 0.42 + 0.1 * mid + 0.08 * g
            case .snow: v = 0.46 + 0.08 * big + 0.04 * g
            case .water: v = 0.4 + 0.2 * abs(sinf((Float(y) / 8 + big * 3) * .pi)) * mid + (small > 0.86 ? 0.2 : 0)
            case .panel: v = 0.5 + 0.05 * (g - 0.5); if x % 32 == 0 || y % 16 == 0 { v = 0.34 } else if x % 32 == 3 && y % 4 == 0 { v = 0.4 }
            case .cloud: v = 0.5 * big + 0.32 * mid + 0.18 * small
            case .concrete: v = 0.44 + 0.08 * mid + 0.08 * g; if x % 32 == 0 || y % 32 == 0 { v = 0.32 }
            case .windows: v = 0.48 + 0.06 * g; if (8..<14).contains(x % 16) && (6..<11).contains(y % 16) { v = 0.12 }
            case .camo: v = big + 0.35 * mid > 0.68 ? 0.38 : 0.54; if x % 32 == 0 || y % 32 == 0 { v -= 0.08 }
            case .smoke: a = rad < 0.62 + 0.36 * mid ? 1 : 0; v = 0.38 + 0.26 * small - fy * 0.1
            case .fire:
                a = rad < 0.6 + 0.4 * small ? 1 : 0
                v = 0.7 - rad * 0.45; c = V3(1, 1 - rad * 0.4, 1 - rad * 0.7)
            case .road:
                let edge = min(min(x, 63 - x), min(y, 63 - y))
                v = edge < 5 ? 0.3 + 0.04 * g : (edge == 5 ? 0.62 : 0.46 + 0.08 * mid + 0.05 * g)
                if edge == 0 && (x + y) % 8 < 4 { v = 0.75 }
            case .lit:
                let on = (x % 8 > 1) && (y % 8 > 2) && (((x / 8) * 7 + (y / 8) * 13 + (x / 8) * (y / 8)) % 5 < 2)
                v = on ? 1 : 0.16; if on { c = V3(1, 0.82, 0.42) }
            case .tree: v = 0.26 + 0.34 * g
            case .stripes: v = 0.5; c = ((x + y) / 8) % 2 == 0 ? V3(1.7, 1.35, 0.2) : V3(0.2, 0.2, 0.2)
            }
            let k = (y * n + x) * 4
            // Quantised shades give the small-palette look.
            let q = (v * 24).rounded() / 24
            for b in 0..<3 { px[k + b] = UInt8(clamp(q * c[b], 0, 1) * 255) }
            px[k + 3] = a > 0.5 ? 255 : 0
        } }
        tex.replace(region: MTLRegionMake2D(0, 0, n, n), mipmapLevel: 0, slice: Int(t.rawValue), withBytes: px, bytesPerRow: n * 4, bytesPerImage: n * n * 4)
    }
    if let cb = device.makeCommandQueue()?.makeCommandBuffer(), let e = cb.makeBlitCommandEncoder() {
        e.generateMipmaps(for: tex); e.endEncoding(); cb.commit(); cb.waitUntilCompleted()
    }
    return tex
}
