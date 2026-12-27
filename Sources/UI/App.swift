import SwiftUI

@main
struct DanceWithSamsApp: App {
    @StateObject private var model = GameModel()
    @Environment(\.scenePhase) private var phase
    var body: some Scene {
        WindowGroup {
            RootView(model: model)
                .onChange(of: phase) { p in
                    if p == .active { model.audio.start() } else { model.pause(); model.audio.stop() }
                }
        }
    }
}

let cream = Color(red: 0.96, green: 0.93, blue: 0.85)
let ink = Color(red: 0.07, green: 0.13, blue: 0.2)
let accent = Color(red: 0.85, green: 0.87, blue: 0.894)      // bright grey, same as the logo ring
func menlo(_ s: CGFloat) -> Font { .custom("Menlo-Bold", fixedSize: s) }

struct RootView: View {
    @ObservedObject var model: GameModel
    var body: some View {
        ZStack {
            GameView(model: model).ignoresSafeArea()
            GeometryReader { p in           // menus are phone-sized; a Mac window shows them larger
                let s = GameModel.isMac ? max(1, min(p.size.height / 430, p.size.width / 740)) : 1
                panels.frame(width: p.size.width / s, height: p.size.height / s).scaleEffect(s).frame(width: p.size.width, height: p.size.height)
            }
        }
        .statusBarHidden()
        .persistentSystemOverlays(.hidden)
        .preferredColorScheme(.dark)
    }

    private var panels: some View {
        ZStack {
            switch model.screen {
            case .playing: EmptyView()
            case .title: MissionTitle(number: model.sortie, game: model.game) { model.skipTitle() }
            case .menu: if model.loading { loading } else { menu }
            case .paused: card("PAUSED") {
                Btn("RESUME", .resume, primary: true) { model.resume() }
                Btn("RESTART", .restart) { model.start() }
                Btn("SETTINGS", .settings) { model.settingsOpen = true }
                Btn("QUIT TO TITLE", .quit) { model.toMenu() }
                hint("\(model.style.move): MOVE   \(model.style.go): SELECT")
            }
            case .debrief: debrief
            case .killcam: KillCamPanel(style: model.style) { model.endKillCam() }
            case .initials: InitialsPanel(model: model)
            case .scores: ScorePanel(model: model)
            case .replay: if let r = model.replay { ReplayPanel(control: r, model: model) }
            }
            if model.settingsOpen { SettingsPanel(model: model) { model.settingsOpen = false } }
            if model.trophiesOpen { TrophyPanel(model: model) { model.trophiesOpen = false } }
        }.environment(\.cursor, model.cursor).frame(maxWidth: .infinity, maxHeight: .infinity)
    }
    /// Reminder of the shortcuts, only when a keyboard or controller is in use.
    @ViewBuilder private func hint(_ s: String) -> some View {
        if model.style != .touch { Text(s).font(menlo(10)).foregroundColor(cream.opacity(0.7)) }
    }

    private var loading: some View {        // matches the launch screen, so there is no flash between them
        ZStack {
            ink.ignoresSafeArea()
            Image("LaunchLogo").ignoresSafeArea()
            Text("LOADING").font(menlo(12)).foregroundColor(cream.opacity(0.8)).offset(y: 98)
        }.ignoresSafeArea()
    }

    private var menu: some View {
        HStack(spacing: 0) {
            VStack(alignment: .leading, spacing: 8) {
                HStack(spacing: 14) {
                    Image("Logo").resizable().scaledToFit().frame(width: 62, height: 62).accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: -4) {
                        Text("DANCE").font(.system(size: 34, weight: .black)).foregroundColor(cream)
                        Text("WITH SAMS").font(.system(size: 22, weight: .black)).foregroundColor(accent)
                    }
                }
                HStack(spacing: 8) {
                    Btn("<", width: 44) { model.select(model.sortie - 1) }.disabled(model.sortie <= 1).opacity(model.sortie <= 1 ? 0.35 : 1)
                    Text("MISSION \(model.sortie)/\(Game.finalSortie)").font(menlo(15)).foregroundColor(cream).frame(width: 124)
                    Btn(">", width: 44) { model.select(model.sortie + 1) }.disabled(model.sortie >= model.unlocked).opacity(model.sortie >= model.unlocked ? 0.35 : 1)
                }.modifier(Ring(item: .mission))
                let s = model.game.stage
                HStack(spacing: 10) {
                if model.medal(model.sortie) != .none { MedalIcon(medal: model.medal(model.sortie), size: 26) }
                VStack(alignment: .leading, spacing: 1) {
                    Text(s.name).font(.system(size: 17, weight: .black)).foregroundColor(cream)
                    Text("\(s.map.rawValue.uppercased()) / \(s.sky.rawValue.uppercased())").font(menlo(11)).foregroundColor(accent)
                }
                }
                HStack(spacing: 4) {
                    ForEach(Difficulty.allCases, id: \.self) { d in
                        let on = model.difficulty == d
                        Button { model.difficulty = d } label: {
                            Text(d.name).font(menlo(10)).foregroundColor(on ? ink : cream)
                                .frame(width: 54, height: 40).background(on ? cream : cream.opacity(0.14)).contentShape(Rectangle())
                        }.buttonStyle(.plain).accessibilityAddTraits(on ? .isSelected : [])
                    }
                }.modifier(Ring(item: .level))
                Btn(model.locked(model.airframe) ? "GHOST LOCKED" : "FLY", .fly, primary: true, width: 228) { model.fly() }.opacity(model.locked(model.airframe) ? 0.45 : 1)
                hint("\(model.style.move): MOVE   \(model.style.go): SELECT")
                HStack(spacing: 8) {
                    Btn("SETTINGS", .settings, width: 110) { model.settingsOpen = true }
                    Btn("TROPHIES", .trophies, width: 110) { model.trophiesOpen = true }
                }
                Text("\(model.game.sams.count) SAM SITES  \(model.game.targetsLeft) TARGET\(model.game.targetsLeft == 1 ? "" : "S")  BEST \(String(model.best))")
                    .font(menlo(10)).foregroundColor(cream.opacity(0.8))
            }
            .padding(.horizontal, 22).frame(maxHeight: .infinity).background(ink.opacity(0.88).ignoresSafeArea())
            Spacer(minLength: 0)
            VStack(alignment: .trailing) { SurvivalPanel(model: model); Spacer(minLength: 6); hangar }.padding(.trailing, 14).padding(.vertical, 14)
        }
    }

    /// Choice of jet, beside the one flying past.
    private var hangar: some View {
        let k = model.airframe, shut = model.locked(k), stealth = k == .ghost
        func bar(_ name: String, _ v: CGFloat) -> some View {
            HStack(spacing: 6) {
                Text(name).font(menlo(10)).foregroundColor(cream.opacity(0.8)).frame(width: 52, alignment: .leading)
                ZStack(alignment: .leading) { Rectangle().fill(cream.opacity(0.16)); Rectangle().fill(accent).frame(width: 66 * v) }.frame(width: 66, height: 6)
            }.accessibilityElement(children: .ignore).accessibilityLabel("\(name) \(Int(v * 100)) percent")
        }
        return VStack(alignment: .leading, spacing: 7) {
            HStack(spacing: 4) {
                ForEach(Airframe.allCases, id: \.self) { a in
                    let on = k == a
                    Button { model.airframe = a } label: {
                        HStack(spacing: 4) {
                            if model.locked(a) { Image(systemName: "lock.fill").font(.system(size: 10)) }
                            Text(a.name).font(menlo(12))
                        }.foregroundColor(on ? ink : cream)
                            .frame(width: 128, height: 40).background(on ? cream : cream.opacity(0.14)).contentShape(Rectangle())
                    }.buttonStyle(.plain).accessibilityAddTraits(on ? .isSelected : []).accessibilityLabel(model.locked(a) ? "\(a.name), locked" : a.name)
                }
            }.modifier(Ring(item: .jet))
            HStack(alignment: .top, spacing: 14) {
                VStack(alignment: .leading, spacing: 4) {
                    bar("ARMOUR", stealth ? 0.6 : 0.85); bar("TURN", stealth ? 1 : 0.79); bar("SPEED", stealth ? 1 : 0.93); bar("STEALTH", stealth ? 1 : 0.05)
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("BOMBS \(max(model.game.stage.targets, k.bombs(model.difficulty)))").font(menlo(11)).foregroundColor(cream)
                    Text("CHAFF \(k.chaff(model.difficulty))").font(menlo(11)).foregroundColor(cream)
                }
            }
            Text(shut ? "CLASSIFIED - BEAT MISSION \(Game.finalSortie) TO FLY IT" : k.blurb).font(menlo(10)).foregroundColor(shut ? cream : accent)
        }.padding(12).background(ink.opacity(0.88))
    }

    private var debrief: some View {
        let g = model.game, won = g.outcome == .success
        let title: String
        switch g.outcome {
        case .success: title = model.campaignDone ? "CAMPAIGN WON" : "MISSION COMPLETE"
        case .shotDown: title = "SHOT DOWN"
        case .crashed: title = "CRASHED"
        case .escaped: title = "TARGET GOT THROUGH"
        default: title = "LEFT THE AREA"
        }
        return card(title) {
            HStack(alignment: .top, spacing: 28) {
                VStack(alignment: .leading, spacing: 5) {
                    HStack(spacing: 10) {
                        MedalIcon(medal: g.medal, size: 40)
                        VStack(alignment: .leading, spacing: 1) {
                            Text(g.medal.name).font(.system(size: 18, weight: .black)).foregroundColor(g.medal.color)
                            Text(won ? "RATING \(g.rating)/100  \(g.difficulty.name)" : "WIN TO EARN A MEDAL").font(menlo(11)).foregroundColor(cream.opacity(0.8))
                        }
                    }.padding(.bottom, 4)
                    row("TARGETS LEFT", "\(g.targetsLeft)")
                    row("MISSILES DEFEATED", "\(g.evaded)")
                    row("SAMS / GUNS KILLED", "\(g.samsKilled) / \(g.gunsKilled)")
                    row("DAMAGE TAKEN", "\(Int(g.damageTaken))%")
                    row("TIME / PAR", "\(clock(g.time)) / \(clock(g.parTime))")
                    row("SCORE", "\(g.score)")
                    if model.newJet { Label("NEW JET: GHOST", systemImage: "lock.open.fill").font(menlo(12)).foregroundColor(Medal.gold.color) }
                    ForEach(model.newTrophies, id: \.self) { t in
                        Label(t.title, systemImage: t.icon).font(menlo(12)).foregroundColor(Medal.gold.color)
                    }
                }
                VStack(spacing: 8) {
                    if model.canContinue { Btn("NEXT MISSION", .next, primary: true) { model.nextSortie() } }
                    Btn(won ? "FLY AGAIN" : "TRY AGAIN", .again, primary: !won || model.campaignDone) { model.start() }
                    Btn("REPLAY", .replay) { model.openReplay() }
                    Btn("TITLE SCREEN", .quit) { model.toMenu() }
                    hint("\(model.style.go): SELECT  \(model.style.map): REPLAY  \(model.style.back): TITLE")
                }
            }
        }
    }
    private func clock(_ t: Float) -> String { String(format: "%d:%02d", Int(t) / 60, Int(t) % 60) }
    private func row(_ a: String, _ b: String) -> some View {
        HStack { Text(a); Spacer(); Text(b).foregroundColor(accent) }.font(menlo(13)).foregroundColor(cream).frame(width: 236)
    }
    private func card<C: View>(_ title: String, @ViewBuilder _ content: () -> C) -> some View {
        VStack(spacing: 9) {
            Text(title).font(.system(size: 26, weight: .black)).foregroundColor(cream).padding(.bottom, 4)
            content()
        }
        .padding(22).background(ink.opacity(0.92))
    }
}

/// Film bars over the kill cam. A tap anywhere skips it.
struct KillCamPanel: View {
    let style: ControlStyle, skip: () -> Void
    var body: some View {
        VStack {
            bar { Text("SHOT DOWN").font(.system(size: 17, weight: .black)).foregroundColor(cream); Spacer() }
            Spacer()
            bar { Spacer(); Text(style == .touch ? "TAP TO SKIP" : "\(style.go): SKIP").font(menlo(11)).foregroundColor(cream.opacity(0.8)) }
        }.frame(maxWidth: .infinity, maxHeight: .infinity).contentShape(Rectangle()).onTapGesture(perform: skip)
            .accessibilityElement(children: .combine).accessibilityAddTraits(.isButton).accessibilityLabel("Skip the kill cam")
    }
    private func bar<C: View>(@ViewBuilder _ c: () -> C) -> some View {
        HStack { c() }.padding(.horizontal, 18).frame(height: 38).frame(maxWidth: .infinity).background(Color.black.ignoresSafeArea())
    }
}

/// Opening card for a mission: a line sweeps across, then the number and name slide in on either side of it.
struct MissionTitle: View {
    let number: Int, game: Game, skip: () -> Void
    @State private var line = false
    @State private var words = false
    @State private var gone = false
    @Environment(\.accessibilityReduceMotion) private var still
    var body: some View {
        let s = game.stage, slide: CGFloat = still ? 0 : 90
        ZStack {
            Color(red: 0.02, green: 0.04, blue: 0.07).ignoresSafeArea()
            VStack(alignment: .leading, spacing: 0) {
                Text(game.survival ? "NO WAY OUT" : String(format: "MISSION %02d", number)).font(menlo(20)).tracking(9).foregroundColor(accent)
                    .offset(x: words ? 0 : -slide).opacity(words ? 1 : 0)
                Rectangle().fill(cream).frame(height: 2).scaleEffect(x: line ? 1 : 0, anchor: .leading).padding(.vertical, 9)
                Text(s.name).font(.system(size: 58, weight: .black)).italic().lineLimit(1).minimumScaleFactor(0.5).foregroundColor(cream)
                    .offset(x: words ? 0 : slide).opacity(words ? 1 : 0)
                Text("\(s.map.rawValue.uppercased()) / \(s.sky.rawValue.uppercased())   \(game.survival ? "NO BOMBS   NO CHAFF" : "\(game.targetsLeft) TARGET\(game.targetsLeft == 1 ? "" : "S")")   \(game.difficulty.name)   \(game.jet.kind.name)")
                    .font(menlo(12)).foregroundColor(cream.opacity(0.75)).padding(.top, 6).opacity(words ? 1 : 0)
            }.frame(maxWidth: 560).padding(.horizontal, 40)
        }
        .opacity(gone ? 0 : 1).contentShape(Rectangle()).onTapGesture(perform: skip)
        .accessibilityElement(children: .combine).accessibilityAddTraits(.isButton)
        .onAppear {
            withAnimation(.easeOut(duration: 0.45)) { line = true }
            withAnimation(.easeOut(duration: 0.4).delay(0.3)) { words = true }
            withAnimation(.easeIn(duration: 0.4).delay(Double(GameModel.titleLength) - 0.45)) { gone = true }
        }
    }
}

private struct CursorKey: EnvironmentKey { static let defaultValue: MenuItem? = nil }
extension EnvironmentValues {
    /// Item highlighted by the controller or keyboard; nil when playing by touch.
    var cursor: MenuItem? { get { self[CursorKey.self] } set { self[CursorKey.self] = newValue } }
}
/// Outline around the highlighted item.
struct Ring: ViewModifier {
    let item: MenuItem?
    @Environment(\.cursor) private var cursor
    func body(content: Content) -> some View {
        content.overlay(Rectangle().strokeBorder(Color.white, lineWidth: 2).padding(-4).opacity(item != nil && item == cursor ? 1 : 0).allowsHitTesting(false))
    }
}

struct Btn: View {
    let title: String, item: MenuItem?, primary: Bool, width: CGFloat, action: () -> Void
    @Environment(\.cursor) private var cursor
    /// With a cursor on screen only the highlighted button is filled, so there is no doubt which one it is.
    private var lit: Bool { cursor == nil ? primary : item == cursor }
    init(_ t: String, _ i: MenuItem? = nil, primary: Bool = false, width: CGFloat = 228, action: @escaping () -> Void) {
        title = t; item = i; self.primary = primary; self.width = width; self.action = action
    }
    var body: some View {
        Button(action: action) {
            Text(title).font(menlo(15)).foregroundColor(lit ? ink : cream)
                .frame(width: width, height: 44).background(lit ? accent : cream.opacity(0.14)).contentShape(Rectangle())
        }.buttonStyle(.plain).modifier(Ring(item: item))
    }
}

struct SettingsPanel: View {
    @ObservedObject var model: GameModel
    let close: () -> Void
    var body: some View {
        ZStack {
            Color.black.opacity(0.5).ignoresSafeArea()
            VStack(alignment: .leading, spacing: 6) {
                Text("SETTINGS").font(.system(size: 20, weight: .black)).foregroundColor(cream)
                HStack(alignment: .top, spacing: 26) {
                    VStack(alignment: .leading, spacing: 8) {
                        if !GameModel.isMac { item("Gyro steering", model.gyroAvailable ? "Tilt to fly. The stick overrides it." : "Not available on this device.", .gyro, $model.gyro).disabled(!model.gyroAvailable) }
                        item("First-person view", "HUD and pitch ladder only.", .firstPerson, $model.firstPerson)
                        if GameModel.isMac { item("Sharper graphics", "Full resolution, no PS1 look.", .sharp, $model.sharp) }
                        item("Invert pitch", GameModel.isMac ? "Stick forward or W to climb." : "Push up on the stick to climb.", .invert, $model.invert)
                        if !GameModel.isMac { item("Bomb button on the left", "Moves it above the stick.", .bombLeft, $model.bombLeft) }
                    }
                    VStack(alignment: .leading, spacing: 8) {
                        item("PS1 dithering", "15-bit colour, 4x4 dot pattern.", .dither, $model.dither).disabled(model.sharp).opacity(model.sharp ? 0.4 : 1)
                        item("Vertex wobble", "PS1-style jittery edges.", .wobble, $model.wobble).disabled(model.sharp).opacity(model.sharp ? 0.4 : 1)
                        item("Sound", "Engine, missiles and explosions.", .sound, $model.sound)
                    }
                }
                Btn("DONE", .done, primary: true, width: 586, action: close)
            }.padding(.horizontal, 18).padding(.vertical, 12).background(ink)
        }
    }
    private func item(_ t: String, _ d: String?, _ i: MenuItem, _ b: Binding<Bool>) -> some View {
        Toggle(isOn: b) {
            VStack(alignment: .leading, spacing: 1) {
                Text(t).font(menlo(13)).foregroundColor(cream)
                if let d = d { Text(d).font(.system(size: 11)).foregroundColor(cream.opacity(0.7)) }
            }
        }.tint(Color(white: 0.58)).frame(width: 280).modifier(Ring(item: i))
    }
}

extension Medal {
    var color: Color {
        switch self {
        case .none: return cream.opacity(0.45)
        case .bronze: return Color(red: 0.85, green: 0.55, blue: 0.33)
        case .silver: return Color(red: 0.8, green: 0.84, blue: 0.88)
        case .gold: return Color(red: 1, green: 0.8, blue: 0.25)
        }
    }
}
extension Trophy {
    var icon: String {
        switch self {
        case .untouched: return "shield.fill"
        case .dancer: return "figure.dance"
        case .weasel: return "scope"
        case .bullseye: return "target"
        case .quick: return "timer"
        case .longHaul: return "fuelpump.fill"
        case .butter: return "airplane.arrival"
        case .ace: return "trophy.fill"
        }
    }
}

struct MedalIcon: View {
    let medal: Medal, size: CGFloat
    var body: some View {
        ZStack {
            Circle().fill(medal == .none ? cream.opacity(0.12) : medal.color)
            Image(systemName: "star.fill").font(.system(size: size * 0.5, weight: .bold)).foregroundColor(medal == .none ? cream.opacity(0.25) : ink)
        }.frame(width: size, height: size).accessibilityLabel(medal.name)
    }
}

struct TrophyPanel: View {
    @ObservedObject var model: GameModel
    let close: () -> Void
    var body: some View {
        ZStack {
            Color.black.opacity(0.5).ignoresSafeArea()
            VStack(alignment: .leading, spacing: 10) {
                HStack {
                    Text("TROPHIES").font(.system(size: 20, weight: .black)).foregroundColor(cream)
                    Spacer()
                    Btn("DONE", .done, primary: true, width: 90, action: close)
                }
                LazyVGrid(columns: Array(repeating: GridItem(.fixed(42), spacing: 4), count: Game.finalSortie), spacing: 4) {
                    ForEach(1...Game.finalSortie, id: \.self) { n in
                        VStack(spacing: 3) {
                            MedalIcon(medal: model.medal(n), size: 32)
                            Text("\(n)").font(menlo(11)).foregroundColor(cream.opacity(0.8))
                        }
                    }
                }
                LazyVGrid(columns: Array(repeating: GridItem(.fixed(296), spacing: 4, alignment: .leading), count: 2), spacing: 10) {
                    ForEach(Trophy.allCases, id: \.self) { t in
                        let got = model.trophies.contains(t.rawValue)
                        HStack(spacing: 10) {
                            Image(systemName: t.icon).font(.system(size: 18)).frame(width: 28).foregroundColor(got ? Medal.gold.color : cream.opacity(0.3))
                            VStack(alignment: .leading, spacing: 1) {
                                Text(t.title).font(menlo(13)).foregroundColor(got ? Medal.gold.color : cream.opacity(0.75))
                                Text(t.detail).font(.system(size: 11)).foregroundColor(cream.opacity(0.75))
                            }
                        }
                    }
                }
            }.frame(width: 600).padding(18).background(ink)
        }
    }
}
