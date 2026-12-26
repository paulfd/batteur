// The page: ties the switches, the beats and the MIDI input to the engine.

import { Dial } from './dial.js';
import { Engine } from './engine.js';
import { MidiInput, describe } from './midi.js';

const FIRST_BEAT = 'Rock Driving.json';
const KITS = {
  Tiny_Black_Pearl: 'Tiny Black Pearl',
  Black_Pearl_4pc: 'Black Pearl, 4 pieces',
  Black_Pearl_4pc_Alt: 'Black Pearl, 4 pieces, alternate',
  Black_Pearl_5pc: 'Black Pearl, 5 pieces',
  Red_Zeppelin_4pc: 'Red Zeppelin, 4 pieces',
  Red_Zeppelin_5pc: 'Red Zeppelin, 5 pieces',
  AVL_Drumkits_Percussion: 'Percussion',
};
const STATUS = ['Ready', 'Intro', 'Playing', 'Fill', 'Moving on', 'Ending'];
const STOPPED = 0;
const CONTROLS = { main: 'Main switch', accent: 'Accent switch', tap: 'Tap tempo' };
const KEYS = { Space: 'main', KeyA: 'accent', KeyT: 'tap' };
const LONGEST_TAP = 2000; // Between two taps, in milliseconds
const TAPS = 5; // The tempo is the average between the last ones

const $ = (id) => document.getElementById(id);
const dial = new Dial($('dial'));

let beat; // The entry of the current beat in the index
let beatText; // Its content
let status = STOPPED;
let chosenTempo = null; // By the visitor, for all the beats
let kitReady = false;

function showError(error) {
  console.error(error);
  $('error').textContent = `${error.message}. Reload the page to try again.`;
  $('error').hidden = false;
}

const engine = new Engine({
  onstate(state) {
    dial.setState({ ...state, playing: state.status !== STOPPED });
    showState(state);
  },
  onfail: showError,
});

async function chooseKit() {
  const file = `${$('kit').value}_Balanced${$('room').checked ? '_Room' : ''}.sfz`;
  const showProgress = (ratio) => {
    const percentage = `${Math.round(100 * ratio)}%`;
    $('kit-progress').textContent = percentage;
    if (!kitReady)
      $('count').textContent = percentage;
  };
  try {
    await engine.loadKit(file, showProgress);
  } catch (error) {
    if (error.name !== 'AbortError')
      showError(error);

    return;
  }
  $('kit-progress').textContent = '';
  if (!kitReady) {
    kitReady = true;
    showState({ status, part: 0, fill: 0 });
  }
}

$('kit').append(...Object.entries(KITS).map(([value, name]) => new Option(name, value)));
$('kit').addEventListener('change', chooseKit);
$('room').addEventListener('change', chooseKit);
chooseKit();

// The display

function showState({ status: newStatus, part, fill }) {
  status = newStatus;
  const playing = status !== STOPPED;
  $('main').classList.toggle('playing', playing);
  $('main-label').textContent = playing ? 'Fill' : 'Start';
  if (kitReady)
    $('main-hint').textContent = playing ? 'Hold for the next part, press twice to end' : 'Press to play the intro';

  if (kitReady)
    $('status').textContent = STATUS[status];

  if (!beat)
    return;

  const { name, fills } = beat.parts[part];
  $('beat-part').textContent = name;
  if (kitReady)
    $('count').textContent = STATUS[status] === 'Fill' ? `${fill + 1} of ${fills}` : `Part ${part + 1} of ${beat.parts.length}`;
}

function setTempo(bpm) {
  $('tempo').value = bpm;
  $('bpm').textContent = bpm;
  // The tempo is in quarters
  const [beats, unit] = beat.signature;
  dial.setBarDuration(beats * (4 / unit) * 60 / bpm);
  const own = Math.round(beat.bpm);
  $('reset-tempo').classList.toggle('unused', chosenTempo === null);
  $('reset-tempo').title = `Back to the tempo of the beat, ${own}`;
}

// The first bar of the first part
function previewOf({ parts, signature: [beats, unit] }) {
  return parts[0].sequence.notes
    .map((note) => (Array.isArray(note) ? note : [note.time, note.duration, note.number, note.velocity]))
    .map(([time, , note, velocity]) => ({ note, velocity, position: time * unit / 4 }))
    .filter(({ position }) => position < beats);
}

async function selectBeat(entry) {
  const response = await fetch(`beats/${encodeURIComponent(entry.file)}`);
  if (!response.ok)
    throw new Error(`Could not download ${entry.name} (${response.status})`);

  const text = await response.text();
  if (entry !== selected)
    return; // Another one was chosen since

  const bpm = chosenTempo ?? Math.round(entry.bpm);
  if (loadedKit)
    await engine.request('loadBeat', [entry.file, text, bpm]);

  beat = entry;
  beatText = text;
  $('beat-name').textContent = beat.name;
  dial.setBeat(beat.signature, previewOf(JSON.parse(text)));
  setTempo(chosenTempo ?? Math.round(beat.bpm));
  showState({ status, part: 0, fill: 0 });
}

let selected;
let selection; // Settles with the load of the selected beat
function choose(entry) {
  selected = entry;
  for (const button of document.querySelectorAll('.beats button'))
    button.setAttribute('aria-pressed', button.dataset.file === entry.file);

  selection = selectBeat(entry);
  selection.catch(showError);
}

// The audio starts with the first click or key, and the beat follows

let loadedKit = false;
let starting;
function start() {
  const started = engine.start();
  starting ??= (async () => {
    engine.setVolume(Number($('volume').value));
    await started;
    await selection;
    loadedKit = true;
    await engine.request('loadBeat', [beat.file, beatText, Number($('tempo').value)]);
  })();
  starting.catch(showError);
  return starting;
}

const pressed = new Set();
const early = new Set(); // Pressed before the audio was ready, and not released yet
const waiting = new Set(); // To play when the audio is ready

function onSwitch(control, down, time) {
  if (pressed.has(control) === down)
    return;

  down ? pressed.add(control) : pressed.delete(control);
  $(control).classList.toggle('pressed', down);
  if (control === 'tap') {
    if (down)
      tapTempo(time);

    return;
  }

  const ready = start();
  if (loadedKit && !early.has(control)) {
    press(control, down);
    return;
  }

  // Pressing again out of impatience is not a gesture
  if (!down) {
    early.delete(control);
    return;
  }
  early.add(control);
  if (!waiting.has(control)) {
    waiting.add(control);
    ready.then(() => {
      press(control, true);
      press(control, false);
    }, () => {}); // Shown already
  }
}

function press(control, down) {
  if (control === 'main')
    engine.send(down ? 'pressMain' : 'releaseMain');
  else
    engine.send('accent', down);
}

for (const control of Object.keys(CONTROLS)) {
  const button = $(control);
  button.addEventListener('pointerdown', (event) => {
    if (event.button !== 0)
      return;

    button.setPointerCapture(event.pointerId);
    onSwitch(control, true, event.timeStamp);
  });
  button.addEventListener('pointerup', () => onSwitch(control, false));
  button.addEventListener('lostpointercapture', () => onSwitch(control, false));
  button.addEventListener('contextmenu', (event) => event.preventDefault());
}

// A touch only lets the audio start when it ends, and iOS suspends the audio after a
// call or in the background
for (const type of ['touchend', 'click']) {
  addEventListener(type, () => {
    if (starting)
      engine.start();
  }, { capture: true, passive: true });
}

// A control that was clicked would keep the focus, and take the space bar from the
// main switch. The focus only matters to those who move it with the keyboard.
let withPointer = false;
addEventListener('pointerdown', () => { withPointer = true; }, true);
addEventListener('keydown', () => { withPointer = false; }, true);
function releaseFocus({ target }) {
  if (withPointer && !target.closest('dialog, .panel.open'))
    document.activeElement?.blur();
}
addEventListener('click', (event) => event.target.closest('select') || releaseFocus(event));
addEventListener('change', releaseFocus);

// The keys act on the switches from anywhere, but keep working in the controls
function controlOfKey({ code, key, target, ctrlKey, metaKey, altKey }) {
  if (ctrlKey || metaKey || altKey)
    return undefined;

  const button = target.closest?.('.switches button, #tap');
  if (button && (code === 'Space' || key === 'Enter'))
    return button.id;

  if (target.closest?.('select, dialog') || (code === 'Space' && target.closest?.('button, a, [type="checkbox"]')))
    return undefined;

  return KEYS[code];
}

const heldKeys = new Map();
addEventListener('keydown', (event) => {
  const control = controlOfKey(event);
  if (!control)
    return;

  event.preventDefault();
  if (event.repeat)
    return;

  heldKeys.set(event.code, control);
  onSwitch(control, true, event.timeStamp);
});
addEventListener('keyup', (event) => {
  const control = heldKeys.get(event.code);
  if (!control)
    return;

  event.preventDefault();
  heldKeys.delete(event.code);
  onSwitch(control, false);
});
addEventListener('blur', () => {
  for (const control of heldKeys.values())
    onSwitch(control, false);

  heldKeys.clear();
});

function changeTempo(bpm) {
  chosenTempo = bpm;
  applyTempo(bpm);
}

function applyTempo(bpm) {
  setTempo(bpm);
  if (loadedKit)
    engine.send('setTempo', bpm);
}

let taps = [];
function tapTempo(time) {
  if (time - taps.at(-1) > LONGEST_TAP)
    taps = [];

  taps = [...taps, time].slice(-TAPS);
  if (taps.length < 2)
    return;

  const { min, max } = $('tempo');
  const bpm = Math.round(60000 * (taps.length - 1) / (time - taps[0]));
  changeTempo(Math.min(Math.max(bpm, Number(min)), Number(max)));
}

$('reset-tempo').addEventListener('click', () => {
  chosenTempo = null;
  taps = [];
  applyTempo(Math.round(beat.bpm));
});
$('tempo').addEventListener('input', () => changeTempo(Number($('tempo').value)));
$('volume').addEventListener('input', () => engine.setVolume(Number($('volume').value)));

// The panels of the small screens

const others = document.querySelectorAll('header, main > :not(.panel)');
function openPanel(button) {
  $(button.getAttribute('aria-controls')).classList.add('open');
  button.setAttribute('aria-expanded', 'true');
  for (const element of others)
    element.inert = true;

  document.querySelector('.panel.open .closes-panel').focus();
  document.querySelector('.panel.open [aria-pressed="true"]')?.scrollIntoView({ block: 'center' });
}

function closePanel() {
  const button = document.querySelector('.opens-panel[aria-expanded="true"]');
  if (!button)
    return;

  document.querySelector('.panel.open').classList.remove('open');
  button.setAttribute('aria-expanded', 'false');
  for (const element of others)
    element.inert = false;

  button.focus();
}

for (const button of document.querySelectorAll('.opens-panel'))
  button.addEventListener('click', () => openPanel(button));

for (const button of document.querySelectorAll('.closes-panel'))
  button.addEventListener('click', closePanel);

addEventListener('keydown', ({ key }) => key === 'Escape' && closePanel());
// The panels are in the page itself on a larger screen
matchMedia('(min-width: 62.01rem)').addEventListener('change', closePanel);
$('about-open').addEventListener('click', () => $('about').showModal());

// The beats

function showBeats(beats) {
  const groups = Map.groupBy
    ? Map.groupBy(beats, ({ group }) => group)
    : beats.reduce((map, entry) => map.set(entry.group, [...(map.get(entry.group) ?? []), entry]), new Map());
  const sections = [...groups].sort(([a], [b]) => a.localeCompare(b)).map(([group, entries]) => {
    const section = document.createElement('section');
    const title = document.createElement('h3');
    title.textContent = group;
    section.append(title, ...entries.map((entry) => {
      const button = document.createElement('button');
      const signature = entry.signature.join('/');
      const details = document.createElement('span');
      button.type = 'button';
      button.dataset.file = entry.file;
      details.textContent = `${signature === '4/4' ? '' : `${signature} at `}${Math.round(entry.bpm)}`;
      button.append(entry.name, details);
      button.addEventListener('click', () => {
        choose(entry);
        closePanel();
      });
      return button;
    }));
    return section;
  });
  $('beats').replaceChildren(...sections);

  // The dataset asks for a credit
  const dataset = beats.filter(({ source }) => source?.includes('magenta'));
  if (dataset.length > 0) {
    const link = Object.assign(document.createElement('a'), { href: dataset[0].source, textContent: 'Groove MIDI Dataset' });
    const license = Object.assign(document.createElement('a'), {
      href: 'https://creativecommons.org/licenses/by/4.0/', textContent: 'CC BY 4.0',
    });
    $('beat-credit').append(`Beats: ${dataset.length} of the ${beats.length} are cut from the `, link, ' by Google LLC, edited, ', license, '.');
  }
}

// MIDI

const midi = new MidiInput({
  onswitch: onSwitch,
  onmappings: showMappings,
  onmessage(text) { $('midi-message').textContent = `Last message: ${text}`; },
  ondevices(devices) {
    const all = new Option(devices.length > 0 ? 'All the inputs' : 'No input found, plug one in', '');
    $('device').replaceChildren(all, ...devices.map(({ id, name }) => new Option(name, id)));
    $('device').value = devices.some(({ id }) => id === midi.device) ? midi.device : '';
  },
});

function showMappings() {
  $('mappings').replaceChildren(...Object.entries(CONTROLS).map(([control, label]) => {
    const row = document.createElement('tr');
    const title = Object.assign(document.createElement('th'), { scope: 'row', textContent: label });
    const value = document.createElement('td');
    const actions = document.createElement('td');
    const learning = midi.learning === control;
    value.textContent = learning ? 'Press your pedal or a key…' : describe(midi.mappings[control]);
    const addAction = (text, action) => {
      const button = Object.assign(document.createElement('button'), { type: 'button', className: 'outline', textContent: text });
      button.setAttribute('aria-label', `${text}: ${label}`);
      button.addEventListener('click', action);
      actions.append(button);
    };
    addAction(learning ? 'Cancel' : 'Learn', () => midi.learn(learning ? null : control));
    if (!learning && midi.mappings[control])
      addAction('Clear', () => midi.map(control, null));

    row.append(title, value, actions);
    return row;
  }));
}

$('device').addEventListener('change', () => { midi.device = $('device').value; });
$('connect').addEventListener('click', async () => {
  $('midi').showModal();
  if (!MidiInput.supported || midi.access)
    return;

  start(); // The messages cannot start the audio, but this click can
  try {
    await midi.connect();
    $('midi-hint').hidden = true;
    $('midi-panel').hidden = false;
  } catch {
    $('midi-hint').textContent = 'The browser did not give access to MIDI. Allow it in the settings of this site, then try again.';
  }
});
$('midi').addEventListener('close', () => midi.learn(null));
if (!MidiInput.supported)
  $('midi-hint').textContent = 'This browser cannot use MIDI devices. Chrome, Edge and Firefox can, on a computer or on Android.';

showMappings();

try {
  const response = await fetch('beats/index.json');
  if (!response.ok)
    throw new Error(`Could not download the beats (${response.status})`);

  const beats = await response.json();
  showBeats(beats);
  choose(beats.find(({ file }) => file === FIRST_BEAT) ?? beats[0]);
  // Not with scrollIntoView(), which can scroll the page too
  const current = document.querySelector('.beats [aria-pressed="true"]');
  $('beats-panel').scrollTop = current.offsetTop - $('beats-panel').offsetTop - $('beats-panel').clientHeight / 2;
} catch (error) {
  showError(error);
}
