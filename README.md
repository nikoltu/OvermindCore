<p align="center">
  <img src="assets/branding/banner.png" width="100%" alt="OvermindCore - Windows and Android">
</p>

<p align="center">
  <b>A classic science-fiction real-time-strategy game on Windows, and later on Android: an engine written from
  scratch that plays from your own installed copy of the game.</b>
</p>

<p align="center">
  <img alt="Status: alpha" src="https://img.shields.io/badge/status-alpha-orange">
  <img alt="Version v0.1.169-alpha" src="https://img.shields.io/badge/version-v0.1.169--alpha-blue">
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
- **The client** - the front end: game folder setup, main menu, melee setup against the AI, settings, loading and
  result screens, replays and saves. It reads its look from your game data where it can.

The aim is the original game's rules, look and feel, measured against the original step by step, on Windows first and
then on Android tablets.

<a id="screenshots"></a>
<img src="assets/branding/strips/02-screenshots.png" width="100%" alt="Screenshots">

<p align="center">
  <img src="assets/screenshots/ingame_cc.png" width="960" alt="A melee game against the AI, Command Center selected">
</p>

<p align="center"><sub>A melee game against the AI at 1:15, Command Center selected, rendered by OvermindCore from the
game data of an installed copy. Nothing from that installation is copied into this repository; the screenshot shows
what the engine renders from such an installation, and the game art in it belongs to its owner.</sub></p>

<a id="feature-status"></a>
<img src="assets/branding/strips/03-feature-status.png" width="100%" alt="Feature status">

Legend: **Working** - in the regular test runs · **In progress** - partly built, not finished or not fully verified ·
**Planned** - decided, not built.

| Area | Feature | Status | Notes |
|---|---|---|---|
| Game data | Game folder setup on first start, read in place | Working | Your installed copy; nothing is copied |
| Client | Main menu, melee setup, settings, loading, result | Working | Look taken from the game data is in progress |
| Client | Menus built from the game's layout data | In progress | |
| Game | Melee against the AI, all three races | Working | Played end to end in the regular soak runs |
| Game | Abilities, spells, passives and their visuals | In progress | Measured against the original, ability by ability |
| Game | Production, structures, add-ons, upgrades | In progress | Audited against the game data tables |
| Game | Campaign missions and their scripts | In progress | Own script runtime being built; campaign list read from the data |
| Game | Replays and saves (own order log) | Working | |
| Simulation | Determinism (fixed point, state hash) | Working | |
| Rendering | Vulkan renderer, effects, HUD from game data | In progress | |
| Platform | Windows 10 / 11 | Working | |
| Platform | Android tablets, touch and pen | In progress | Engine only in the APK; game data read from your copy |
| Tooling | Machine-learning API protocol (optional) | Working | `-DOMC_API=ON` |
| Multiplayer | LAN | Planned | |

<a id="requirements"></a>
<img src="assets/branding/strips/04-requirements.png" width="100%" alt="Requirements">

**To play**

- Windows 10 or 11, a Vulkan-capable GPU.
- Your own installed copy of the game (the folder that contains `SC2Data`). Supported game build: 5.0.17.98310.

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
example the data folder and the map file extension). They are collected in `include/omc/app/install_ids.hpp`.

<a id="building"></a>
<img src="assets/branding/strips/07-building.png" width="100%" alt="Building">

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target overmindcore
```

The client is written to `build/overmindcore_v<version>-<stage>.exe`. The API protocol is an optional build feature
(`-DOMC_API=ON` / `OFF`).

<a id="tests"></a>
<img src="assets/branding/strips/08-tests.png" width="100%" alt="Tests">

The engine is checked by a separate test and measurement suite (about 1,050 tests: unit, value and live tests that
run the engine on real maps from the game data, plus long AI-vs-AI soak runs and side-by-side comparisons with the
original). It needs the game data and is kept outside this repository so that nothing derived from the game is
published here.

<a id="project-layout"></a>
<img src="assets/branding/strips/09-project-layout.png" width="100%" alt="Project layout">

| Folder | What is in it |
|---|---|
| `src/`, `include/omc/` | Engine sources, by subsystem: `casc` and `formats` (reading the install), `data` (catalog), `sim` (simulation), `ai`, `render`, `audio`, `ui`, `app` (game layer and client), `campaign`, `platform`, `api`, `core`, `asset` |
| `shaders/` | GLSL shaders, compiled with `glslc` |
| `tools/` | The client's entry point |
| `assets/` | The project's own art: icons, emblem, loading splash, README banner and strips, Android launcher icons, screenshots |
| `third_party/` | API protocol definitions |
| `cmake/` | Build helpers |

<a id="status-and-roadmap"></a>
<img src="assets/branding/strips/10-status-and-roadmap.png" width="100%" alt="Status and roadmap">

- **0.1.x (now)** - melee against the AI on Windows, matched to the original step by step.
- **0.2** - playable 1v1 against the AI with all races on Windows and a real Android tablet, full test suite green.
- **Later** - campaigns, LAN games, Android maturity, then the 1.0 release of the full melee engine.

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
