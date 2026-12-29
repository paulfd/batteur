# Batteur for iPhone and iPad

This is a SwiftUI port of Batteur for iOS and iPadOS 17 or newer. It links the same
C++ player and plug-in core as the desktop app. sfizz plays the four AVL Balanced kits
through AVAudioEngine. The app works offline after installation.

## Run on a Mac

Install Xcode 16 or newer, an iOS Simulator runtime, CMake 3.25 or newer
(`brew install cmake`) and Python 3. The app uses the [shared player](../plugins/core),
[beats](../beats), [fonts](../plugins/ui/resources) and [drum kits](../web/site/kits)
in this checkout. The scripts cache third-party CPM downloads in `ios/build/cpm`
unless you set `CPM_SOURCE_CACHE`.

Run these commands from the repository root.

| Command | What it does |
| --- | --- |
| `./ios/run.sh iphone` | Build and open the app in Device Hub or Simulator. This is also the default for `./ios/run.sh`. |
| `./ios/run.sh iphone --audio-midi` | Open the Audio & MIDI sheet directly. |
| `./ios/run.sh ipad` | Build and open the iPad simulator. |
| `./ios/run.sh ipad --landscape` | Open in landscape, preferring an 11-inch simulator if no iPad is booted. |
| `./ios/build.sh` | Generate the Xcode project and build the unsigned simulator app. |
| `./ios/test.sh` | Run simulator selection, Swift control and native audio tests. |

The launcher uses Device Hub on Xcode 27 and Simulator on earlier versions.
It launches Batteur with `simctl` before opening the window. If the window does
not appear, select the booted device in Device Hub or Simulator.

The phone launcher prefers the iPhone 13 mini. It creates that simulator if an
installed runtime supports it, otherwise it uses an available iPhone. Pass
`--no-build` after the device family to launch an existing build. Normal runs
regenerate the project so newly added source files are included after a pull.

To use the Xcode IDE instead, run `cmake --preset ios` and
`open ios/build/xcode/batteur.xcodeproj`. Select **BatteurApp**, choose your
destination and press **⌘R**. For a real device, enable Developer Mode if
prompted, add your Apple Account in Xcode Settings and select your team and
a unique bundle identifier under **Signing & Capabilities**. Regeneration may
overwrite changes made only in Xcode.

### If CMake cannot identify the C or C++ compiler

If `ios/build/xcode/CMakeFiles/CMakeConfigureLog.yaml` mentions a missing
`CoreSimulator.framework` or `IDESimulatorFoundation`, complete Xcode setup
and verify the simulator tools before reconfiguring:

```sh
sudo xcodebuild -runFirstLaunch
xcrun simctl list runtimes
cmake --fresh --preset ios
```

If the runtime list has no iOS entry, install an iOS Simulator runtime from
Xcode Settings under Components or run `xcodebuild -downloadPlatform iOS`.

### Development builds

The `ios` preset enables `BATTEUR_IOS` for the Xcode generator. The app
automatically includes changes under `beats/` when you rebuild. To try a
local sfizz checkout, run `./ios/build.sh -DCPM_sfizz_SOURCE=/absolute/path/to/sfizz`.
Use `./ios/build.sh --fresh` to restore the shared pin.

The [icon source](App/AppIcon.svg) uses the same five concentric tracks as the dial.
After changing it, export the opaque app icon from the repository root with Inkscape.

```sh
inkscape ios/App/AppIcon.svg --export-png-color-mode=RGB_8 \
  --export-filename=ios/App/Assets.xcassets/AppIcon.appiconset/AppIcon.png
```

## Play and connect

- Pick one of 16 built-in beats from **Beats** or the sidebar. Batteur opens
  with **Rock** if there’s no saved beat in the current bank.
  During playback the new beat starts
  at the next bar. Tap the pending beat to cancel. Import a self-contained JSON,
  STY or PRS file from Files with the folder button. Files that reference other
  files may need additional access.
- Tap **Start** to play the intro. Tap the same pad for a fill or double tap
  to end. The smaller controls play an accent or a break when available.
  Hold the beat title for direct actions such as skipping the intro.
  **Stop** appears during playback and ends it immediately.
- To pick a part, hold the main pad, Space or a momentary MIDI pedal. After
  750 ms the pad shows **Release for** and the next part's name. Keep holding
  to cycle through the other parts in order. Each step lasts two quarter notes
  (0.85–1.2 seconds). The pad alternates gold and teal, and the matching
  outline marks the part you'll get if you release now. After the last choice,
  release on grey **Cancel** to stay on the current part.
- In wide iPad windows, the dial fills the center between the controls
  and the library. The beat title, tempo and parts stack on the left,
  with **Stop** at the lower right of the dial. In other layouts the beat
  title and parts sit above the tempo controls.
  The tempo selector, reset arrow and **Tap** are on the left. **Stop** is
  on the right. Hold the BPM number until it highlights, then drag right or
  up to speed up and left or down to slow down.
  A short tap opens numeric entry. The − and + buttons adjust by one BPM.
  Tap **Tap** once per number on the dial.
  In 6/8 each tap is an eighth note. The reset arrow appears when you change
  the tempo and restores the original value.
- With a keyboard, use Space for the main switch, A for Accent, B for Break,
  T for tempo and Escape to stop.
- On iPhone and in narrow iPad windows, **Audio & MIDI** opens with the drum
  kit chooser. When the beat sidebar is visible, the chooser sits below it.
  Use the device volume buttons for playback level.
- To use a sample-based kit from iCloud Drive or another Files location, open
  **Drum kit → Import SFZ Folder…**. Pick the unzipped folder containing the
  SFZ, samples and any included files. Keep their relative paths intact.
  If there are multiple SFZ files, select the instrument you want.
  For a self-contained instrument, use **Import SFZ File…** instead.
  Batteur copies only the files the instrument uses for offline playback.
  It remembers the selection between launches. To free space, switch to another
  kit and use **Remove Imported Kit**. The originals stay in Files.
- In **Audio & MIDI**, tap the route picker beside the current audio output
  to choose speakers or headphones. Select the MIDI input and output here too.
  Open **MIDI assignments**, select **Learn** and press a key or controller to assign it.
  The app remembers the mapping and channel. Use a momentary pedal for holds.
  For Bluetooth MIDI, put the peripheral in
  pairing mode, tap **Pair Bluetooth MIDI**, connect, dismiss the browser
  and select the input or output. Input accepts notes on all channels.
  By default CC64 and note 12 act as the main switch. Notes 13–20 trigger start, start
  without intro, fill, break, next part, accent, ending and immediate stop.
  Other notes play the local kit. Generated MIDI goes to the chosen destination
  on channel 10 alongside local audio.
- For Bluetooth audio, pair headphones or a speaker in iOS Settings, then select
  the output with the route button or Control Center. Bluetooth audio latency
  varies by device. Use wired audio for timing-sensitive performance.

## Downloads

Open a successful [iOS simulator build](https://github.com/paulfd/batteur/actions/workflows/ios.yml)
on GitHub and scroll to **Artifacts**. Sign in to download the ZIPs.

- **Batteur-iOS-Simulator.zip** contains the unsigned simulator app with all four
  kits in `Batteur.app/kits`. Use Xcode for a signed build on an iPhone or iPad.
- **Batteur-Tiny-Kits.zip** contains the same four SFZ instruments, FLAC sample
  folders and license notices. Extract the entire `kits` folder before opening
  an SFZ so its relative sample paths still work.

- **Batteur-Screenshots** contains iPhone and iPad screenshots.

## Checks

The macOS workflow builds the simulator app and verifies its executable and kit
resources. A physical device is needed to check pairing, timing, audio route
changes, interruptions and reconnecting a pedal. Try both orientations and iPad
Split View. Disconnect headphones while playing and check that playback stops.

On Linux, `./ios/test.sh` runs the simulator selection and native engine tests,
plus the Swift control tests if `swiftc` is available. The engine check covers
all bundled beats, kit rendering, MIDI events, stepped holds and bar-line changes. Compiling
and launching the SwiftUI app requires macOS.

## Credits

Batteur is by Paul Ferrand and contributors. sfizz is by the SFZTools contributors.
The bank includes 15 original CC0 beats and **Funk**, adapted from Drummer 8
of the [Groove MIDI Dataset](https://magenta.tensorflow.org/datasets/groove)
by Google LLC under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
The AVL Drumkits Balanced samples are modified versions of Glen MacArthur’s kits
under [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/).
The app bundles the engine licenses, kit notice and modification history.
