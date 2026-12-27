import simd

enum MapKind: String { case island, desert, river, snow, ocean, city, mountains }
enum Sky: String { case day, dusk, night, rain, fog, storm }

/// Where a map may place SAM sites: a ring around the target, plus limits on the ground itself.
struct SAMZone {
    var inner: Float, outer: Float
    var ground: ClosedRange<Float>          // natural ground height allowed, so no pads on peaks
    var riverBank: ClosedRange<Float>?      // distance from the river centreline

    static func of(_ m: MapKind) -> SAMZone {
        switch m {
        case .island: return SAMZone(inner: 1500, outer: 5400, ground: 5...380)
        case .desert: return SAMZone(inner: 1600, outer: 6000, ground: 0...160)
        case .river: return SAMZone(inner: 1400, outer: 5800, ground: 40...420, riverBank: 950...3200)
        case .snow: return SAMZone(inner: 1500, outer: 5400, ground: 0...420)
        case .ocean: return SAMZone(inner: 1500, outer: 5600, ground: -50...150)     // built on small islets
        case .mountains: return SAMZone(inner: 1100, outer: 8200, ground: 40...1300)
        case .city: return SAMZone(inner: 3500, outer: 5600, ground: 0...200)      // on the outskirts, where the radar can see
        }
    }
    func allows(_ p: SIMD2<Float>, height: Float) -> Bool {
        let d = (p.x * p.x + p.y * p.y).squareRoot()
        guard d >= inner, d <= outer, ground.contains(height) else { return false }
        return riverBank?.contains(abs(p.x - Terrain.riverX(p.y))) ?? true
    }
}

/// One mission of the campaign. Threat grows down the list.
struct Stage {
    let id: Int             // never changes: picks the map and keeps saved medals with their stage when the order does
    let name: String
    let map: MapKind
    let sky: Sky
    let sams: Int
    let cooldown: Float     // average seconds between shots from one site; every site keeps its own clock
    let targets: Int
    var moving = 0          // how many of them are vehicles or ships under way

    /// In order of measured difficulty (see DIFFICULTY in the test output).
    static let all: [Stage] = [
        Stage(id: 1, name: "FIRST LIGHT", map: .island, sky: .day, sams: 3, cooldown: 22, targets: 1),
        Stage(id: 2, name: "DUNE SEA", map: .desert, sky: .day, sams: 3, cooldown: 22, targets: 1),
        Stage(id: 3, name: "RIVER RUN", map: .river, sky: .day, sams: 4, cooldown: 26, targets: 1),
        Stage(id: 4, name: "WHITE PEAK", map: .snow, sky: .day, sams: 4, cooldown: 24, targets: 2),
        Stage(id: 5, name: "BLUE WATER", map: .ocean, sky: .dusk, sams: 4, cooldown: 29, targets: 2, moving: 1),
        Stage(id: 7, name: "MONSOON", map: .river, sky: .rain, sams: 5, cooldown: 26, targets: 3, moving: 1),
        Stage(id: 8, name: "WHITEOUT", map: .snow, sky: .fog, sams: 5, cooldown: 28, targets: 3, moving: 1),
        Stage(id: 6, name: "DOWNTOWN", map: .city, sky: .dusk, sams: 5, cooldown: 26, targets: 3, moving: 1),
        Stage(id: 10, name: "STORM FRONT", map: .ocean, sky: .rain, sams: 6, cooldown: 35, targets: 5, moving: 4),
        Stage(id: 9, name: "NIGHT SANDS", map: .desert, sky: .night, sams: 5, cooldown: 25, targets: 4, moving: 2),
        Stage(id: 12, name: "BLACKOUT", map: .island, sky: .night, sams: 7, cooldown: 35, targets: 6, moving: 3),
        Stage(id: 13, name: "THUNDERHEAD", map: .snow, sky: .storm, sams: 7, cooldown: 31, targets: 5, moving: 3),
        Stage(id: 11, name: "LAST DANCE", map: .city, sky: .night, sams: 6, cooldown: 30, targets: 5, moving: 3),
    ]
    /// The arena of the survival mode; not part of the campaign.
    static let survival = Stage(id: 14, name: "SURVIVAL", map: .mountains, sky: .dusk, sams: Survival.sites, cooldown: 17, targets: 0)
    static func number(_ n: Int) -> Stage { all[min(max(n, 1), all.count) - 1] }
}

struct Building { var x, z, hx, hz, base, top: Float }
