# OvermindCore: working rules

C++17 / Vulkan engine, CMake project `overmindcore`. Keep token use low: do the smallest check that proves the change.

## Tests

- NEVER run the full external suite (about 1,050 tests or more) or AI-vs-AI soak runs during development. The suite
  lives outside this repository, needs a local game install (`SC2Data`) and writes very large logs. Run it only when the
  user asks for it in that session.
- Run only the tests of the changed code, by name or subsystem, and show only the end of the output:
  - PowerShell: `ctest --test-dir <test build> -R "<filter>" --output-on-failure | Select-Object -Last 35`
  - bash: `ctest --test-dir <test build> -R "<filter>" --output-on-failure | tail -n 35`
- Do not rerun a check that passed if nothing it covers has changed.

## Build

- Environment: MSYS2 UCRT64 (`mingw-w64-ucrt-x86_64-gcc`, `-cmake`, `-ninja`, `-pkgconf`, `-protobuf`), Vulkan SDK
  (headers, loader, `glslc`). Without Vulkan or `glslc` the `overmindcore` target does not exist.
- Configure once: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-fmax-errors=5`.
  `-DOMC_API=ON` needs protobuf; `OFF` builds without the API server. Changing flags rebuilds everything.
- Build incrementally, only what changed: `cmake --build build --target omc_core` (also `omc_net`, `omc_render`,
  `omc_api`), or `--target overmindcore` for the client. Never delete `build/` to fix an ordinary error.
- Send output to a file; on failure read only its first errors (`head -n 50` / `Select-Object -First 50`).
- Warnings are errors. New `.cpp` files and shaders must be added to `CMakeLists.txt`.
- CI (`.github/workflows/ci.yml`) builds both `OMC_API` settings and all shaders. Do not repeat that locally.

## Search and replies

- Do not scan the whole repository. Pick the subsystem from the map, search there, then read only the lines needed.
- Never print large headers, sources or shaders unless asked. Keep explanations and diffs short.
- After a feature or bugfix is finished, remind the user to run `/clear` before an unrelated task.
- Start background loops, subagents or long jobs only when the task needs them.

## Map

Each engine subsystem has headers in `include/omc/<name>/` and sources in `src/<name>/`.

| Path | Holds |
|---|---|
| `casc`, `formats` | reading the install: storage; maps, models, textures, replays |
| `data` | catalog: units, abilities, upgrades, actors, strings |
| `sim` | deterministic fixed-point simulation; `src/sim/world.cpp` is the centre |
| `ai` | melee AI |
| `script`, `campaign` | script compiler and VM; missions, triggers, natives |
| `app` | game layer and client: match, orders, HUD, menus (`shell_*`), replays |
| `ui`, `render`, `audio` | layouts; Vulkan renderer, actors, animation; mixer and decoders |
| `net`, `api` | lockstep networking; optional API protocol server |
| `platform`, `core`, `asset` | OS layer; shared helpers; asset manager |
| `shaders/` | GLSL, compiled to headers by `glslc` at build time |
| `tools/overmindcore.cpp` | client entry point |
| `assets/`, `third_party/`, `cmake/` | own art; API protocol definitions; build helpers |
| `android/` | Gradle project; the APK holds the engine only |

`include/omc/app/install_ids.hpp` is the single place for the original game's file and folder identifiers.
No game data may be added to this repository or needed by a build.
