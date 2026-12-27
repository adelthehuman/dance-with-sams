/// How hard the air defences fight. Flight, missiles and guns behave the same on every level.
enum Difficulty: Int, CaseIterable {
    case easy, medium, hard, topGun
    var name: String { ["EASY", "MEDIUM", "HARD", "TOP GUN"][rawValue] }
    /// Multiplies each site's wait between shots.
    var cooldown: Float { [1.15, 0.85, 0.75, 0.62][rawValue] }
    /// Multiplies how long a radar needs before it can fire.
    var lock: Float { [1.25, 1, 0.9, 0.75][rawValue] }
    /// Multiplies the damage of each hit.
    var damage: Float { [0.7, 1, 1, 1][rawValue] }
    /// Sites added around the targets.
    func extraSites(_ sortie: Int) -> Int { [0, 0, 1, sortie < 5 ? 1 : 2][rawValue] }
    /// Sites that wake up on the way out once the targets are gone.
    func egressSites(_ sortie: Int) -> Int { (sortie < 4 ? 2 : (sortie < 9 ? 3 : 4)) + [-1, 0, 1, sortie < 4 ? 1 : 2][rawValue] }
    /// Multiplies the time before moving targets arrive.
    var deadline: Float { [1.3, 1, 0.93, 0.87][rawValue] }
    /// Chaff carried, and loaded again at base.
    var chaff: Int { [6, 5, 4, 3][rawValue] }
    var ratingBonus: Float { [0, 0, 5, 10][rawValue] }
    var scoreFactor: Float { [0.75, 1, 1.5, 2][rawValue] }
}
