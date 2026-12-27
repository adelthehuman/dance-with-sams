import Foundation
import simd

/// A road or sea lane across the map, as a smooth line that can be looked up by distance travelled.
final class Lane {
    let points: [SIMD2<Float>]
    let length: Float
    private let run: [Float]        // distance along the line at each point
    init(_ p: [SIMD2<Float>]) {
        points = p
        var r: [Float] = [0]
        for i in 1..<max(p.count, 1) where i < p.count { r.append(r[i - 1] + simd_distance(p[i], p[i - 1])) }
        run = r; length = r.last ?? 0
    }
    func at(_ s: Float) -> SIMD2<Float> {
        guard points.count > 1 else { return points.first ?? [] }
        let s = clamp(s, 0, length)
        var a = 0, b = points.count - 1
        while b - a > 1 { let m = (a + b) / 2; if run[m] <= s { a = m } else { b = m } }
        return points[a] + (points[b] - points[a]) * ((s - run[a]) / max(run[b] - run[a], 1e-3))
    }
}

/// A journey along a lane at steady speed, so that position depends only on time. It ends exactly at `deadline`.
struct Route {
    let lane: Lane, speed: Float, deadline: Float
    let stop: Float                 // how far short of the end the leader halts
    var lag: Float = 0              // metres behind the leader, for the rest of a column
    static let lead: Float = 60     // room behind the start for the column's tail
    let end: V3                     // the depot or port it is making for
    init(lane: Lane, end: V3, stop: Float, deadline: Float) {
        self.lane = lane; self.end = end; self.stop = stop; self.deadline = deadline
        speed = (lane.length - stop - Route.lead) / deadline
    }
    func travelled(_ t: Float) -> Float { lane.length - stop - speed * max(deadline - t, 0) - lag }
    /// Metres still to go, by road or sea.
    func toGo(_ t: Float) -> Float { speed * max(deadline - t, 0) }
    func at(_ t: Float) -> (x: Float, z: Float, yaw: Float) {
        let s = travelled(t), p = lane.at(s), d = lane.at(s + 9) - lane.at(s - 9)
        return (p.x, p.y, atan2f(d.x, -d.y))
    }
}

/// Finds ways across a finished map: gentle dry ground for vehicles, streets in the city, deep water for ships.
final class Pathfinder {
    static let reach = 48                           // grid points each way from the centre, one per terrain cell
    static let side = reach * 2 + 1
    private let t: Terrain, sea: Bool, town: Bool
    private let open: [Bool]
    private let keepOut: [(at: SIMD2<Float>, r: Float)]
    private var cost: [Float] = [], parent: [Int32] = [], run: [Float] = []

    init(_ t: Terrain, keepOut: [(at: SIMD2<Float>, r: Float)]) {
        self.t = t; self.keepOut = keepOut; sea = t.map == .ocean; town = t.map == .city
        var o = [Bool](repeating: false, count: Pathfinder.side * Pathfinder.side)
        for k in o.indices {
            let p = Pathfinder.point(k)
            o[k] = Pathfinder.fits(t, p, sea) && !keepOut.contains { simd_distance($0.at, p) < $0.r }
        }
        open = o
    }
    private static func point(_ k: Int) -> SIMD2<Float> { [Float(k % side - reach) * Terrain.cell, Float(k / side - reach) * Terrain.cell] }
    private static func fits(_ t: Terrain, _ p: SIMD2<Float>, _ sea: Bool) -> Bool {
        if p.y > 9000 { return false }              // the base and its approach are off limits
        if !sea { return t.height(p.x, p.y) > 5 }
        for k in 0..<8 { let a = Float(k) * .pi / 4; if t.height(p.x + cosf(a) * 170, p.y + sinf(a) * 170) > -5 { return false } }
        return t.height(p.x, p.y) < -6
    }
    private func inTown(_ p: SIMD2<Float>) -> Bool { town && simd_length(p) < Terrain.cityRadius + 250 }

    /// Works out the best way to `end` from everywhere at once.
    func flood(to end: SIMD2<Float>) {
        let n = Pathfinder.side, c = Terrain.cell
        cost = [Float](repeating: .infinity, count: n * n); run = cost; parent = [Int32](repeating: -1, count: n * n)
        let i = Int((end.x / c).rounded()) + Pathfinder.reach, j = Int((end.y / c).rounded()) + Pathfinder.reach
        guard i >= 0, j >= 0, i < n, j < n else { return }
        var heap = Heap()
        let first = j * n + i
        cost[first] = 0; run[first] = simd_distance(Pathfinder.point(first), end); heap.push(0, first)
        while let (d, k) = heap.pop() {
            if d > cost[k] { continue }
            let p = Pathfinder.point(k), x = k % n, y = k / n, h = t.height(p.x, p.y), streets = inTown(p)
            for dy in -1...1 { for dx in -1...1 where dx != 0 || dy != 0 {
                let u = x + dx, v = y + dy
                guard u >= 0, v >= 0, u < n, v < n else { continue }
                let m = v * n + u
                guard open[m] else { continue }
                let q = Pathfinder.point(m), len = simd_distance(p, q)
                if dx != 0 && dy != 0 && (streets || inTown(q)) { continue }       // no cutting through blocks
                var w = len
                if !sea {
                    let hq = t.height(q.x, q.y), mid = t.height((p.x + q.x) / 2, (p.y + q.y) / 2)
                    let slope = max(abs(mid - h), abs(hq - mid)) / (len / 2)
                    if slope > 0.45 || mid < 4 { continue }
                    w *= 1 + powf(slope / 0.12, 2)
                    if streets { if (dx == 0 ? x : y) % 3 != 0 { w *= 1.5 } }      // every third street is an avenue
                    else { w *= 0.8 + Terrain.noise(q.x / 900 + 40, q.y / 900 + 9) }        // roads wander a little
                }
                if d + w < cost[m] { cost[m] = d + w; parent[m] = Int32(k); run[m] = run[k] + len; heap.push(d + w, m) }
            } }
        }
    }
    /// Starting points within the wanted range of road lengths; if there are none, the longest there are.
    func starts(_ range: ClosedRange<Float>, within radius: Float) -> [SIMD2<Float>] {
        let near = run.indices.filter { run[$0] < .infinity && simd_length(Pathfinder.point($0)) < radius }
        let fit = near.filter { range.contains(run[$0]) }
        if !fit.isEmpty { return fit.map(Pathfinder.point) }
        return near.filter { run[$0] < range.lowerBound }.sorted { run[$0] > run[$1] }.prefix(30).map(Pathfinder.point)
    }
    /// The way from a starting point to the end of the last flood, with straight legs and rounded corners.
    func lane(from start: SIMD2<Float>, to end: SIMD2<Float>) -> Lane {
        let n = Pathfinder.side
        var k = (Int((start.y / Terrain.cell).rounded()) + Pathfinder.reach) * n + Int((start.x / Terrain.cell).rounded()) + Pathfinder.reach
        var raw = [Pathfinder.point(k)]
        while parent[k] >= 0 { k = Int(parent[k]); raw.append(Pathfinder.point(k)) }
        if raw.count > 1 { raw.removeLast() }           // go straight in from the last corner but one
        if inTown(end), let l = raw.last, !lit(l, end) { raw.append(Pathfinder.point(k)) }
        raw.append(end)
        // Straighten: skip corners wherever the direct line is just as good.
        var legs = [raw[0]], i = 0
        while i < raw.count - 1 {
            var j = i + 1
            for m in stride(from: min(raw.count - 1, i + (sea ? 40 : 9)), to: i + 1, by: -1) where clear(raw[i], raw[m]) { j = m; break }
            legs.append(raw[j]); i = j
        }
        var out = [legs[0]]
        for i in 1..<max(legs.count - 1, 1) where legs.count > 2 {
            let a = legs[i - 1], b = legs[i], c = legs[i + 1], u = b - a, v = c - b, lu = simd_length(u), lv = simd_length(v)
            guard lu > 1, lv > 1 else { continue }
            let r = min(inTown(b) ? 26 : (sea ? 700 : 90), lu * 0.48, lv * 0.48), p = b - u / lu * r, q = b + v / lv * r
            if simd_dot(u / lu, v / lv) > 0.999 { continue }
            for s in 0...8 { let f = Float(s) / 8; out.append(p * (1 - f) * (1 - f) + b * 2 * f * (1 - f) + q * f * f) }
        }
        out.append(legs[legs.count - 1])
        return Lane(out)
    }
    private func clear(_ a: SIMD2<Float>, _ b: SIMD2<Float>) -> Bool {
        let d = simd_distance(a, b), n = max(2, Int(d / 40)), step = d / Float(n)
        if inTown(a) || inTown(b) { return abs(a.x - b.x) < 1 || abs(a.y - b.y) < 1 ? straight(a, b) : false }
        var last = t.height(a.x, a.y)
        for k in 1...n {
            let p = a + (b - a) * (Float(k) / Float(n)), h = t.height(p.x, p.y)
            if inTown(p) || !Pathfinder.fits(t, p, sea) || keepOut.contains(where: { simd_distance($0.at, p) < $0.r }) { return false }
            if !sea && abs(h - last) / step > 0.2 { return false }
            last = h
        }
        return true
    }
    /// Nothing built on the straight line between two points, with room for a truck either side.
    private func lit(_ a: SIMD2<Float>, _ b: SIMD2<Float>) -> Bool {
        let d = b - a, l = max(simd_length(d), 1), side = SIMD2<Float>(-d.y, d.x) / l * 14, n = max(1, Int(l / 10))
        return (0...n).allSatisfy { let p = a + d * (Float($0) / Float(n)); return [p, p + side, p - side].allSatisfy { t.surface($0.x, $0.y) <= t.height($0.x, $0.y) + 0.1 } }
    }
    /// Along one street, as far as every crossing on the way is open.
    private func straight(_ a: SIMD2<Float>, _ b: SIMD2<Float>) -> Bool {
        let d = simd_distance(a, b), n = max(1, Int((d / 25).rounded()))
        return (0...n).allSatisfy { let p = a + (b - a) * (Float($0) / Float(n)); return t.surface(p.x, p.y) <= t.height(p.x, p.y) + 0.1 && !keepOut.contains { simd_distance($0.at, p) < $0.r } }
    }

    private struct Heap {
        var a: [(Float, Int)] = []
        mutating func push(_ d: Float, _ k: Int) {
            a.append((d, k)); var i = a.count - 1
            while i > 0, a[(i - 1) / 2].0 > a[i].0 { a.swapAt(i, (i - 1) / 2); i = (i - 1) / 2 }
        }
        mutating func pop() -> (Float, Int)? {
            guard let top = a.first else { return nil }
            let e = a.removeLast(); if a.isEmpty { return top }
            a[0] = e; var i = 0
            while true {
                var m = i
                for c in [2 * i + 1, 2 * i + 2] where c < a.count && a[c].0 < a[m].0 { m = c }
                if m == i { return top }
                a.swapAt(i, m); i = m
            }
        }
    }
}
