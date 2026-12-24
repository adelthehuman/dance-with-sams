enum Medal: Int, Comparable {
    case none, bronze, silver, gold
    static func < (a: Medal, b: Medal) -> Bool { a.rawValue < b.rawValue }
    var name: String { ["NO MEDAL", "BRONZE", "SILVER", "GOLD"][rawValue] }
}

/// Special awards, each earned once.
enum Trophy: String, CaseIterable {
    case untouched, dancer, weasel, bullseye, quick, longHaul, butter, ace
    var title: String {
        switch self {
        case .untouched: return "UNTOUCHED"
        case .dancer: return "SAM DANCER"
        case .weasel: return "WILD WEASEL"
        case .bullseye: return "BULLSEYE"
        case .quick: return "QUICKSTEP"
        case .longHaul: return "ONE TANK"
        case .butter: return "BUTTER"
        case .ace: return "ACE"
        }
    }
    var detail: String {
        switch self {
        case .untouched: return "Win without taking damage"
        case .dancer: return "Win after defeating 12 missiles"
        case .weasel: return "Win with every site at the targets destroyed"
        case .bullseye: return "Hit 2+ targets, one bomb each"
        case .quick: return "Win in 60% of par time"
        case .longHaul: return "Win stage 9 or later without landing"
        case .butter: return "Touch down under 300 ft/min"
        case .ace: return "Earn gold on every stage"
        }
    }
}

extension Game {
    /// Seconds a clean run should take, including a stop at base on the longer missions.
    var parTime: Float { 115 + 85 * Float(stage.targets) }

    /// 0 to 100. Damage and slowness cost points; dodging missiles and killing sites earn some back.
    var rating: Int {
        guard outcome == .success else { return 0 }
        let slow = min(35, max(0, time - parTime) / 4)
        let bonus = min(12, Float(evaded)) + min(18, Float(samsKilled) * 6)
        return Int(clamp(92 - damageTaken * 0.3 - slow + bonus + difficulty.ratingBonus, 0, 100))
    }
    var medal: Medal {
        guard outcome == .success else { return .none }
        return rating >= 90 ? .gold : (rating >= 60 ? .silver : .bronze)
    }
    /// Awards from this flight alone. ACE depends on the whole campaign.
    var trophies: [Trophy] {
        var t: [Trophy] = []
        if softest < 1.5 { t.append(.butter) }
        guard outcome == .success else { return t }
        if damageTaken == 0 { t.append(.untouched) }
        if evaded >= 12 { t.append(.dancer) }
        if !sams.isEmpty && !sams.contains(where: { $0.alive && !$0.ambush }) { t.append(.weasel) }
        if stage.targets >= 2 && bombsDropped <= stage.targets { t.append(.bullseye) }
        if time < parTime * 0.6 { t.append(.quick) }
        if sortie >= 9 && landings == 0 { t.append(.longHaul) }
        return t
    }
}
