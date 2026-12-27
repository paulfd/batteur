# Batteur plugins and standalone app

Modeled on [`sfztools/sfizz-ui`](https://github.com/sfztools/sfizz-ui):

| Folder | Contents |
| :--- | :--- |
| `core` | Format-independent engine (`Core`), embedded bundled beats, MIDI trigger definitions, GM drum names, and RT-safe primitives (C++17) |
| `platform` | OS config directories, atomic JSON settings, and native file dialogs (Linux XDG portal + zenity/kdialog fallback, Windows IFileDialog, macOS NSOpenPanel) |
| `ui` | Shared Visage UI (`Editor`, dial, beat browser, gesture switch bar, dialogs) and `EditorHost` seam (C++20 for Visage targets; pure logic headers are C++17) |
| `lv2` | LV2 plugin (`batteur_lv2`, C++17) with preset banks, path-mapped state, transport sync, MIDI triggers/passthrough, Inline Display, MOD HMI, Midnam, MOD GUI, plus optional Visage UI module (`batteur_lv2_ui`, C++20) and headless bridge (`Lv2UiBridge`) |
| `clap` | Native CLAP note-effect plugin (`batteur_clap_core` C++17, `batteur_clap` with optional Visage `clap.gui` UI in C++20) with factory & user Preset Discovery, Note Names, Remote Controls, background worker, and versioned JSON state |
| `standalone` | Standalone application (`batteur`) built on `ClapPlugin`, `sfizz` (with bundled AVL Drumkits Balanced kits), `miniaudio`, `libremidi`, and the shared Visage `Editor` |

Both plugin formats and the standalone app share the same `batteur::plugin::Core` engine:

```text
host <-> Lv2Plugin  <-> Core (plugins/core/Core.h)
     <-> Lv2UiBridge <-> Editor (Visage)

host <-> ClapPlugin <-> Core (plugins/core/Core.h)
     <-> EditorHost <-> Editor (Visage)

standalone App -> ClapPlugin -> sfizz (KitManager) -> miniaudio (AudioOutput)
               -> EditorHost / StandaloneSettings <-> Editor (Visage)
```

## Real-time rules

- `Core::process()`, `setParam()`, `handleMidiNote()`, `setTransport()`, and `KitManager::renderBlock()` run on
  the audio thread and must never allocate, touch files, throw, or block.
- Beat parsing, SFZ kit loading, and retired object destruction happen exclusively on
  background threads (LV2 `work:schedule` / CLAP `Worker` / `KitManager` loader thread).
- Existing LV2 port indices 0–18, CLAP parameter IDs 0–14, and plugin URIs/IDs must never change.
