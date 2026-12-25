# Dance with SAMs

A PS1-style 3D jet game for iPhone, Mac, Windows and Android. Fly a swing-wing fighter through rings of lead-tracking SAM sites, drop guided bombs on the targets and get out alive.

![Title screen](Docs/menu.jpg)
![Mission title](Docs/mission.jpg)
![Sharper graphics](Docs/sharp.jpg)
![PS1 look](Docs/retro.jpg)
![The way out, guarded by SAMs](Docs/dusk.jpg)

- 13 stages: islands, desert, river, snow, ocean and cities, by day, dusk, night, rain, fog and thunderstorm
- SAMs that lead their target, turn harder the faster they fly, and can be out-turned, notched, hidden from behind terrain or fooled with chaff
- Four difficulties: Easy, Medium, Hard and Top Gun
- A random heading out on every try, guarded by SAM sites that wake up once the targets are down
- SAM sites move on every try; later stages add moving targets, AA guns and flak
- Landing to rearm, repair and refuel, plus mission replays, medals and trophies
- PS1 look with dithering and vertex wobble, or full-resolution graphics on Mac and Windows

## Download

All builds are on the [Releases](../../releases/latest) page.

**Windows** (Windows 10 or 11, x64): unzip `DanceWithSams-Windows-x64.zip` and run `DanceWithSams.exe`. No extra runtime is required. Press `F11` or `Alt+Enter` to toggle fullscreen.

**Android** (Android 13 or later): install `DanceWithSams-Android.apk` directly on your phone or tablet (allow installing unknown apps when prompted). Includes touch controls, gyroscope tilt steering, haptics, and Bluetooth/USB controllers.

**Mac** (macOS 13 or later): unzip and open. The app is not notarized by Apple, so macOS blocks it the first time; allow it under System Settings > Privacy & Security > Open Anyway.

**iPhone** (iOS 16 or later): the `.ipa` is unsigned, so it has to be signed with your own Apple ID, using a sideloading tool or by building from source as below.

## Controls

| | Xbox | PS5 | Switch | Keyboard | iPhone / Android |
|---|---|---|---|---|---|
| Fly | Left stick | Left stick | Left stick | WASD | Left stick or tilt |
| Power | RT / LT | R2 / L2 | ZR / ZL | Up / Down | Slider |
| Rudder | LB / RB | L1 / R1 | L / R | Left / Right | RUD buttons |
| Bomb | B | Circle | A | Space | BOMB |
| Chaff | A | Cross | B | Shift | CHAFF |
| Map range | X | Square | Y | M | Tap the map |
| Camera | Y | Triangle | X | C | PILOT / CHASE |
| Pause | Menu | Options | + | Esc | II |

The bottom of the power range is the speed brake. Landing gear is automatic.

## Build

Open `DanceWithSams.xcodeproj` in Xcode. For iPhone, choose your own team under Signing & Capabilities and use your own bundle identifier; for the Mac, pick the "My Mac (Mac Catalyst)" destination. The project file is generated from `project.yml` with [XcodeGen](https://github.com/yonaskolb/XcodeGen).

`Tests/run.sh` runs the simulation checks, including test pilots that fly every stage on Medium. `LEVEL=0` to `LEVEL=3` picks Easy, Medium, Hard or Top Gun.

**Windows**: native C++20 / Direct3D 11 / Direct2D port in `Windows/`. Build with MinGW-w64 via `Windows/build.ps1` (add `-RunTests` to run the C++ simulation suite and `-Package` to create the release zip), or open `Windows/CMakeLists.txt` with CMake / Visual Studio.

**Android**: native C++20 / OpenGL ES 3.0 / AAudio + Kotlin port in `Android/` (minSdk 33 / Android 13+, sharing the C++ simulation core, textures and meshes from `Windows/src/`). Build via `Android/build.ps1` or open `Android/` in Android Studio.
