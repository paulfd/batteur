# Batteur plugins

Modeled on [`sfztools/sfizz-ui`](https://github.com/sfztools/sfizz-ui):

| Folder | Contents |
| :--- | :--- |
| `core` | Format-independent engine (`Core`), embedded bundled beats, MIDI trigger definitions, GM drum names, and RT-safe primitives |
| `lv2` | LV2 plugin with preset banks, path-mapped state, transport sync, MIDI triggers/passthrough, Inline Display, MOD HMI, Midnam, and MOD GUI |
| `clap` | Native CLAP note-effect plugin with factory & user Preset Discovery, Note Names, Remote Controls, background worker, and versioned JSON state |
| `ui` | `EditorHost` seam for the upcoming optional Visage UI |

Both plugin formats translate between their host API and `batteur::plugin::Core`
(via `batteur::plugin::Host`):

```text
host <-> Lv2Plugin  <-> Core (plugins/core/Core.h)
host <-> ClapPlugin <-> Core (plugins/core/Core.h)
```

## Real-time rules

- `Core::process()`, `setParam()`, `handleMidiNote()`, and `setTransport()` run on
  the audio thread and must never allocate, touch files, throw, or block.
- Beat parsing and retired `BeatDescription` destruction happen exclusively on
  the background worker thread (LV2 `work:schedule` / CLAP `Worker`).
- Existing LV2 port indices 0–15 and plugin URIs/IDs must never change.
