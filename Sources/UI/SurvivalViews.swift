import SwiftUI

/// Survival on the title screen: what it is, the score to beat, and the way in.
struct SurvivalPanel: View {
    @ObservedObject var model: GameModel
    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("SURVIVAL").font(.system(size: 20, weight: .black)).foregroundColor(cream)
            Text("No bombs, no chaff. Just SAMs and guns.").font(menlo(10)).foregroundColor(accent)
            HStack(spacing: 4) {
                Btn("START", .survival, primary: true, width: 128) { model.startSurvival() }.opacity(model.locked(model.airframe) ? 0.45 : 1)
                Btn("SCORES", .scores, width: 128) { model.screen = .scores }
            }
            if let e = model.board.entries.first {
                Text(verbatim: "BEST  \(e.name)  \(e.score)").font(menlo(11)).foregroundColor(Medal.gold.color)
            }
        }.padding(12).background(ink.opacity(0.88))
    }
}

/// Three letters for the scoreboard: arrows on screen, a stick or d-pad, or just typing them.
struct InitialsPanel: View {
    @ObservedObject var model: GameModel
    var body: some View {
        VStack(spacing: 8) {
            Text("NEW HIGH SCORE").font(.system(size: 24, weight: .black)).foregroundColor(Medal.gold.color)
            Text(verbatim: "\(model.game.score)").font(menlo(20)).foregroundColor(cream)
            HStack(spacing: 14) {
                ForEach(0..<3, id: \.self) { i in
                    let on = model.initials.slot == i
                    VStack(spacing: 2) {
                        arrow("chevron.up", "Next letter") { model.initials.turn(i, 1) }
                        Text(String(Array(model.initials.text)[i])).font(menlo(52)).foregroundColor(on ? ink : cream)
                            .frame(width: 64, height: 66).background(on ? cream : cream.opacity(0.14))
                            .onTapGesture { model.initials.slot = i }
                        arrow("chevron.down", "Previous letter") { model.initials.turn(i, -1) }
                    }
                }
            }
            Btn("DONE", .done, primary: true, width: 220) { model.saveRun() }
            if model.style == .keyboard { note("TYPE YOUR INITIALS   RETURN: DONE") }
            else if model.style != .touch { note("UP / DOWN: LETTER   \(model.style.go): NEXT") }
        }.padding(20).background(ink.opacity(0.94))
    }
    private func note(_ s: String) -> some View { Text(s).font(menlo(10)).foregroundColor(cream.opacity(0.7)) }
    private func arrow(_ icon: String, _ label: String, _ act: @escaping () -> Void) -> some View {
        Button(action: act) {
            Image(systemName: icon).font(.system(size: 20, weight: .black)).foregroundColor(accent).frame(width: 64, height: 40).contentShape(Rectangle())
        }.buttonStyle(.plain).accessibilityLabel(label)
    }
}

/// The ten best runs. After a run it also shows how that one went.
struct ScorePanel: View {
    @ObservedObject var model: GameModel
    var body: some View {
        let g = model.game, after = g.survival
        HStack(alignment: .top, spacing: 22) {
            VStack(alignment: .leading, spacing: 3) {
                Text("SURVIVAL SCORES").font(.system(size: 20, weight: .black)).foregroundColor(cream).padding(.bottom, 2)
                line("", "NAME", "SCORE", "TIME", "DODGED", "JET", "LEVEL", cream.opacity(0.6))
                ForEach(0..<ScoreBoard.size, id: \.self) { i in
                    let e = i < model.board.entries.count ? model.board.entries[i] : nil
                    line("\(i + 1)", e?.name ?? "---", e.map { String($0.score) } ?? "-", e.map { clock($0.seconds) } ?? "-", e.map { String($0.dodged) } ?? "-",
                         e.flatMap { Airframe(rawValue: $0.jet)?.name } ?? "-", e.flatMap { Difficulty(rawValue: $0.level)?.name } ?? "-",
                         after && i == model.place ? Medal.gold.color : (e == nil ? cream.opacity(0.35) : cream))
                }
            }
            VStack(alignment: .leading, spacing: 8) {
                if after {
                    VStack(alignment: .leading, spacing: 3) {
                        Text(g.outcome == .shotDown ? "SHOT DOWN" : (g.outcome == .crashed ? "CRASHED" : "LEFT THE AREA")).font(.system(size: 18, weight: .black)).foregroundColor(cream)
                        Text(verbatim: "SCORE \(g.score)").font(menlo(14)).foregroundColor(accent)
                        Text("TIME \(clock(Int(g.survived)))   WAVE \(g.wave)").font(menlo(11)).foregroundColor(cream.opacity(0.8))
                        Text("MISSILES DODGED \(g.evaded)").font(menlo(11)).foregroundColor(cream.opacity(0.8))
                    }.padding(.bottom, 4)
                    Btn("TRY AGAIN", .again, primary: true, width: 170) { model.start() }
                    Btn("REPLAY", .replay, width: 170) { model.openReplay() }
                    Btn("MAIN MENU", .quit, width: 170) { model.toMenu() }
                } else {
                    Btn("START", .survival, primary: true, width: 170) { model.startSurvival() }
                    Btn("BACK", .quit, width: 170) { model.screen = .menu }
                }
            }
        }.padding(18).background(ink.opacity(0.94))
    }
    private func clock(_ s: Int) -> String { String(format: "%d:%02d", s / 60, s % 60) }
    private func line(_ n: String, _ name: String, _ score: String, _ time: String, _ dodged: String, _ jet: String, _ level: String, _ c: Color) -> some View {
        HStack(spacing: 0) {
            Text(n).frame(width: 24, alignment: .leading); Text(name).frame(width: 48, alignment: .leading)
            Text(score).frame(width: 64, alignment: .trailing); Text(time).frame(width: 56, alignment: .trailing); Text(dodged).frame(width: 62, alignment: .trailing)
            Text(jet).frame(width: 72, alignment: .trailing); Text(level).frame(width: 66, alignment: .trailing)
        }.font(menlo(11)).foregroundColor(c).lineLimit(1).frame(height: 21).accessibilityElement(children: .combine)
    }
}
