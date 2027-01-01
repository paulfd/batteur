# Agent Guidelines for `batteur`

## Build & Integration Contracts

Before modifying CMake scripts, dependencies, compiler flags, targets, or CI workflows, **read [`README.md`](README.md)**.

- Respect all build avenues and CMake options documented in [`README.md`](README.md): `BATTEUR_LV2`, `BATTEUR_LV2_MOD`, `BATTEUR_LV2_UI`, `BATTEUR_CLAP`, `BATTEUR_CLAP_UI`, `BATTEUR_STANDALONE`, `BATTEUR_TESTS`, `BATTEUR_TOOLS`, `BATTEUR_RENDER`, `BATTEUR_SHARED` (shared library by default, static with `BATTEUR_SHARED=OFF`).
- Respect the CMake presets in [`CMakePresets.json`](CMakePresets.json) (`linux-ci`, `windows-x64-ci`, `macos-ci` and their `-release` build/test presets).
- Respect the CI matrix in [`.github/workflows/ci.yml`](.github/workflows/ci.yml): native amd64 and arm64 (ARMv8-A baseline) Linux runners in Debian Bookworm containers, plus Windows x64 and macOS runners.
- Dependencies are declared in [`cmake/BatteurDeps.cmake`](cmake/BatteurDeps.cmake): packaged ones via CPM (`cmake/CPM.cmake`, honoring `CPM_SOURCE_CACHE`, `BATTEUR_USE_SYSTEM_DEPS`, and `BATTEUR_USE_SYSTEM_LV2`), the rest vendored under `external/`. Core library and DSP plugins build as C++17; Visage UI and standalone targets build as C++20. Offline builds: warm a cache with `-DBATTEUR_DOWNLOAD_DEPENDENCIES_ONLY=ON -DCPM_SOURCE_CACHE=<dir>` (an `external/cpm-cache` directory is picked up automatically), then configure with `-DFETCHCONTENT_FULLY_DISCONNECTED=ON`; the `linux-offline` CI job verifies this.
- Preserve the downstream consumption contract documented in [`README.md`](README.md#using-batteur-in-another-project): the `batteur::batteur` target must remain usable via `CPMAddPackage`, `FetchContent`, `add_subdirectory()`, and `find_package(batteur CONFIG)` (the `consumer` CI job enforces the installed-package path against `examples/`).
- If a change requires altering, restricting, or dropping any documented avenue or requirement, **stop and ask the user to confirm first**, and update [`README.md`](README.md) once confirmed.
- After modifying build scripts or dependencies, verify the affected paths locally using the commands in [`README.md`](README.md): `cmake --preset linux-ci`, `cmake --build --preset linux-ci-release`, `ctest --preset linux-ci-release`.

## Coding & Real-Time Audio Rules

Follow the C++17 coding style in [`.clang-format`](.clang-format) (WebKit-based, 4-space indent, no column limit).

- The LV2 `run()`, CLAP `process()`, and standalone audio callbacks drive `batteur::plugin::Core::process()` / `Player::tick()` / `KitManager::renderBlock()` on the real-time audio thread: never allocate heap memory, throw exceptions, perform I/O, or block on locks there. Control changes go through the lock-free SPSC queue (`Player::messages`), beat parsing, SFZ kit loading, and retired object destruction run on background threads, and the note callback is guarded with `std::try_to_lock` and skipped when the lock is unavailable.
- Never renumber existing LV2 ports 0–21 or CLAP parameter IDs 0–17.
- Keep the public C header [`src/batteur.h`](src/batteur.h) free of C++ and third-party header dependencies.
- Add a blank line after unbraced single-statement `if`, `for`, or `while` statements before any following statement (unless immediately followed by a closing `}`).

## Keeping the Interfaces in Lockstep

The web demo (`web/site/`), the plugins and standalone (`plugins/ui/`) and the iOS app (`ios/App/`) are three versions of the same interface. A change to what one of them shows, says or does goes to all three in the same pull request. If one has to differ, say why in the pull request.

| | Web | Plugins and standalone | iOS |
|---|---|---|---|
| Dots and arcs of the dial | `dial-model.js` | `DialModel.h` | `DialModel.h`, through `ios/Engine/Engine.cpp` |
| Drawing of the dial | `dial.js` | `Dial.cpp` | `Dial.swift` |
| Sliders, and what the dial says about them | `main.js` (`FEEL`, `hintOf()`) | `NowPanel.cpp`, `GestureLogic.h` (`feelHint()`) | `Feel.swift`, `Performance.swift` (`Feel`) |
| Gestures of the main switch | `hold.js`, `main.js` | `GestureLogic.h` | `GestureLogic.h` |
| MIDI assignments | `midi.js` | the host, or `MidiMapper.cpp` and `Panels.cpp` in the standalone | `Connections.swift`, `Performance.swift` (`PedalMap`) |

- [`tests/files/dial.json`](tests/files/dial.json) holds what the dial shows for a few beats and settings. `tests/UiLogicT.cpp` and `web/tests/dial.test.mjs` both check it. When the dial changes, update both models and these cases, never the cases alone to make one side pass.
- The words on the screen are the same everywhere: labels, hints, and the subtitle.
- The performance controls (main switch, accent, break, stop, tap) never move. Starting, stopping, opening the sliders, resetting them, changing parts or showing what comes next takes room from the dial, or has its own room from the start. `web/tests/site.test.mjs` checks it on the web.
- A change also has to work on the smallest phone (320 × 568) and in landscape (844 × 390), with touch areas of at least 44 points.
