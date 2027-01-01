# Plugin & Standalone UI (Visage)

This directory implements the shared Visage-based UI used by the LV2 plugin,
the CLAP plugin, and the standalone application, modeled on
[`sfztools/sfizz-ui`](https://github.com/sfztools/sfizz-ui) and kept in lockstep
with the [web UI](../../web/site/).

The UI depends only on `EditorHost` (`EditorHost.h`), optional
`StandaloneSettings` (`StandaloneSettings.h`), and value types in
`plugins/core/Types.h` / `plugins/core/BundledBeats.h`:

- **Circular bar dial** (`DialModel.h`, `Dial.cpp`): `BeatInfo::loops` (first bar of part 0 while stopped),
  `PlaybackState::barPosition`, sweeping trail, ring labels, and live hits drained from `EditorHost::drainHits()`.
  It shows what the feel changes right away: sizes, hits about to come (hollow) or leave (faint), and how far a loose
  hit can move (arcs). `DialModel::dots()` computes it, also for the iOS app.
- **Beat browser** (`BeatBrowser.cpp`): `EditorHost::bundledBeats()` grouped by `BundledBeat::family`,
  next-beat bar-line badge, click-active-to-cancel, plus external `.json` / `.sty` / `.prs` files via `loadBeatFile()`.
- **Now panel** (`NowPanel.cpp`): beat title, tempo stepper/scrubber/editor, reset-to-beat-tempo icon,
  tap tempo (`TapTempo.h`, `T`), and parts strip highlighting current & coming parts.
  In compound meters such as 6/8, 9/8 and 12/8, tap every third eighth note starting on 1.
  The display still shows quarter notes per minute.
  Three sliders under the title change the feel (`ParamId::Busyness`, `Intensity`, `Tightness`),
  as in the web UI. While one moves, `feelHint()` tells what the dial shows of it in the center.
- **Gesture switch bar** (`GestureLogic.h`, `SwitchBar.cpp`): main single-switch gesture pad (`Space`)
  with press/hold/double-press legends, tempo-clamped stepped hold sweep (0.75 s initial hold,
  0.85–1.20 s per part tier with live next-part hints and final cancel tier), accent crash (`A`), and
  conditional break button (`B`, visible only when `BeatInfo::hasBreak` is true).
- **Dialogs** (`Panels.cpp`): About & credits, MIDI learn/clear with a range per slider (standalone), Audio device/buffer
  settings (standalone), and Settings (UI zoom, transport/tempo sync, MIDI triggers/passthrough, output channel, accent note).

In CLAP, `ClapPlugin` implements `EditorHost` directly with lock-free queues (`UiQueue.h`).
In LV2, `Lv2UiBridge` bridges `EditorHost` over `atom:eventTransfer` messages through the host.
In standalone, `App` embeds `ClapPlugin` and additionally implements `StandaloneSettings`.
