# batteur on the web

A page to play with batteur in a browser: <https://paulfd.github.io/batteur/>.
batteur and [sfizz](https://github.com/sfztools/sfizz) are compiled together to WebAssembly and run on
the audio thread, so that the notes fall at the right sample. The page plays the
[bundled beats](../beats) on the [AVL Drumkits Balanced](site/kits/README.md).

The main switch follows the same gestures as the one of the LV2 plug-in, and the accent switch plays the
accent of the part. In compound meters such as 6/8, 9/8 and 12/8, press **Tap** every third eighth note
starting on 1. Tap on 1 and 4 for Rock Ballad, or 1, 4, 7 and 10 for Slow Blues. In other meters, including
3/8, tap once per number on the dial. BPM always counts quarter notes.

In browsers with [Web MIDI](https://caniuse.com/midi), you can use a MIDI
pedal or keyboard for these controls. "Learn" maps the next note or controller to the selected control.
The sliders below learn controllers only, such as an expression pedal (CC 11), the modulation wheel (CC 1) or a knob.
Each has a range, such as from −20% to +60%, for the two ends of the controller.

Three controls change the feel of any beat while it plays: its busyness, its intensity and its tightness. In the
middle, the beat plays with its own hits and strength, and a slightly loose timing. The dial shows what they change right away, with hollow dots for the hits
that are about to come, and arcs for how far the hits of a loose beat can move. Its center tells so while a slider moves.
On phones, "Feel" opens the sliders in the place of the dial, so that the switches do not move.

A beat that is chosen while another one plays starts on the next bar line, without its intro. "Stop" and Escape silence the page
at once.

## Sharing a beat

The address names the selected bundled beat, as in `?beat=Jazz+Waltz`. To send the full description
at the current tempo, choose **Copy beat link** in the Beats panel. The recipient can press **Start**
to play it. The shared beat stays in the panel for that visit and leaves the last saved beat alone.

Another page can pass a [Batteur description](../README.md) directly as URL-encoded JSON.
Use inline notes for every sequence, since a link cannot carry separate MIDI files.

```js
const url = new URL('https://paulfd.github.io/batteur/');
url.searchParams.set('beat', JSON.stringify({
  name: 'Downbeat',
  bpm: 100,
  signature: [4, 4],
  parts: [{ name: 'Loop', sequence: { notes: [[0, 0.125, 36, 0.8]] } }],
}));
console.log(url.href);
```

The page also accepts `beat=gz.` followed by unpadded base64url of gzip-compressed UTF-8 JSON.
**Copy beat link** uses this form when the browser supports compression. Keep the description
under 64 KiB and the link short enough for the host to accept. As with any query, its contents
can appear in browser history and server logs.

## Build

Install the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html), version 7.0.5, and
activate it. Then, with CMake 3.23+ and Node.js:

```sh
cd web
emcmake cmake -S . -B build -G Ninja
cmake --build build
npm start
```

The site is in `web/build/site`, and `npm start` serves it on <http://localhost:8000>. It is a set of static
files, so any host works.

To run the tests, which play the site in a browser:

```sh
npm install
npx playwright install chromium
npm test
```

| File | Role |
| :--- | :--- |
| `src/engine.cpp` | The functions around batteur and sfizz that the audio thread calls |
| `site/processor.js` | Runs them on the audio thread, and reads the gestures on the switches |
| `site/engine.js` | Downloads and decodes the kits, and talks to the audio thread |
| `site/beat.js` | Builds beat index entries and reads and writes beat links |
| `site/main.js`, `site/midi.js` | The page, and the MIDI input |
| `site/dial.js`, `site/dial-model.js` | The drawing of the bar, and what it shows. `tests/files/dial.json` checks that the plugins show the same |
| `list-beats.mjs` | Copies the beats to the site, with their index and the hits that the dial shows |

## Publication

The [web workflow](../.github/workflows/web.yml) publishes `master` to GitHub Pages through the `gh-pages`
branch, and each pull request from this repository to a folder of it. A pull request from a fork is only
built and tested. The Pages settings of the repository have to deploy from the root of the `gh-pages` branch.
