# Plugin UI seam (Visage)

This directory prepares the interface for the optional Visage-based plugin UI
(`BATTEUR_PLUGIN_UI`), modeled on [`sfztools/sfizz-ui`](https://github.com/sfztools/sfizz-ui)
and visually inspired by the [web UI](../../web/site/).

The UI will depend only on `EditorHost` (`EditorHost.h`) and the value types in
`plugins/core/Types.h` / `plugins/core/BundledBeats.h`:

- Circular bar dial: `BeatInfo::preview` (first bar of part 0), `PlaybackState::barPosition`,
  and live hits drained from `EditorHost::drainHits()`.
- Beat browser: `EditorHost::bundledBeats()` grouped by `BundledBeat::family`, plus
  external `.json` / `.sty` / `.prs` files via `loadBeatFile()`.
- Parts strip & status indicator: `BeatInfo::parts`, `PlaybackState::partIndex`,
  `PlaybackState::fillIndex`, and `PlaybackState::status`.
- Single-switch gesture pad, accent/break triggers, tempo controls, and DAW sync toggles:
  `triggerAction()`, `beginEdit()` / `setParam()` / `endEdit()`.

In CLAP, `ClapPlugin` can implement `EditorHost` directly with thread-safe queues.
In LV2, `Lv2Ui` will bridge `EditorHost` over `atom:eventTransfer` messages through the host.
