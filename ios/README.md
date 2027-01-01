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

## Release archives

The app defaults to `cc.ferrand.batteur.ios`, version 1.0, build 1. Register that
explicit identifier with your publishing team and use it in App Store Connect.
A build under the previous ID is a separate installation with its own preferences
and imported files. Keep the originals in Files if you need to import them again.

While waiting for enrollment, check a device Release build without signing.
This needs full Xcode on a Mac but no connected device.

```sh
./ios/archive.sh --unsigned
```

For a signed archive, add the publishing account in Xcode Settings. Replace
`YOUR_TEAM_ID` below with its Apple Developer team ID. The command allows Xcode
to manage provisioning and checks the resulting signature locally. It does
not upload the build.

```sh
./ios/archive.sh -DBATTEUR_IOS_TEAM=YOUR_TEAM_ID -DBATTEUR_IOS_VERSION=1.0 -DBATTEUR_IOS_BUILD=1
```

These settings and any `-DBATTEUR_IOS_BUNDLE_ID=...` development override
persist in the local CMake cache across builds until changed or reset with
`--fresh`. Verify the identifier printed by the script before distribution.
Increment the build number for a replacement upload, e.g.
`./ios/archive.sh -DBATTEUR_IOS_BUILD=2`. Open the printed `.xcarchive` path
in Xcode Organizer for validation, the privacy report and distribution.
The script checks the archive layout, app identity, version, device families,
icon, privacy manifest, licenses, fonts and kit samples. It also checks that
`dSYMs/Batteur.app.dSYM/Contents/Resources/DWARF/Batteur` has the same UUID
as the executable for each architecture. CI runs these checks on an unsigned
archive. Keep the signed archive for each uploaded build so you can read
its crash reports. A rebuild can have different UUIDs.

### Privacy and distribution review

The [privacy policy](../web/site/ios/privacy.html) and
[support page](../web/site/ios/support.html) deploy with the web demo.
Check the public links in **Audio & MIDI → About and credits** after deployment.
The [manifest](App/PrivacyInfo.xcprivacy) declares no tracking or data collection.
Review the final archive against Apple's
[required reasons](https://developer.apple.com/documentation/bundleresources/describing-use-of-required-reason-api)
before submission.

| Category | Reason | Usage |
| --- | --- | --- |
| UserDefaults | CA92.1 | Session stores the app's beat, kit and pedal settings. |
| SystemBootTime | 35F9.1 | Session and Dial use elapsed time for tempo, gestures and animation. |
| FileTimestamp | C617.1 | KitFiles uses fstat for size and sfizz checks file changes inside the app container. Imported samples are copied before playback. |

Review rights for App Store distribution, particularly whether the store's
usage restrictions and DRM are compatible with the AVL kit terms. The credits
and bundled notices document attribution. They cannot establish permission
for a specific distribution channel.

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
- To pick a part, hold the main pad, Space or a momentary MIDI pedal.
  The first sweep starts immediately. After 750 ms the pad shows **Release for** and the next part's name. Keep holding
  to cycle through the other parts in order. Each step lasts two quarter notes
  (0.85–1.2 seconds). The pad alternates gold and teal, and the matching
  outline marks the part you'll get if you release now. After the last choice,
  release on grey **Cancel** to stay on the current part.
- In wide iPad windows, the dial fills the center between the controls
  and the library. The beat title, tempo and parts stack on the left,
  with **Stop** at the lower right of the dial. In other layouts the parts are
  in a row under the tempo controls.
- Three sliders change the feel of the beat: **Simpler** to **Busier**, **Softer** to **Harder** and **Looser** to
  **Tighter**. In the middle, the beat has its own hits and
  strength, and a slightly loose timing. Double tap a slider to put
  it back there, or tap **Reset** for all of them. The dial follows the sliders:
  hollow dots are hits about to be added, faint ones are about to leave, and
  the arcs show how far a loose hit can move. The iPad always
  shows them. On the iPhone, **Feel** opens them, and has a dot when they have moved.
  They only take room from the dial, so that the switches and **Stop** stay in place.
  While a slider moves, the center of the dial tells what it shows.
- The tempo selector, reset arrow and **Tap** are on the left. **Stop** is
  on the right. Drag the BPM number right or up to speed up and left or down to slow down.
  A short tap opens numeric entry. The − and + buttons adjust by one BPM.
  In compound meters such as 6/8, 9/8 and 12/8, press **Tap** every third
  eighth note starting on 1. Tap on 1 and 4 in 6/8, or 1, 4, 7 and 10 in 12/8.
  In other meters, including 3/8, tap once per number on the dial.
  BPM always counts quarter notes. The reset arrow
  appears when you change the tempo and restores the original value.
- With a keyboard, use Space for the main switch, A for Accent, B for Break,
  T for tempo and Escape to stop.
- On iPhone and in narrow iPad windows, **Audio & MIDI** opens with the drum
  kit chooser. When the beat sidebar is visible, the chooser sits below it.
  Use the device volume buttons for playback level.
- Choose **Drum kit → Export Built-In Kits…** or **Audio & MIDI → About and
  credits → Export Built-In Kits…**. Save the ZIP to Files, including iCloud
  Drive. This works offline with a local destination. The ZIP contains all
  four Tiny SFZ instruments, their FLAC samples, the modification history
  and the original AVL license notice. Imported kits stay private.
  Tap the ZIP in Files to unpack it and keep the sample folders beside the SFZ files.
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
  Scroll down to **MIDI assignments**, tap **Learn** beside an action, then
  press a key or pedal. If Input is Off, select a source above while Learn
  is active. Tap **Cancel** to keep the previous assignment.
  The app remembers the mapping and channel. Use a momentary pedal for holds.
  The sliders learn controllers only, such as an expression pedal (CC11), the
  modulation wheel (CC1) or a knob. Choose their positions at both ends, for
  example from −20% to +60%.
  For Bluetooth MIDI, put the peripheral in
  pairing mode, tap **Pair Bluetooth MIDI**, connect, dismiss the browser
  and select the input or output. Input accepts notes on all channels.
  CC64 defaults to the main switch. MIDI note numbers have built-in shortcuts
  unless you assign that note on the incoming channel. Clearing the assignment
  restores the shortcut. Note 12 operates the main switch, 13 starts playback,
  14 starts without an intro, 15 triggers a fill, 16 triggers a break, 17 moves
  to the next part, 18 plays an accent, 19 starts the ending and 20 stops immediately.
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

- **Batteur-Screenshots** contains layout checks for smaller phones and tablets.
- **Batteur-App-Store** contains native, opaque PNGs for the 6.3-inch iPhone
  (1206 × 2622) and 13-inch iPad (2064 × 2752), including a landscape
  shot for each. Review each image before uploading.

To reproduce the store set on a Mac with a simulator runtime supporting
iPhone 16 Pro and iPad Pro 13-inch (M4) or their successors, run

```sh
cd ios
./build.sh
python3 -B scripts/store_screenshots.py
```

The script creates and removes its own simulators. Use `--device iPhone`
or `--device iPad` to refresh a single folder. For the separate 6.9-inch
slot, use `--device iPhone-Pro-Max` (1320 × 2868). It saves the app window
at native scale under `ios/build/AppStore`. The simulator-only capture mode
plays Rock and holds the main switch through the same engine as a live tap.
The iPad shows its beat library directly, so only iPhone has a separate Beats shot.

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
The app bundles the engine licenses, kit notice, modification history and
[third-party notices](cmake/Notices.cmake) generated from dependency sources.
