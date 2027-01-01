// The page: ties the switches, the beats and the MIDI input to the engine.

import { beatQuery, sharedBeat } from './beat.js';
import { Dial } from './dial.js';
import { Engine } from './engine.js';
import { holdProgress, holdSweep, holdTier } from './hold.js';
import { MidiInput, describe } from './midi.js';

const FIRST_BEAT = 'Rock.json';
const KITS = {
  Tiny_Black_Pearl: 'Tiny Black Pearl',
  Tiny_Red_Zeppelin: 'Tiny Red Zeppelin',
  Tiny_Blonde_Bop: 'Tiny Blonde Bop',
  Tiny_Buskman: 'Tiny Buskman',
};
const STATUS = ['Ready', 'Intro', 'Playing', 'Fill', 'Moving on', 'Ending'];
const [STOPPED, , PLAYING, FILL, NEXT, ENDING] = STATUS.keys();
const CONTROLS = { main: 'Main switch', accent: 'Accent switch', break: 'Break switch', tap: 'Tap tempo' };
const SLIDERS = { busyness: 'Simpler to busier', intensity: 'Softer to harder', tightness: 'Looser to tighter' };
const KEYS = { Space: 'main', KeyA: 'accent', KeyB: 'break', KeyT: 'tap' };
const FAMILIES = {
  'Funk and hip-hop': ['Funk', 'Hip-Hop'],
  'Jazz and blues': ['Blues', 'Jazz'],
  'Latin, Afro and reggae': ['Afro-Cuban', 'Afrobeat', 'Latin', 'Reggae'],
  'Pop and dance': ['Dance', 'Pop'],
  'Rock and punk': ['Ballad', 'Punk', 'Rock'],
  'Soul and gospel': ['Gospel', 'Soul'],
};
const familyOfGroup = new Map(Object.entries(FAMILIES).flatMap(([family, groups]) => groups.map((group) => [group, family])));
const SETTINGS_KEY = 'batteur.settings';
const TAPS = 5; // The tempo is the average between the last ones

const $ = (id) => document.getElementById(id);
const dial = new Dial($('dial'));

function restoreSettings() {
  try {
    return JSON.parse(localStorage.getItem(SETTINGS_KEY)) ?? {};
  } catch {
    return {};
  }
}

const settings = restoreSettings();
function remember(changes) {
  Object.assign(settings, changes);
  try {
    localStorage.setItem(SETTINGS_KEY, JSON.stringify(settings));
  } catch {
    // They last as long as the page then
  }
}

let beat; // The entry of the current beat in the index
let beatText; // Its content
let status = STOPPED;
let part = 0;
let mainDownTime = 0;
let holdFrame = 0;
let currentTempo = 120;
let chosenTempo = null; // By the visitor, until another beat is chosen while stopped
let kitReady = false; // The first one is there
let audioReady = false; // The engine has a kit and the current beat, and it runs
let needsClick = false; // The visitor only used a MIDI pedal so far

function showError(error) {
  console.error(error);
  $('error').textContent = `${error.message}. Reload the page to try again.`;
  $('error').hidden = false;
}

const engine = new Engine({
  onstate(state) {
    dial.setState({ ...state, playing: state.status !== STOPPED, looping: state.status === PLAYING });
    showState(state);
  },
  onfail: showError,
});

async function chooseKit() {
  const file = `${$('kit').value}_Balanced.sfz`;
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
    showState({ status, part, fill: 0 });
  }
}

$('kit').append(...Object.entries(KITS).map(([value, name]) => new Option(name, value)));
if (settings.kit in KITS)
  $('kit').value = settings.kit;

$('volume').value = settings.volume ?? $('volume').value;
$('kit').addEventListener('change', () => {
  remember({ kit: $('kit').value });
  chooseKit();
});
chooseKit();

// The display

function showState({ status: newStatus, part: newPart, fill }) {
  const playing = newStatus !== STOPPED;
  if (playing !== (status !== STOPPED))
    keepAwake(playing);

  status = newStatus;
  part = newPart;
  $('main').classList.toggle('playing', playing);
  $('stop').hidden = !playing;
  if (kitReady) {
    $('status').textContent = STATUS[status];
    $('count').textContent = status === FILL ? `${fill + 1} of ${beat.parts[part].fills}` : '';
  }
  showGestures();
}

// What the dial shows of a slider, instead of the status while it moves. What the drummer is
// about to do comes first.
const HINTS = {
  hollow: 'Hollow hits will be added',
  faint: 'Faint hits will drop out',
  arcs: 'Arcs show timing variation',
};
const HINT_DURATION = 1500; // In milliseconds, after a key
let hint = null;
let hintTimer = 0;

function hintText() {
  const isBusy = !kitReady || [FILL, NEXT, ENDING].includes(status) || pressed.has('main');
  return hint && !isBusy ? HINTS[hint] : '';
}

function showHint(newHint) {
  hint = newHint;
  clearTimeout(hintTimer);
  $('dial-hint').textContent = hintText();
}

function hintOf(id, change) {
  if (id === 'tightness')
    return currentFeel().tightness < 0 ? 'arcs' : null;

  if (id !== 'busyness')
    return null;

  // Once stopped, the dial compares with the written beat. While playing, with the last bar.
  const direction = status === STOPPED ? $(id).valueAsNumber : change;
  return direction === 0 ? null : direction > 0 ? 'hollow' : 'faint';
}

function tierKind(tier, numParts) {
  if (tier <= 0)
    return '';

  if (tier >= numParts)
    return 'cancel';

  return tier % 2 === 1 ? 'odd' : 'even';
}

function computeHoldView(canMove) {
  const numParts = beat.parts.length;
  const holding = pressed.has('main') && canMove;
  const heldSec = holding ? Math.max(0, (performance.now() - mainDownTime) / 1000) : 0;
  const progress = holdProgress(heldSec, currentTempo, numParts);
  const tier = holding ? holdTier(progress, numParts) : 0;
  const sweep = holding ? holdSweep(progress, tier, numParts) : 0;
  const moves = holding && tier >= 1 && tier < numParts;
  const cancels = holding && tier >= numParts;
  const coming = moves ? (part + tier) % numParts : (holding && sweep > 0 ? (part + 1) % numParts : -1);

  let label = 'Start';
  let hint = needsClick ? 'Click the page once to allow the sound' : 'Press to play the intro';
  if (cancels) {
    label = 'Cancel';
    hint = `Release to stay on ${beat.parts[part].name}`;
  } else if (moves) {
    label = `Release for ${beat.parts[coming].name}`;
    hint = tier + 1 < numParts
      ? `Keep holding for ${beat.parts[(part + tier + 1) % numParts].name}`
      : 'Keep holding to cancel';
  }

  return {
    tier,
    sweep,
    moves,
    cancels,
    coming,
    label,
    hint,
    tierAttr: holding ? tierKind(tier, numParts) : '',
    nextTierAttr: holding && !cancels ? tierKind(tier + 1, numParts) : '',
  };
}

// What the main switch does, and which gesture it recognized
function showGestures() {
  if (!beat)
    return;

  $('dial-hint').textContent = hintText();

  const playing = status !== STOPPED;
  const canMove = beat.parts.length > 1 && [PLAYING, FILL].includes(status);
  const view = computeHoldView(canMove);

  const mainBtn = $('main');
  mainBtn.classList.toggle('can-move', canMove);
  mainBtn.dataset.tier = view.tierAttr;
  mainBtn.dataset.nextTier = view.nextTierAttr;
  mainBtn.style.setProperty('--held', `${(view.sweep * 100).toFixed(2)}%`);

  $('main-label').textContent = view.label;
  if (kitReady || view.moves || view.cancels)
    $('main-hint').textContent = view.hint;

  const showPrompt = !playing || view.moves || view.cancels;
  $('main-label').hidden = !showPrompt;
  $('main-hint').hidden = !showPrompt;
  $('gestures').hidden = showPrompt;
  for (const [id, itsStatus] of [['press', FILL], ['hold', NEXT], ['twice', ENDING]])
    $(id).classList.toggle('recognized', status === itsStatus);

  for (const [index, item] of [...$('parts').children].entries()) {
    index === part ? item.setAttribute('aria-current', 'true') : item.removeAttribute('aria-current');
    const isComing = index === view.coming;
    item.classList.toggle('coming', isComing);
    item.classList.toggle('tier-even', isComing && view.tier >= 2 && view.tier % 2 === 0);
  }
}

// The hands of the visitor are on an instrument, not on the screen
let wakeLock = null;
async function keepAwake(playing) {
  if (!navigator.wakeLock || document.hidden || playing === (wakeLock !== null))
    return;

  if (!playing) {
    const lock = wakeLock;
    wakeLock = null;
    (await lock)?.release();
    return;
  }

  const request = navigator.wakeLock.request('screen').catch(() => null); // Refused on a low battery
  wakeLock = request;
  const lock = await request;
  const forget = () => {
    if (wakeLock === request)
      wakeLock = null;
  };
  lock ? lock.addEventListener('release', forget) : forget();
}
document.addEventListener('visibilitychange', () => keepAwake(status !== STOPPED));

function setTempo(bpm) {
  currentTempo = bpm;
  $('bpm').value = bpm;
  $('bpm').parentElement.dataset.value = bpm;
  dial.setTempo(bpm);
  const own = Math.round(beat.bpm);
  $('reset-tempo').classList.toggle('unused', chosenTempo === null);
  $('reset-tempo').title = `Back to the tempo of the beat, ${own}`;
}

let onfirstbeat;
const firstBeat = new Promise((resolve) => { onfirstbeat = resolve; });

async function downloadBeat(entry) {
  const response = await fetch(`beats/${encodeURIComponent(entry.file)}`);
  if (!response.ok)
    throw new Error(`Could not download ${entry.name} (${response.status})`);

  return response.text();
}

async function selectBeat(entry) {
  const text = entry.text ?? await downloadBeat(entry);
  if (entry !== selected)
    return; // Another one was chosen since

  const isCurrent = !audioReady || await engine.request('loadBeat', [entry.file, text, tempoOf(entry)]);
  if (!isCurrent)
    return;

  const quarters = quartersPerTap(entry.signature);
  if (beat && quartersPerTap(beat.signature) !== quarters)
    taps = [];

  beat = entry;
  beatText = text;
  $('tap').title = quarters === 1.5 ? 'Tap every third count starting on 1' : 'Tap once per number on the dial';
  $('beat-name').textContent = titleOf(beat);
  $('parts').replaceChildren(...beat.parts.map(({ name }) => {
    const item = document.createElement('li');
    item.textContent = name;
    item.dataset.name = name; // For its width in bold
    return item;
  }));
  $('hold').hidden = beat.parts.length === 1;
  $('hold').lastChild.textContent = beat.parts.length > 2 ? ' Pick part' : ' Next part';
  $('break').hidden = !beat.hasBreak;
  dial.setBeat(beat.signature, beat.loops);
  setTempo(tempoOf(beat));
  document.querySelector('.tempo').inert = false;
  onfirstbeat();
  showState({ status, part: 0, fill: 0 });
  showChoice();
}

function tempoOf(entry) {
  return chosenTempo ?? Math.round(entry.bpm);
}

function titleOf({ name }) {
  return name.replace(/(\d)-(\d)$/, '$1/$2'); // The time signatures
}

let selected;
function choose(entry) {
  const returns = entry === beat;
  if (returns && entry === selected)
    return; // It plays already

  selected = entry;
  if (!entry.query)
    remember({ beat: entry.file });

  const address = new URL(location);
  address.searchParams.set('beat', entry.query ?? entry.file.replace(/\.json$/, ''));
  try {
    history.replaceState(null, '', address);
  } catch {
    // Keep the current address when it cannot hold the beat
  }
  showChoice();
  if (returns) {
    if (audioReady)
      engine.send('cancelBeat');

    return;
  }

  // The tempo only carries over from a beat that plays
  if (status === STOPPED) {
    chosenTempo = null;
    taps = [];
  }

  selectBeat(entry).catch(showError);
}

// Another beat waits for the next bar line when one plays
function showChoice() {
  const waits = selected !== beat && status !== STOPPED;
  copyBeat.disabled = selected !== beat; // The link would describe the beat still playing, not the pending one
  for (const button of document.querySelectorAll('.beats button')) {
    const { file } = button.dataset;
    button.setAttribute('aria-pressed', file === (waits ? beat : selected).file);
    button.classList.toggle('next', waits && file === selected.file);
  }
  $('beat-next').textContent = waits ? `Next: ${titleOf(selected)}` : '';
}

// The audio starts with the first click or key, and the beat follows

let starting;
function start() {
  const started = engine.start();
  if (!starting) {
    starting = prepareAudio(started);
    starting.catch(showError);
  }
  return starting;
}

async function prepareAudio(started) {
  engine.setVolume(Number($('volume').value));
  await Promise.all([started, firstBeat]);
  await engine.whenRunning();
  let loaded;
  while (loaded !== beat) { // Another one can be chosen in the meantime
    loaded = beat;
    await engine.request('loadBeat', [beat.file, beatText, tempoOf(beat)]);
  }
  audioReady = true;
  needsClick = false;
  applyTempo(tempoOf(beat));
  sendFeel();
  showState({ status, part, fill: 0 });
}

const pressed = new Set();
const early = new Set(); // Pressed before the audio was ready, and not released yet
const waiting = new Set(); // To play when the audio is ready

function tickHold() {
  holdFrame = 0;
  if (!pressed.has('main'))
    return;

  showGestures();
  holdFrame = requestAnimationFrame(tickHold);
}

function onSwitch(control, down, time) {
  if (down && control === 'break' && !beat?.hasBreak)
    return;

  if (pressed.has(control) === down)
    return;

  down ? pressed.add(control) : pressed.delete(control);
  $(control).classList.toggle('pressed', down);
  if (control === 'tap') {
    if (down)
      tapTempo(time);

    return;
  }

  if (control === 'main') {
    cancelAnimationFrame(holdFrame);
    holdFrame = 0;
    if (down) {
      mainDownTime = performance.now();
      holdFrame = requestAnimationFrame(tickHold);
    }
    showGestures();
  }

  const ready = start();
  if (audioReady && !early.has(control)) {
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
  else if (control === 'break') {
    if (down)
      engine.send('playBreak');
  } else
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
addEventListener('click', (event) => event.target.closest('select, #bpm, .bpm-readout') || releaseFocus(event));
addEventListener('change', releaseFocus);

// The keys act on the switches from anywhere, but keep working in the controls
function controlOfKey({ code, key, target, ctrlKey, metaKey, altKey }) {
  if (ctrlKey || metaKey || altKey)
    return undefined;

  const button = target.closest?.('.switches button, #tap');
  if (button && (code === 'Space' || key === 'Enter'))
    return button.id;

  if (target.closest?.('select, dialog, #bpm') || (code === 'Space' && target.closest?.('button, a, [type="checkbox"]')))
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
  const { min, max } = $('bpm');
  chosenTempo = Math.min(Math.max(Math.round(bpm), Number(min)), Number(max));
  applyTempo(chosenTempo);
}

function applyTempo(bpm) {
  setTempo(bpm);
  if (audioReady)
    engine.send('setTempo', bpm, tempoOf(selected));
}

function quartersPerTap([beats, unit]) {
  return unit === 8 && beats >= 6 && beats % 3 === 0 ? 1.5 : 4 / unit;
}

let taps = [];
function tapTempo(time) {
  if (!beat)
    return;

  const quarters = quartersPerTap(beat.signature);
  // Allow dotted-quarter taps down to 20 BPM.
  const timeout = quarters === 1.5 ? 4500 : 2000;
  if (time - taps.at(-1) > timeout)
    taps = [];

  taps = [...taps, time].slice(-TAPS);
  if (taps.length >= 2)
    changeTempo(60000 * (taps.length - 1) / (time - taps[0]) * quarters);
}

$('reset-tempo').addEventListener('click', () => {
  chosenTempo = null;
  taps = [];
  applyTempo(Math.round(beat.bpm));
});
$('slower').addEventListener('click', () => changeTempo(currentTempo - 1));
$('quicker').addEventListener('click', () => changeTempo(currentTempo + 1));
$('bpm').addEventListener('input', () => {
  $('bpm').parentElement.dataset.value = $('bpm').value || '0';
});
$('bpm').addEventListener('change', () => {
  const bpm = $('bpm').valueAsNumber;
  bpm ? changeTempo(bpm) : setTempo(currentTempo);
});
$('bpm').addEventListener('focus', () => $('bpm').select());
$('bpm').addEventListener('keydown', ({ key }) => key === 'Enter' && $('bpm').blur());

// Tap/click the tempo readout to type a number, or slide/drag to scrub it:
// left/down slows down, right/up speeds up, with coarse horizontal and fine vertical sensitivity.
const tempoValue = document.querySelector('.tempo .value');
const bpmReadout = document.querySelector('.bpm-readout');
const SCRUB_THRESHOLD = 8; // px before a press becomes a slide
const SCRUB_COARSE_BPM_PER_PX = 0.45; // horizontal (left/right)
const SCRUB_FINE_BPM_PER_PX = 0.15; // vertical (down/up)
let tempoScrub = null;
bpmReadout.addEventListener('pointerdown', (event) => {
  if (!event.isPrimary || (event.pointerType === 'mouse' && event.button !== 0))
    return;

  event.preventDefault();
  try {
    bpmReadout.setPointerCapture?.(event.pointerId);
  } catch {
    // Synthetic pointer events have no active pointer capture
  }
  tempoScrub = {
    id: event.pointerId,
    startX: event.clientX,
    startY: event.clientY,
    lastX: event.clientX,
    lastY: event.clientY,
    bpm: currentTempo,
    dragging: false,
  };
});
bpmReadout.addEventListener('pointermove', (event) => {
  if (!tempoScrub || event.pointerId !== tempoScrub.id)
    return;

  if (!tempoScrub.dragging) {
    if (Math.hypot(event.clientX - tempoScrub.startX, event.clientY - tempoScrub.startY) < SCRUB_THRESHOLD)
      return;

    tempoScrub.dragging = true;
    tempoValue.classList.add('scrubbing');
    $('bpm').blur();
  }

  const dx = event.clientX - tempoScrub.lastX;
  const dy = tempoScrub.lastY - event.clientY; // up is faster, down is slower
  tempoScrub.lastX = event.clientX;
  tempoScrub.lastY = event.clientY;
  const ax = Math.abs(dx);
  const ay = Math.abs(dy);
  const deltaX = ay > ax * 2 ? 0 : dx * SCRUB_COARSE_BPM_PER_PX;
  const deltaY = ax > ay * 2 ? 0 : dy * SCRUB_FINE_BPM_PER_PX;
  const { min, max } = $('bpm');
  tempoScrub.bpm = Math.min(Math.max(tempoScrub.bpm + deltaX + deltaY, Number(min)), Number(max));
  changeTempo(tempoScrub.bpm);
});
function endTempoScrub(event, cancelled) {
  if (!tempoScrub || event.pointerId !== tempoScrub.id)
    return;

  const wasDragging = tempoScrub.dragging;
  tempoScrub = null;
  tempoValue.classList.remove('scrubbing');
  if (!wasDragging && !cancelled) {
    $('bpm').focus();
    $('bpm').select();
  }
}
bpmReadout.addEventListener('pointerup', (event) => endTempoScrub(event, false));
bpmReadout.addEventListener('pointercancel', (event) => endTempoScrub(event, true));
bpmReadout.addEventListener('lostpointercapture', (event) => endTempoScrub(event, true));

$('volume').addEventListener('input', () => engine.setVolume(Number($('volume').value)));
$('volume').addEventListener('change', () => remember({ volume: Number($('volume').value) }));

// The feel of the beat. The middle of the sliders is the default: the hits and the strength
// of the beat as written, by a drummer who is not as regular as a machine.

const FEEL = ['busyness', 'intensity', 'tightness'];
const FEEL_SNAP = 0.06; // Around the middle, to find it again
const NATURAL_LOOSENESS = 0.25;

// As feelOf() in plugins/core/Types.h: the tightness of the engine is at 0 for the written timing
function currentFeel() {
  const [busyness, intensity, tightness] = FEEL.map((id) => $(id).valueAsNumber);
  const range = tightness < 0 ? 1 - NATURAL_LOOSENESS : 1 + NATURAL_LOOSENESS;
  return { busyness, intensity, tightness: tightness * range - NATURAL_LOOSENESS };
}

function sendFeel() {
  const { busyness, intensity, tightness } = currentFeel();
  if (audioReady)
    engine.send('setFeel', busyness, intensity, tightness);
}

function showFeel(id, value) {
  const input = $(id);
  input.value = value;
  input.style.setProperty('--value', input.valueAsNumber);
  const [low, high] = input.parentElement.querySelectorAll('span');
  low.classList.toggle('active', input.valueAsNumber < 0);
  high.classList.toggle('active', input.valueAsNumber > 0);
  const percentage = Math.round(100 * Math.abs(input.valueAsNumber));
  const word = (input.valueAsNumber < 0 ? low : high).textContent;
  input.setAttribute('aria-valuetext', percentage === 0 ? 'Default' : `${word}, ${percentage}%`);
}

/** Move a slider without a pointer on it: what it does stays on the dial for a moment */
function slideTo(id, value) {
  const previous = $(id).valueAsNumber;
  setFeel({ [id]: value });
  const change = $(id).valueAsNumber - previous;
  if (change === 0)
    return;

  showHint(hintOf(id, change));
  hintTimer = setTimeout(showHint, HINT_DURATION, null);
}

/** @param {Object<string, number>} values the sliders that change */
function setFeel(values) {
  for (const [id, value] of Object.entries(values))
    showFeel(id, value);

  const changed = FEEL.some((name) => $(name).valueAsNumber !== 0);
  dial.setFeel(currentFeel());
  $('reset-feel').hidden = !changed;
  $('open-feel').classList.toggle('changed', changed); // To tell it with the sliders hidden
  $('open-feel').setAttribute('aria-label', changed ? 'Feel, changed' : 'Feel');
  sendFeel();
}

for (const id of FEEL) {
  $(id).addEventListener('input', () => {
    const value = $(id).valueAsNumber;
    const previous = Number($(id).style.getPropertyValue('--value'));
    setFeel({ [id]: withPointer && Math.abs(value) < FEEL_SNAP ? 0 : value });
    const change = $(id).valueAsNumber - previous;
    if (change === 0 && hint)
      return;

    showHint(hintOf(id, change));
    if (!withPointer)
      hintTimer = setTimeout(showHint, HINT_DURATION, null);
  });
  for (const type of ['pointerup', 'pointercancel'])
    $(id).addEventListener(type, () => showHint(null));
  $(id).addEventListener('dblclick', () => setFeel({ [id]: 0 }));
  $(id).addEventListener('keydown', ({ key }) => key === '0' && setFeel({ [id]: 0 }));
}
const DEFAULT_FEEL = Object.fromEntries(FEEL.map((id) => [id, 0]));
setFeel(DEFAULT_FEEL); // The browsers can restore the sliders
$('reset-feel').addEventListener('click', () => setFeel(DEFAULT_FEEL));
$('open-feel').addEventListener('click', () => {
  const open = $('feel').classList.toggle('open');
  $('open-feel').setAttribute('aria-expanded', open);
});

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

function silence() {
  if (audioReady && status !== STOPPED)
    engine.send('silence');
}

$('stop').addEventListener('click', silence);
addEventListener('keydown', ({ key }) => {
  if (key !== 'Escape' || document.querySelector('dialog[open]'))
    return;

  document.querySelector('.panel.open') ? closePanel() : silence();
});
// The panels are in the page itself on a larger screen
matchMedia('(max-width: 62rem)').addEventListener('change', closePanel);
for (const button of document.querySelectorAll('.opens-about'))
  button.addEventListener('click', () => $('about').showModal());

// The beats

const copyBeat = $('copy-beat');
let copiedTimer;
copyBeat.addEventListener('click', async () => {
  const address = new URL(location.pathname, location.origin);
  try {
    address.searchParams.set('beat', await beatQuery(beatText, currentTempo));
  } catch {
    alert('Could not fit this beat in a link.');
    return;
  }

  try {
    await navigator.clipboard.writeText(address.href);
    copyBeat.textContent = 'Copied!';
    clearTimeout(copiedTimer);
    copiedTimer = setTimeout(() => { copyBeat.textContent = 'Copy beat link'; }, 2000);
  } catch {
    prompt('Copy this beat link', address.href);
  }
});

function showBeats(beats, shared) {
  const families = new Map();
  for (const entry of beats) {
    const family = familyOfGroup.get(entry.group) ?? entry.group;
    families.set(family, [...(families.get(family) ?? []), entry]);
  }
  const groups = [...families].sort(([a], [b]) => a.localeCompare(b));
  if (shared)
    groups.unshift([shared.group, [shared]]);

  const sections = groups.map(([family, entries]) => {
    const section = document.createElement('section');
    const title = document.createElement('h3');
    title.textContent = family;
    section.append(title, ...entries.map((entry) => {
      const button = document.createElement('button');
      const signature = entry.signature.join('/');
      const details = document.createElement('span');
      button.type = 'button';
      button.dataset.file = entry.file;
      details.textContent = `${signature === '4/4' || titleOf(entry).endsWith(signature) ? '' : `${signature} at `}${Math.round(entry.bpm)}`;
      button.append(titleOf(entry), details);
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
    const verb = dataset.length === 1 ? 'is' : 'are';
    $('beat-credit').append(`Beats: ${dataset.length} of the ${beats.length} ${verb} cut from the `, link, ' by Google LLC, edited, ', license, '.');
  }
}

// MIDI

const midi = new MidiInput({
  onswitch(control, down, time) {
    // A message cannot start the audio
    needsClick = !audioReady && navigator.userActivation?.hasBeenActive === false;
    onSwitch(control, down, time);
    if (needsClick)
      showState({ status, part, fill: 0 });
  },
  onslide: slideTo,
  onactivity() {
    $('midi-light').getAnimations().forEach((animation) => animation.cancel());
    $('midi-light').animate({ backgroundColor: ['#ffffff', '#ffffff', getComputedStyle($('midi-light')).backgroundColor] }, 300);
  },
  onmappings: showMappings,
  onmessage(text) { $('midi-message').textContent = `Last message: ${text}`; },
  ondevices(devices) {
    const all = new Option(devices.length > 0 ? 'All the inputs' : 'No input found, plug one in', '');
    $('device').replaceChildren(all, ...devices.map(({ id, name }) => new Option(name, id)));
    $('device').value = devices.some(({ id }) => id === midi.device) ? midi.device : '';
    showConnection();
  },
});

function showMappings() {
  $('mappings').replaceChildren(...Object.entries({ ...CONTROLS, ...SLIDERS }).map(([control, label]) => {
    const row = document.createElement('tr');
    const title = Object.assign(document.createElement('th'), { scope: 'row', textContent: label });
    const value = document.createElement('td');
    const actions = document.createElement('td');
    const learning = midi.learning === control;
    value.textContent = !learning ? describe(midi.mappings[control])
      : control in SLIDERS ? 'Move your pedal, wheel or knob…' : 'Press your pedal or a key…';
    if (!learning && midi.mappings[control] && control in SLIDERS)
      value.append(rangeOf(control, label));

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

// The positions of a slider at both ends of its controller
function rangeOf(control, label) {
  const range = Object.assign(document.createElement('div'), { className: 'range' });
  for (const end of ['from', 'to']) {
    const select = document.createElement('select');
    select.setAttribute('aria-label', `${label}, ${end}`);
    for (let percentage = -100; percentage <= 100; percentage += 10)
      select.add(new Option(`${percentage > 0 ? '+' : percentage < 0 ? '−' : ''}${Math.abs(percentage)}%`, percentage));

    select.value = midi.mappings[control][end];
    select.addEventListener('change', () => midi.setRange(control, { [end]: Number(select.value) }));
    range.append(`${end === 'from' ? 'From' : 'to'} `, select, ' ');
  }
  return range;
}

function showConnection() {
  const inputs = [...$('device').options].filter(({ value }) => value);
  const chosen = inputs.length === 1 ? inputs[0] : inputs.find(({ value }) => value === $('device').value);
  const name = chosen?.text ?? (inputs.length > 0 ? `${inputs.length} inputs` : 'no input');
  const detail = Object.assign(document.createElement('span'), { className: 'wide', textContent: `: ${name}` });
  $('connect-label').replaceChildren('MIDI', detail);
  $('connect').title = `MIDI: ${name}`;
  $('midi-light').hidden = inputs.length === 0;
  $('midi-hint').hidden = true;
  $('midi-panel').hidden = false;
}

$('device').addEventListener('change', () => {
  midi.choose($('device').value);
  showConnection();
});
$('connect').addEventListener('click', async () => {
  $('midi').showModal();
  if (midi.access)
    return;

  start(); // The messages cannot start the audio, but this click can
  try {
    await midi.connect();
  } catch {
    $('midi-hint').textContent = 'The browser did not give access to MIDI. Allow it in the settings of this site, then try again.';
  }
});
$('midi').addEventListener('close', () => midi.learn(null));
$('connect').hidden = !MidiInput.supported;
midi.reconnect();

showMappings();

try {
  const response = await fetch('beats/index.json');
  if (!response.ok)
    throw new Error(`Could not download the beats (${response.status})`);

  const beats = await response.json();
  const query = new URLSearchParams(location.search).get('beat');
  const find = (name) => beats.find(({ file }) => file === name);
  let shared;
  try {
    shared = await sharedBeat(query);
    if (shared)
      shared.loops = await engine.describeLoops(shared.text); // The index has the ones of the bundled beats
  } catch {
    $('error').textContent = 'Could not read the shared beat. Using a bundled beat instead.';
    $('error').hidden = false;
  }
  showBeats(beats, shared);
  choose(shared ?? find(`${query}.json`) ?? find(settings.beat) ?? find(FIRST_BEAT) ?? beats[0]);
  // Not with scrollIntoView(), which can scroll the page too
  const current = document.querySelector('.beats [aria-pressed="true"]');
  $('beats-panel').scrollTop = current.offsetTop - $('beats-panel').offsetTop - $('beats-panel').clientHeight / 2;
} catch (error) {
  showError(error);
}
