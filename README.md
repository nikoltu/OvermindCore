<p align="center">
  <a href="https://ko-fi.com/A2G829QSLU"><img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="Support me on Ko-fi"></a>
</p>

<p align="center">
  <img src="assets/branding/banner.png" width="100%" alt="OvermindCore - Windows and Android">
</p>

<p align="center">
  <b>A classic science-fiction real-time-strategy game on Windows, with Android on the way: an engine written
  from scratch that plays from your own installed copy of the game.</b>
</p>

<p align="center">
  <img alt="Status: alpha" src="https://img.shields.io/badge/status-alpha-orange">
  <img alt="Version v0.2.487-alpha" src="https://img.shields.io/badge/version-v0.2.487--alpha-blue">
  <img alt="Platform: Windows, Android in progress" src="https://img.shields.io/badge/platform-Windows%20%7C%20Android%20(in%20progress)-0078D6?logo=windows&logoColor=white">
  <img alt="Licence: GPL-3.0-or-later" src="https://img.shields.io/badge/licence-GPL--3.0--or--later-blue">
  <img alt="Code: C++17, Vulkan, GLSL" src="https://img.shields.io/badge/code-C%2B%2B17%20%7C%20Vulkan%20%7C%20GLSL-lightgrey">
  <img alt="Game data: not included" src="https://img.shields.io/badge/game%20data-not%20included-critical">
</p>

> [!IMPORTANT]
> **This project contains no game content.** The Windows build (and, later, the Android APK) holds the engine only.
> Units, maps, models, textures, sounds, text and AI scripts are read at run time from **your own, legally owned and
> installed copy of the game**, whose folder you choose when the client starts for the first time. No game data is
> distributed here and none may be requested here.
>
> This project is not affiliated with or endorsed by the original game's publisher.

## Contents

- [What it is](#what-it-is)
- [Screenshots](#screenshots)
- [How it grew](#how-it-grew)
- [Feature status](#feature-status)
- [Requirements](#requirements)
- [Installing and game files](#installing-and-game-files)
- [How it fits together](#how-it-fits-together)
- [Building](#building)
- [Tests](#tests)
- [Project layout](#project-layout)
- [Status and roadmap](#status-and-roadmap)
- [Credits](#credits)
- [Licence and legal notice](#licence-and-legal-notice)

<a id="what-it-is"></a>
<img src="assets/branding/strips/01-what-it-is.png" width="100%" alt="What it is">

OvermindCore is an open-source recreation of a classic science-fiction real-time-strategy engine, written from scratch
in C++17 with a Vulkan renderer. It has two parts:

- **The engine** - reads the game's own data from your installation (storage, catalogs, maps, models, textures,
  sounds, text), runs a deterministic fixed-point simulation of units, abilities, combat, economy and pathing, plays
  the AI, and draws the game with its own Vulkan renderer and HUD.
- **The client** - the front end: game folder setup, main menu, melee setup against the AI, campaign missions, settings,
  loading and result screens, replays and saves. Its windows are built from the layouts in your game data.

The aim is the original game's rules, look and feel, measured against the original step by step, on Windows first and
then on Android phones and tablets.

<a id="screenshots"></a>
<img src="assets/branding/strips/02-screenshots.png" width="100%" alt="Screenshots">

<p align="center">
  <img src="assets/screenshots/action_1.jpg" width="960" alt="Infantry, tanks and a medical ship hold the line against a swarm">
</p>

<table>
  <tr>
    <td width="50%"><img src="assets/screenshots/action_2.jpg" alt="Shields, blink and heavy walkers against a siege line"></td>
    <td width="50%"><img src="assets/screenshots/action_3.jpg" alt="Two storms open the fight against giant beasts"></td>
  </tr>
  <tr>
    <td align="center"><sub>Shields, blink and heavy walkers against a siege line</sub></td>
    <td align="center"><sub>Two storms open the fight against giant beasts</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="assets/screenshots/ingame_cc.png" alt="A melee game against the AI"></td>
    <td width="50%"><img src="assets/screenshots/history/12-phone.jpg" alt="The same engine on an Android phone"></td>
  </tr>
  <tr>
    <td align="center"><sub>A melee game against the AI, main building selected</sub></td>
    <td align="center"><sub>The same engine on an Android phone</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="assets/screenshots/room.jpg" alt="A room between two campaign missions"></td>
    <td width="50%"><img src="assets/screenshots/mission_select.jpg" alt="Choosing a campaign mission"></td>
  </tr>
  <tr>
    <td align="center"><sub>A room between two campaign missions</sub></td>
    <td align="center"><sub>Choosing the next mission and its difficulty</sub></td>
  </tr>
  <tr>
    <td colspan="2"><img src="assets/screenshots/creep.jpg" alt="Creep covers the ground of a base up to the cliffs"></td>
  </tr>
  <tr>
    <td colspan="2" align="center"><sub>Creep covers the ground of a base, under the resources and up to the cliffs</sub></td>
  </tr>
</table>

<p align="center"><sub>All pictures here are drawn by OvermindCore from the game data of an installed copy. Nothing from that
installation is copied into this repository; the pictures show what the engine draws from it, and the game art in them
belongs to its owner.</sub></p>

<a id="how-it-grew"></a>
<img src="assets/branding/strips/13-how-it-grew.png" width="100%" alt="How it grew">

Five months apart: one of the first bases this engine drew in a playable window, and the same kind of base today
on a phone.

<table>
  <tr>
    <td width="50%"><a href="#july-2026"><img src="assets/screenshots/history/02-first-ground.jpg" alt="31 July 2026: a base on bare ground"></a></td>
    <td width="50%"><a href="#december-2026"><img src="assets/screenshots/history/12-phone.jpg" alt="22 December 2026: a base on an Android phone"></a></td>
  </tr>
  <tr>
    <td align="center"><sub><b>31 July 2026</b> - version 0.1.1, day 5</sub></td>
    <td align="center"><sub><b>22 December 2026</b> - on an Android phone, day 149</sub></td>
  </tr>
</table>

Click a picture to jump to its month, then open the month to read it.

<table>
  <tr>
    <td align="center" width="16%"><a href="#july-2026"><img src="assets/screenshots/history/01-first-window.jpg" alt="July"><br><b>July</b></a><br><sub>first window</sub></td>
    <td align="center" width="16%"><a href="#august-2026"><img src="assets/screenshots/history/04-first-real-map.jpg" alt="August"><br><b>August</b></a><br><sub>first real map</sub></td>
    <td align="center" width="16%"><a href="#september-2026"><img src="assets/screenshots/history/05-cliffs.jpg" alt="September"><br><b>September</b></a><br><sub>ground and cliffs</sub></td>
    <td align="center" width="16%"><a href="#october-2026"><img src="assets/screenshots/history/08-race-hud.jpg" alt="October"><br><b>October</b></a><br><sub>look and HUD</sub></td>
    <td align="center" width="16%"><a href="#november-2026"><img src="assets/screenshots/history/11-storm.jpg" alt="November"><br><b>November</b></a><br><sub>full melee</sub></td>
    <td align="center" width="16%"><a href="#december-2026"><img src="assets/screenshots/history/10-first-mission.jpg" alt="December"><br><b>December</b></a><br><sub>missions, phone</sub></td>
  </tr>
</table>

```mermaid
timeline
    title From a file reader to a game
    July 2026 : 27 - the engine is started
              : 31 - first match in a window
    August 2026 : builders, research, abilities
                : first real map on screen
    September 2026 : ground, cliffs, ramps, doodads
    October 2026 : own client, race HUDs
                 : 29 - the project becomes OvermindCore
    November 2026 : 18 - campaign missions start
                  : 30 - v0.2.0, full melee on Windows
    December 2026 : 18 - v0.2.124, fast menus
                  : 22 - first match on a phone
                  : 27 - a room between two missions
                  : 28 - the first mission won by hand
```

<a id="july-2026"></a>
<details>
<summary><b>July 2026 - a white plane and one building</b></summary>

- **27 July** - the work starts: read the game's files from an installed copy and build an engine around them.
- **28 July, v0.1.0** - storage, models, textures and the data catalog can be read, and scenes can be drawn, but there
  is no game yet: the window only shows pictures.
- **31 July, v0.1.1** - the first match in a window, at 22 frames per second. The first picture has no ground texture and
  the base stands beside the map. By the evening of the same day there is ground, a camera that agrees with the
  minimap, and a selection box.

<table>
  <tr>
    <td width="50%"><img src="assets/screenshots/history/01-first-window.jpg" alt="The first game window"></td>
    <td width="50%"><img src="assets/screenshots/history/03-first-selection.jpg" alt="The first selection box"></td>
  </tr>
  <tr>
    <td align="center"><sub>31 July, 12:32 - the oldest picture of the game window</sub></td>
    <td align="center"><sub>31 July, 17:08 - the first selection box</sub></td>
  </tr>
</table>
</details>

<a id="august-2026"></a>
<details>
<summary><b>August 2026 - rules first, looks later</b></summary>

- **7 August, v0.1.2** - workers walk out and build, the AI takes a second base, costs and build times come from the
  game data.
- **14 August, v0.1.3** - research, requirements, ability targeting, cliffs that units can jump, buildings that lift
  off and land.
- **17 August** - a real map is on the screen for the first time: right models and minerals, black holes in the ground
  and white squares where an effect should be.
- **Late August** - behaviour is no longer judged by eye alone but compared with the original through its official API.

<p align="center"><img src="assets/screenshots/history/04-first-real-map.jpg" width="720" alt="The first real map, with drawing errors"></p>
<p align="center"><sub>17 August - the first real map, with everything that was still wrong</sub></p>
</details>

<a id="september-2026"></a>
<details>
<summary><b>September 2026 - the ground becomes a map</b></summary>

- Weeks of measuring: rally points, mining, gas, progress bars, the first morphs.
- **20 September, v0.1.6** - then the big visual push: ground tiles, cliff edges, ramps, doodads and map light, compared
  with the original frame by frame.

<table>
  <tr>
    <td width="50%"><img src="assets/screenshots/history/05-cliffs.jpg" alt="Cliffs and ground"></td>
    <td width="50%"><img src="assets/screenshots/history/06-doodads.jpg" alt="A map full of doodads"></td>
  </tr>
  <tr>
    <td align="center"><sub>Night of 1 October - cliffs being fitted, seams still visible</sub></td>
    <td align="center"><sub>Night of 1 October - a map with its doodads and light</sub></td>
  </tr>
</table>
</details>

<a id="october-2026"></a>
<details>
<summary><b>October 2026 - a client of its own, and a name</b></summary>

- **8 October** - the first own client: menu, match setup, profile, replays. Network games and campaign say "soon".
- **12 October** - by our own eye, in-game frames start to be hard to tell from the original.
- **25 October** - each race has its own HUD console.
- **29 October** - the project gets its name, OvermindCore, its open-source licence and its first public version.

<table>
  <tr>
    <td width="50%"><img src="assets/screenshots/history/07-first-client.jpg" alt="The first client menu"></td>
    <td width="50%"><img src="assets/screenshots/history/08-race-hud.jpg" alt="A HUD console for each race"></td>
  </tr>
  <tr>
    <td align="center"><sub>8 October - the first client menu, our own design</sub></td>
    <td align="center"><sub>25 October - a console for each race</sub></td>
  </tr>
</table>
</details>

<a id="november-2026"></a>
<details>
<summary><b>November 2026 - the whole melee game</b></summary>

- **18 November, v0.1.169** - the first campaign missions run their own scripts; menus are built from the game's own
  layouts.
- **30 November, v0.2.0** - full melee against the computer on Windows, all races, with maps drawn completely. The
  largest release so far: unit animations, death looks, creep that spreads, zones, beams and storms.

<p align="center"><img src="assets/screenshots/history/11-storm.jpg" width="720" alt="A storm hits a group of units"></p>
<p align="center"><sub>30 November - an ability effect built from the game data</sub></p>
</details>

<a id="december-2026"></a>
<details>
<summary><b>December 2026 - missions, network and a phone</b></summary>

- **2 December, v0.2.45** - steadier group movement and fuller missions.
- **9 December, v0.2.80 and v0.2.93** - groundwork for network play: two copies of the game stay in step.
- **18 December, v0.2.124** - in a 1280x720 window, menu screens draw in 7 to 16 ms instead of 179 to over 1300 ms.
- **22 December** - mission objectives, touch control and a network lobby base are in the source, and the engine plays
  its first match on an Android phone.
- **27 December** - a won mission leads to a room with its people, and the next mission is chosen there. The
  source is divided into files by subject, and a match on the tested phone runs about twice as fast.
- **29 December, v0.2.405** - the first three missions are won by hand, from the menu to the bridge of the ship. People in rooms and
  scenes move smoothly, and the room has its star map, armory and research console.
- **1 January, v0.2.487** - the ship between missions has all its rooms, purchases and talks, people speak with moving
  faces, menus and missions can be heard, and the first five missions have been won by hand.

<table>
  <tr>
    <td width="50%"><img src="assets/screenshots/history/10-first-mission.jpg" alt="The first campaign mission"></td>
    <td width="50%"><img src="assets/screenshots/history/09-zerg-base.jpg" alt="A base on creep"></td>
  </tr>
  <tr>
    <td align="center"><sub>2 December - the first mission, with objectives and speech</sub></td>
    <td align="center"><sub>2 December - a base on creep in a melee game</sub></td>
  </tr>
</table>
</details>

<details>
<summary><b>The engine in numbers</b></summary>

Lines in `src`, `include`, `tools` and `shaders`, in thousands:

```mermaid
xychart-beta
    title "Engine source, thousand lines"
    x-axis ["28 Jul", "31 Jul", "14 Aug", "31 Aug", "29 Oct", "30 Nov", "22 Dec", "28 Dec"]
    y-axis "Thousand lines" 0 --> 260
    bar [12, 25, 36, 54, 106, 146, 163, 242]
```

</details>

<a id="feature-status"></a>
<img src="assets/branding/strips/03-feature-status.png" width="100%" alt="Feature status">

Legend: **Working** - in the regular test runs · **In progress** - partly built, not finished or not fully verified ·
**Planned** - decided, not built.

| Area | Feature | Status | Notes |
|---|---|---|---|
| Game data | Game folder setup on first start, read in place | Working | Your installed copy; nothing is copied |
| Client | Main menu, melee setup, settings, loading, result | Working | |
| Client | Menus built from the game's layout data | In progress | Match menu, lobby, score, replay and campaign windows redrawn; small ornaments still differ |
| Game | Melee against the AI, all three races | Working | Played end to end in the regular soak runs |
| Game | Abilities, spells, passives and their visuals | In progress | Measured against the original, ability by ability |
| Game | Production, structures, add-ons, upgrades | In progress | Audited against the game data tables |
| Game | Campaign missions and their scripts | In progress | First mission won by hand from the menu to the room after it; later missions run in part |
| Game | Rooms between missions | In progress | The first room: people, talks, objects on the walls, mission selection; star map, armory and research are new; films are not finished |
| Game | Replays and saves (own order log) | Working | Also inside campaign missions, with automatic saves |
| Simulation | Determinism (fixed point, state hash) | Working | |
| Rendering | Vulkan renderer, effects, HUD from game data | In progress | |
| Platform | Windows 10 / 11 | Working | |
| Platform | Android phones and tablets with a Snapdragon processor | In progress | Matches on a phone at about 40 frames a second; engine only in the APK, game data read from your copy |
| Platform | Android devices with other chips (Exynos, Mali graphics and the rest) | Community only | Not supported and not tested |
| Platform | Touch and pen control | In progress | Three layouts: Double tap, Classic, Smart; keyboard and mouse unchanged |
| Platform | macOS and Linux | Community only | Not supported and not tested |
| Tooling | Machine-learning API protocol (optional) | Working | `-DOMC_API=ON` |
| Multiplayer | LAN | In progress | One to eight seats, lobby, chat, vote on a lost player and a way back into the match; not yet tried on many different computers |

<a id="requirements"></a>
<img src="assets/branding/strips/04-requirements.png" width="100%" alt="Requirements">

**To play**

- Windows 10 or 11, a Vulkan-capable GPU.
- Your own installed copy of the game (the folder that contains `SC2Data`). Supported game build: 5.0.17.98745.

**To build**

- MSYS2 UCRT64 with GCC (C++17), CMake 3.16 or newer, Ninja, pkgconf.
- Vulkan SDK (headers and `glslc`).
- Optional: Protocol Buffers, for the API protocol.

```bash
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
          mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-protobuf
```

<a id="installing-and-game-files"></a>
<img src="assets/branding/strips/05-installing-and-game-files.png" width="100%" alt="Installing and game files">

1. Build the client (see [Building](#building)).
2. Start `build/overmindcore_v<version>-<stage>.exe`. On first start it asks for your game installation folder and
   remembers it in `%APPDATA%\OvermindCore\config.txt`.
3. The client only reads the game folder. Settings, replays and saves are kept in the client's own folder.

<a id="how-it-fits-together"></a>
<img src="assets/branding/strips/06-how-it-fits-together.png" width="100%" alt="How it fits together">

```mermaid
flowchart LR
    install["Your installed game<br/>(data, maps, models, sounds, text)"] --> formats["Storage and file formats"]
    formats --> catalog["Data catalog"]
    catalog --> sim["Simulation<br/>(deterministic, fixed point)"]
    ai["AI"] --> sim
    sim --> game["Game layer<br/>(orders, HUD, effects)"]
    game --> render["Vulkan renderer"]
    game --> audio["Audio"]
    game --> client["OvermindCore client<br/>(menus, settings, match)"]
    api["API protocol<br/>(optional)"] -.-> game
```

To find and read your installation, the engine uses the file and folder names of the original game's data (for
example the data folder and the map file extension). They are collected in `include/omc/core/install_ids.hpp`.

<a id="building"></a>
<img src="assets/branding/strips/07-building.png" width="100%" alt="Building">

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target overmindcore
```

The client is written to `build/overmindcore_v<version>-<stage>.exe`. The API protocol is an optional build feature
(`-DOMC_API=ON` / `OFF`).

On Android only devices with a **Snapdragon** processor are supported. Exynos, chips with Mali graphics and all others are
not supported and not tested; support for them, as for macOS and Linux, can come only from the community.

The Android project is in `android/` (NDK 26.3, CMake 3.22.1, Java 17):

```bash
cd android
bash gradlew assembleDebug
```

The build stops if a file of the original game is found in the APK. GitHub Actions builds the Windows client and all
shaders on every push to `main`, and the APK on request.

<a id="tests"></a>
<img src="assets/branding/strips/08-tests.png" width="100%" alt="Tests">

The engine is checked by a separate test and measurement suite (more than 2,300 tests: unit, value and live tests that
run the engine on real maps from the game data, plus long AI-vs-AI soak runs and side-by-side comparisons with the
original). It needs the game data and is kept outside this repository so that nothing derived from the game is
published here.

<a id="project-layout"></a>
<img src="assets/branding/strips/09-project-layout.png" width="100%" alt="Project layout">

| Folder | What is in it |
|---|---|
| `src/`, `include/omc/` | Engine sources, by subsystem: `casc` and `formats` (reading the install), `data` (catalog), `sim` (simulation), `ai`, `render`, `audio`, `ui`, `app` (game layer and client), `campaign`, `script`, `net`, `platform`, `api`, `core`, `asset` |
| `shaders/` | GLSL shaders, compiled with `glslc` |
| `tools/` | The client's entry point |
| `assets/` | The project's own art: icons, emblem, loading splash, README banner and strips, Android launcher icons, screenshots |
| `android/` | Android project; the APK holds the engine only |
| `third_party/` | API protocol definitions |
| `cmake/` | Build helpers |

<a id="status-and-roadmap"></a>
<img src="assets/branding/strips/10-status-and-roadmap.png" width="100%" alt="Status and roadmap">

- **0.2 (now)** - full melee and custom games against the AI with all races on Windows, with complete map drawing.
- **0.3 (next)** - the whole first campaign, won by hand with every talk and room between its missions.
- **In work alongside** - LAN games, Android and touch control.
- **1.0** - the full melee engine. The complete campaigns follow after it.

<a id="credits"></a>
<img src="assets/branding/strips/11-credits.png" width="100%" alt="Credits">

Third-party components and their licences are listed in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md): the
public API protocol definitions, Protocol Buffers, Abseil and Vulkan headers, and the MinGW-w64 / GCC runtimes.

<a id="licence-and-legal-notice"></a>
<img src="assets/branding/strips/12-licence-and-legal-notice.png" width="100%" alt="Licence and legal notice">

OvermindCore is licensed under the GNU General Public License v3.0 or later (SPDX-License-Identifier:
GPL-3.0-or-later); see [`LICENSE`](LICENSE). The licence covers only this project's code and art; it grants no rights
to the original game's code, data or assets, which belong to their owner. This project contains no game content and is
not affiliated with or endorsed by the original game's publisher.
