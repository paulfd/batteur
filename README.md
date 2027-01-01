# Batteur library and LV2 plugin

This repository holds the `batteur` library, a backing drum machine that can be controlled using a single switch.
It contains both a shared library version and an LV2 plugin.
It is meant to be used with a drum sound generator within a more global LV2 or Jack session.

You can [try it in your browser](https://paulfd.github.io/batteur/), see [web](web) for how this page is made.

The [iPhone and iPad app](ios) uses the same player and beats. On a Mac with
Xcode, an iOS Simulator runtime, CMake 3.25+ and Python 3, run
`./ios/run.sh iphone` or `./ios/run.sh ipad` from this directory.

Yet to do:
- C API documentation
- Update tests and harden the thing a little bit.

## Beat descriptions

The format is not really final, expect it to maybe evolve until the first "real" release.
This is how it should look for now:

```json
{
    "name": "Surf Beat 1",
    "group": "Pop",
    "bpm" : 160,
    "quarters_per_bar": 4,
    "ending": { "filename" : "Fills/160 Surf 42TF Fill 2.mid" },
    "parts": [
        {
            "name": "Hats",
            "sequence" : { "filename" : "Grooves/160 Surf 42TF Hat.mid", "ignore_bars" : 1, "bars": 4 },
            "fills": [
                { "filename" : "Hat Fills/160 Surf 42TF Hat Fill 1.mid" },
                { "filename" : "Hat Fills/160 Surf 42TF Hat Fill 2.mid" },
                { "filename" : "Hat Fills/160 Surf 42TF Hat Fill 3.mid" },
                { "filename" : "Hat Fills/160 Surf 42TF Hat Fill 4.mid" },
                { "filename" : "Hat Fills/160 Surf 42TF Hat Fill 5.mid" }
            ],
            "transition": { "filename" : "Hat Fills/160 Surf 42TF Hat Fill 6.mid" }
        },
        {
            "name": "Ride",
            "sequence" : { "filename" : "Grooves/160 Surf 42TF Ride.mid", "ignore_bars" : 1 , "bars": 4},
            "fills": [
                { "filename" : "Ride Fills/160 Surf 42TF Ride Fill 1.mid" },
                { "filename" : "Ride Fills/160 Surf 42TF Ride Fill 2.mid" },
                { "filename" : "Ride Fills/160 Surf 42TF Ride Fill 3.mid" },
                { "filename" : "Ride Fills/160 Surf 42TF Ride Fill 4.mid" },
                { "filename" : "Ride Fills/160 Surf 42TF Ride Fill 4.mid" }
            ],
            "transition": { "filename" : "Ride Fills/160 Surf 42TF Ride Fill 5.mid" }
        }
    ]
}
```

A sequence lasts up to the end of the bar holding its last note. `"bars"`
gives it an explicit length instead, that can end with silent bars. MIDI files
are cut after that many bars (once `"ignore_bars"` are skipped); for notes
described within the JSON file (see below), a length too short for them is
ignored.
An intro, fill or transition with an explicit length lasts all its bars, the
next sequence starting on the following bar; without one, it lasts up to the
end of the bar holding its last note (or hands over right away if it ends with
a closing hit on the following bar line).
If its first hit comes late in the bar, the main loop goes on up to that hit: a
fill with a beat of silence and three beats of notes keeps the groove for that
first beat. Asked for past its first hit, a fill or transition joins in right
away at the current place in the bar, or waits for the next bar in the last 0.7
quarter of a bar; an ending always waits, to be heard from its start.
Without one, the main loop goes on up to the first hit of the fill, transition or
ending, which takes over from there. If that hit has already gone by, it joins in
right away, or from the next bar in the last 0.7 quarter of a bar. A pickup in the
last 0.7 quarter of its first bar is only heard when asked for that late too:
earlier, it is skipped to join in right away in the bar that follows.
With or without an explicit length, silent bars at the start of a sequence are left out.

Next to `"intro"` and `"ending"`, an optional `"break"` sequence is a fill common
to all parts. It is not part of the fills that `batteur_fill_in()` cycles
through, and only plays when asked for with `batteur_break()`, or the break switch
of the LV2 plug-in.

A few optional strings tell where a beat comes from, and how it can be shared:

```json
"author": "Jane Doe",
"license": "CC-BY-4.0",
"source": "https://example.com/surf-beats",
"comment": "Loops cut from longer takes, with a new ending."
```

`"license"` is best given as an [SPDX identifier](https://spdx.org/licenses/), and
`"comment"` can hold anything else, such as the changes made to the source. They do
not change how the beat plays. `batteur-serialize` keeps them, and the library gives
them back through `batteur_get_beat_license()` and the like.

You can also use a description within the JSON file. Inline `"notes"` entries
use the compact `[time, duration, number, velocity]` array format; the object
format `{ "time": ..., "duration": ..., "number": ..., "velocity": ... }` is
also accepted. Check out the included beats in the `beats` directory for this.

Each part can also have an accent, a note to play on demand on top of it such as a crash:

```json
"accent": { "number": 49, "velocity": 0.8 }
```

The velocity is optional.

## Changing the feel of a beat

Three settings of the player change any beat while it plays, all from -1 to 1. At 0 the
beat plays as written.

- `batteur_set_busyness()`: going down takes hits out of the main loop, from the ghost notes to
  the offbeats, until only the pulse is left. Going up adds ghost notes around the backbeat, kicks
  that lead to the ones of the beat, and the next subdivision of the hat or the ride if a hand can
  play it at the tempo of the beat. The hits to add and to remove are chosen when the beat loads,
  always in the same way, and follow its swing. They come and go in small steps, spaced
  evenly from one end to the other. Going down also simplifies the fills, the transitions and the
  break: the ghost notes leave first, then the hits between the eighth notes, except for the accents
  and for the first and the last hit. Going up adds nothing to them, and the intro and the ending
  always stay as they are.
- `batteur_set_intensity()`: how hard the drummer hits. Going up leans on the accents, such as the
  backbeat and the kicks on the beats, and leaves the ghost notes and the offbeats behind. The fills
  follow too.
- `batteur_set_tightness()`: how regular the drummer is. Going down moves the hits around by up to
  45 ms and varies their velocities, differently each time the loop plays, while the first beat, the
  backbeat and the kicks on the beats stay within 12 ms. Going up brings the hits to the grid of the
  beat, with its swing, and evens out their velocities. The fills follow too, but keep most of their
  shape.

They can be heard in the [web demo](web), or with the `--busyness`, `--intensity` and `--tightness`
options of the [render demo](#render-demo).

## Serializing beats

There is a development tool that serialize a JSON with midi files to a *monolithic* JSON file in `tools/serialize`:

```sh
batteur-serialize Beat.json Monolithic.json   # or print to the standard output
```

Yamaha style files (`.sty`, `.prs` "pro styles" and the other SFF variants)
can be loaded directly: `batteur_load_beat()`, and therefore the LV2 plug-in
and the development UI, recognize them by their content and accept them
alongside JSON beat descriptions. `batteur-serialize` converts them to the
JSON format:

```sh
batteur-serialize MyStyle.sty MyStyle.json
```

Only the MIDI part of the style is read, and only its two rhythm parts: MIDI
channels 9 and 10, or the channels that the style's CASM chunk routes to them
per section (`CSEG`/`Sdec`). Drum sounds of the Yamaha (XG) drum map that have
a General MIDI counterpart are played by it, and so are those of the Cuban,
Brazilian and Pop Latin percussion kits, which have their own layout. Rhythm
parts that select another voice (melodic instruments, sound effects, kits with
yet another layout) are left out. The sections delimited by the
style markers become the beat: `Main A`..`Main D` are the parts (ordered
A..D), `Fill In XX` sections are fills of part X, `Fill In XY` sections
leading to the next part become the transition of part X (without one, the fill
of the next part is used, or else the one of part X), `Break` (and
`Fill In BA` in 3/4-part styles) is the break, also used as the fill of the parts
that have none, and the first `Intro` and `Ending` sections (preferring variation A) with drums become
the intro and ending. Every section keeps its length, rounded up to whole bars,
even when it ends with silent bars. The initial time signature and tempo of the
style set those of the beat, channel volume and expression (CC 7 / CC 11) are
applied to preserve the rhythm mix (a channel that does not set its volume plays
at the GM default of 100), simultaneous hits of the same drum are
merged into the loudest one, quiet styles are boosted toward the
loudness of the built-in beats without clipping peaks, crash cymbals found in
the style populate each part's accent, and converted beats are
grouped under `"Yamaha"`. The test styles are generated on the fly by
`tests/StyFixtures.cpp`.

## Bundled beats

The [beats](beats) directory holds 16 curated beats to play and to build upon
(original `CC0-1.0` beats plus `Funk.json`, which is cut from the
[Groove MIDI Dataset](https://magenta.tensorflow.org/datasets/groove) by Google LLC under
[Creative Commons Attribution 4.0](https://creativecommons.org/licenses/by/4.0/)).
When sharing or modifying `CC-BY-4.0` beats, keep their `"author"`, `"license"` and `"source"` fields.

## LV2 plugin behavior

Every beat of the `beats` directory is a preset of the LV2 plugin (organized into
banks by `"group"`) and is embedded inside the CLAP plugin via Preset Discovery.

Both plugins share the same engine (`plugins/core/`) and behavior:
- A short press on the main switch triggers a fill; holding (0.75 s to arm, then two beats clamped to 0.85–1.20 s per step) steps through the other parts, and holding one step past the last part cancels back to the current part.
- Double pressing the main switch triggers the ending, which acts as a fill. A beat without an ending stops on the next bar.
- If the ending starts late in the bar, the main loop plays up to it, also when asked for during the intro, a fill or a transition.
- After a fill, a transition or the intro, the part starts from its beginning on the next bar. Without a transition, the next part starts on the next bar too.
- The accent switch plays the accent of the current part, or the note set by the "Accent note" control if the part has none.
- The break switch plays the break of the beat, if it has one. As for a fill, the main loop comes back afterwards.
- **Feel** (`busy`, `intensity`, `tightness` / `Busy`, `Intensity`, `Tightness`): from -1 to 1, make the beat simpler or busier, softer or harder, looser or tighter, also while it plays. At 0, the hits and their strength are as written, and the timing is slightly loose. A tightness of 0.2 plays the written timing.
- **Transport sync** (`transportsync` / `Transport Sync`): optionally auto-starts without intro on host transport play and stops on host transport stop.
- **MIDI trigger keyswitches** (`miditriggers` / `MIDI Triggers`, notes 12–20 = C0–G#0): control the main switch, start, start-without-intro, fill, break, next part, accent, ending, and immediate stop. Non-trigger notes pass through when MIDI passthrough (`midithru` / `MIDI Passthrough`) is enabled.

### LV2 extensions

The LV2 plugin (`plugins/lv2/`, bundle `batteur.lv2`) keeps ports 0–15 backward-compatible,
adds optional ports 16–18 (`transportsync`, `miditriggers`, `midithru`) and 19–21 (`busy`, `intensity`, `tightness`), and supports:
- `pset:Bank` / `pset:Preset` grouped by beat genre
- `state:mapPath` / `state:freePath` / `state:threadSafeRestore` / `state:StateChanged`
- `work:schedule` background beat loading with coalescing and off-thread retirement
- `idisp:interface` / `idisp:queue_draw` Inline Display (Ardour, Mixbus, Carla)
- `hmi:PluginNotification` / `hmi:WidgetControl` MOD HMI hardware LED, value, indicator, and error popup feedback
- `midnam:interface` / `midnam:update` MIDI Naming XML with trigger keyswitches and beat drum notes
- `modgui` pedalboard interface

### CLAP plugin

The native CLAP plugin (`plugins/clap/`, `batteur.clap`) is a note-generator / note-effect
plugin supporting:
- **Preset Discovery** (`CLAP_PRESET_DISCOVERY_FACTORY_ID`): factory soundpacks for all bundled beats plus an optional user beat directory (`~/.local/share/batteur/beats`, `~/Library/Application Support/batteur/beats`, `%APPDATA%/batteur/beats`) for `.json`, `.sty`, and `.prs` files
- **Note Names** (`clap.note-name`) advertising trigger keyswitches and active beat drum names
- **Remote Controls** (`clap.remote-controls`) with `Main`, `Settings` and `Feel` pages
- **Parameters** including direct trigger actions (`Trigger Start`, `Fill`, `Next Part`, `Ending`, `Stop Now`), tempo/transport sync, MIDI triggers/passthrough, output channel, and the feel (`Busy`, `Intensity`, `Tightness`)
- **Versioned JSON state** (`clap.state`) and background worker thread

The plugins and standalone app ship with a Visage-based UI (`plugins/ui/`) designed
in lockstep with the [web UI](web/site/), sharing the `EditorHost` seam in
[`plugins/ui/EditorHost.h`](plugins/ui/EditorHost.h).

## Compilation

You need to have `cmake` (3.19+, or 3.23+ for `BATTEUR_STANDALONE` / `BATTEUR_RENDER`)
installed, as well as a C++17 compiler (and C++20 for the Visage UI and standalone targets).
The cmake options are as follows:

```
BATTEUR_LV2           "Enable LV2 plug-in build [default: OFF]"
BATTEUR_LV2_MOD       "Build the LV2 plug-in without UI (headless / MOD) [default: OFF]"
BATTEUR_LV2_UI        "Build the Visage LV2 UI [default: ON when BATTEUR_LV2 and not BATTEUR_LV2_MOD]"
BATTEUR_CLAP          "Enable CLAP plug-in build [default: OFF]"
BATTEUR_CLAP_UI       "Build the Visage CLAP UI [default: ON when BATTEUR_CLAP]"
BATTEUR_STANDALONE    "Enable the standalone app (sfizz + miniaudio + Visage) [default: OFF]"
BATTEUR_IOS           "Build the iOS app or its native host tests [default: OFF]"
BATTEUR_USE_SYSTEM_LV2 "Use LV2 headers preinstalled on system [default: OFF]"
BATTEUR_LTO           "Enable Link Time Optimization for plugins in Release builds [default: ON]"
BATTEUR_TESTS         "Enable tests build [default: OFF]"
BATTEUR_TOOLS         "Enable tools build [default: OFF]"
BATTEUR_RENDER        "Enable the batteur-render demo tool [default: OFF]"
BATTEUR_SHARED        "Build the library as a shared library [default: ON]"
```

With `BATTEUR_SHARED=OFF` the library is built static instead.

CMake presets (Ninja Multi-Config) are provided for the common configurations,
see `CMakePresets.json`: `linux-ci`, `windows-x64-ci` and `macos-ci` build the
library, LV2 and CLAP plug-ins (with Visage UIs), standalone app, tools and tests
and have matching build/test presets, e.g.:

```sh
cmake --preset linux-ci
cmake --build --preset linux-ci-release
ctest --preset linux-ci-release
```

## Dependencies

Third-party dependencies are managed like in [sfizz](https://github.com/sfztools/sfizz):
packaged dependencies are fetched at configure time with [CPM](https://github.com/cpm-cmake/CPM.cmake) (`cmake/CPM.cmake`, declared in `cmake/BatteurDeps.cmake`):

- [nlohmann/json v3.12.0](https://github.com/nlohmann/json/tree/v3.12.0) — JSON beat descriptions
- [tl::expected v1.3.1](https://github.com/TartanLlama/expected/tree/v1.3.1) — `std::expected` is C++23, we build with C++17
- [Catch2 v3.8.0](https://github.com/catchorg/Catch2/tree/v3.8.0) — tests only
- [fmt v11.2.0](https://github.com/fmtlib/fmt/tree/11.2.0) — development tools only
- [lv2 v1.18.10](https://github.com/lv2/lv2/tree/v1.18.10) — LV2 specification headers (`BATTEUR_LV2=ON`; set `BATTEUR_USE_SYSTEM_LV2=ON` for system headers)
- [clap 1.2.10](https://github.com/free-audio/clap) & [clap-helpers](https://github.com/free-audio/clap-helpers) — CLAP plugin headers (`BATTEUR_CLAP=ON` or `BATTEUR_STANDALONE=ON`)

With plugin UIs (`BATTEUR_LV2_UI=ON` or `BATTEUR_CLAP_UI=ON`) or `BATTEUR_STANDALONE=ON`:

- [Visage](https://github.com/VitalAudio/visage) & [FreeType 2.14.1](https://github.com/freetype/freetype) — C++20 GPU-accelerated UI rendering (Vulkan on Linux, Direct3D 11 on Windows, Metal on macOS)

With `BATTEUR_STANDALONE=ON`, `BATTEUR_RENDER=ON` or `BATTEUR_IOS=ON`:

- [sfizz](https://github.com/sfztools/sfizz) (pinned to a commit of `develop`, for the C API of 2.0 and static FLAC decoding) — SFZ synth rendering the drum sounds

The standalone desktop app and render demo also use these dependencies:

- [miniaudio 0.11.26](https://github.com/mackron/miniaudio) — audio output and WAV writing
- [cxxopts v3.2.1](https://github.com/jarro2783/cxxopts/tree/v3.2.1) — command-line parsing
- [libremidi v5.4.3](https://github.com/celtera/libremidi) (`BATTEUR_STANDALONE=ON` only) — hardware MIDI input

Set `CPM_SOURCE_CACHE` to a local directory to reuse downloads (an `external/cpm-cache`
directory is picked up automatically), or `-DBATTEUR_USE_SYSTEM_DEPS=ON` to prefer
system-installed packages. Dependencies without usable packages stay vendored under
`external/`: [fmidi](https://github.com/jpcima/fmidi) in `external/fmidi` and the
[moodycamel atomic_queue](https://github.com/cameron314/concurrentqueue) SPSC queue in
`external/atomic_queue`.

For offline builds, populate a CPM cache once (e.g. to bundle it into a release tarball
as `external/cpm-cache`):

```sh
cmake -S . -B build-warm -DBATTEUR_DOWNLOAD_DEPENDENCIES_ONLY=ON -DCPM_SOURCE_CACHE=external/cpm-cache
```

then build without any network access:

```sh
cmake --preset linux-ci -DFETCHCONTENT_FULLY_DISCONNECTED=ON
```

To build the libraries and run the tests (from the build directory, where the test fixtures are copied):

```sh
cmake -S . -B build -DBATTEUR_TESTS=ON
cmake --build build
(cd build && ./tests/batteur_tests)
```

`tests/BehaviorT.cpp` describes how a beat is played depending on what is pressed and
when, and `tests/EdgeCasesT.cpp` the finer points. Both go through the C API, and draw
the buttons and the hits as text (see `tests/Timeline.h`):

```cpp
const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.");
CHECK( play(beat, "S.F.....|........")   // Start, then ask for a fill
               == "A.B.3.4.|A.B.C.D." );
```

## Standalone application

With `BATTEUR_STANDALONE=ON` (needs CMake 3.23+; on Linux also `libx11-dev libxrandr-dev
libxcursor-dev libxcb-present-dev libdbus-1-dev libfontconfig1-dev libasound2-dev`),
the standalone `batteur` executable is built from `plugins/standalone/`. It hosts
`ClapPlugin` with `sfizz` (bundled AVL Drumkits Balanced kits copied next to the binary
or into the `.app` bundle), `miniaudio`, `libremidi`, and the shared Visage UI. Its window
has a fixed size, unlike the plug-ins which follow the one of their host.
Its MIDI dialog learns the notes and controllers for the switches, and a controller for each of the three feel
sliders, over a range such as from −20% to +60%. In a plug-in, this is up to the host.

```sh
cmake --preset linux-ci
cmake --build --preset linux-ci-release --target batteur_standalone
./build/linux-ci/batteur --beat beats/Rock.json --sfz /path/to/drums.sfz
```

Command-line flags:

```
-b, --beat FILE        Initial beat file (.json, .sty, .prs)
-s, --sfz FILE         Initial SFZ drum kit (.sfz)
-r, --sample-rate N    Preferred sample rate in Hz
-v, --version          Print version and exit
-h, --help             Print help and exit
```

## Render demo

With `BATTEUR_RENDER=ON` (needs CMake 3.23+), an extra `batteur-render` executable is
built from `render/`. It takes a beat and an SFZ instrument, and plays with them into a
WAV file: the intro, each part with fills between its phrases, a transition to the next
part, accents when landing on a groove, the break if there is one, and the ending.

```sh
cmake -S . -B build-render -DCMAKE_BUILD_TYPE=Release -DBATTEUR_RENDER=ON
cmake --build build-render --target batteur-render
./build-render/render/batteur-render --beat beats/Rock.json --sfz /path/to/drums.sfz --output rock.wav
```

Command-line flags:

```
-b, --beat FILE       batteur beat description file (JSON or Yamaha style)
-s, --sfz FILE        SFZ instrument file
-o, --output FILE     output WAV file (16-bit stereo, peaking at -1 dB)
-d, --duration S      play for at least this long before the ending [default: 60]
-t, --tempo BPM       tempo, 0 for the one of the beat [default: 0]
    --seed N          change it for another performance of the same beat [default: 1]
-r, --sample-rate N   audio sample rate in Hz [default: 48000]
-h, --help            print usage
```

All the parts are played at least once, whatever the duration. The tool prints what is
played when, and warns about notes that the instrument has no sound for. The performance
goes through the library's player, so a render sounds like the plug-in would with the
same presses on the switches.

## Using batteur in another project

The library exports a single CMake target, `batteur::batteur`, with a pure C public
header (`batteur.h`). All of the following consumption paths are supported (and the
`consumer` CI job verifies the installed-package path against `examples/`):

With [CPM](https://github.com/cpm-cmake/CPM.cmake):

```cmake
CPMAddPackage(
    NAME batteur
    GITHUB_REPOSITORY paulfd/batteur
    GIT_TAG master
    OPTIONS "BATTEUR_TESTS OFF" "BATTEUR_LV2 OFF" "BATTEUR_TOOLS OFF" "BATTEUR_EXAMPLES OFF"
)
target_link_libraries(my_app PRIVATE batteur::batteur)
```

With FetchContent:

```cmake
include(FetchContent)
FetchContent_Declare(batteur GIT_REPOSITORY https://github.com/paulfd/batteur GIT_TAG master)
set(BATTEUR_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(batteur)
target_link_libraries(my_app PRIVATE batteur::batteur)
```

As a subdirectory: `add_subdirectory(batteur)` then link `batteur::batteur`.

From an installed package (`cmake --install`):

```cmake
find_package(batteur CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE batteur::batteur)
```

If batteur was built with `BATTEUR_SHARED=OFF`, the consuming project must enable
the `CXX` language, even for a C program.

A minimal wiring example lives in [`examples/play_beat.c`](examples/play_beat.c): load a
beat description, create a player, set the sample rate and a note callback, start, and
call `batteur_tick()` from your audio/MIDI thread.

## CI

The [iOS workflow](.github/workflows/ios.yml) builds the SwiftUI app with
`cmake --preset ios` and Xcode. It tests the mobile engine, verifies the
packaged kits and launches the app on iPhone and iPad simulators.

GitHub Actions builds the library, LV2 and CLAP plug-ins (with Visage UIs), standalone
app, tools, and tests on Linux, Windows, and macOS (`cmake --preset linux-ci` /
`windows-x64-ci` / `macos-ci` with matching build/test presets). The Linux job runs on
native x86-64 and ARM64 runners in Debian Bookworm containers; the ARM64 job targets the
ARMv8-A baseline (Raspberry Pi 3/4/5 in 64-bit mode), with a Debian userspace similar to
Raspberry Pi OS 64-bit. It does not test 32-bit Raspberry Pi OS. Plugin and standalone
binaries are linked statically against the C++ runtime and verified with
`scripts/check-dependencies.sh`, `scripts/check-standalone.sh` (under `xvfb-run` with
`mesa-vulkan-drivers`), `lv2lint`, and `clap-validator`.
CPM dependencies are cached between runs via `CPM_SOURCE_CACHE`, and a dedicated
`linux-offline` job proves the build works fully offline (`-DFETCHCONTENT_FULLY_DISCONNECTED=ON`)
from a warmed CPM cache.

To run the same checks locally on Debian Bookworm (install `build-essential`,
`cmake`, `ninja-build`, `git`, `pkg-config`, `libx11-dev`, `libxrandr-dev`,
`libxcursor-dev`, `libxcb-present-dev`, `libdbus-1-dev`, `libfontconfig1-dev`,
`libasound2-dev`, `mesa-vulkan-drivers`, and `xvfb` first):

```sh
cmake --preset linux-ci
cmake --build --preset linux-ci-release --parallel 2
ctest --preset linux-ci-release
```
