// The page: ties the switches, the beats and the MIDI input to the engine.

import { Dial } from './dial.js';
import { Engine } from './engine.js';
import { MidiInput, describe } from './midi.js';

const FIRST_BEAT = 'Rock Driving.json';
const KITS = {
  Tiny_Black_Pearl: 'Tiny Black Pearl',
  Tiny_Red_Zeppelin: 'Tiny Red Zeppelin',
  Tiny_Blonde_Bop: 'Tiny Blonde Bop',
  Tiny_Buskman: 'Tiny Buskman',
};
const STATUS = ['Ready', 'Intro', 'Playing', 'Fill', 'Moving on', 'Ending'];
const [STOPPED, , PLAYING, FILL, NEXT, ENDING] = STATUS.keys();
const DOUBLE_TAP = 750; // Double-tap stop window, in milliseconds
const HOLD_INITIAL = 750; // Initial hold before Tier 1 arms, in milliseconds
const HOLD_DELAY = 300; // Before hold sweep starts visually, in milliseconds
const HOLD_STEP_MIN = 850; // Clamped 2-beat hold step bounds per tier, in milliseconds
const HOLD_STEP_MAX = 1200;
const HOLD_TIER_SETTLE = 0.30; // Solid-color dwell before next-tier sweep starts
const CONTROLS = { main: 'Main switch', accent: 'Accent switch', break: 'Break switch', tap: 'Tap tempo' };
const KEYS = { Space: 'main', KeyA: 'accent', KeyB: 'break', KeyT: 'tap' };
const LONGEST_TAP = 2000; // Between two taps, in milliseconds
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
  holdDuration: DOUBLE_TAP / 1000,
  onstate(state) {
    dial.setState({ ...state, playing: state.status !== STOPPED });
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
    $('main-hint').textContent = needsClick ? 'Click the page once to allow the sound' : 'Press to play the intro';
    $('status').textContent = STATUS[status];
    $('count').textContent = status === FILL ? `${fill + 1} of ${beat.parts[part].fills}` : '';
  }
  showGestures();
}

function holdStepMs() {
  const bpm = Number($('tempo').value) || (beat ? beat.bpm : 120);
  return Math.min(HOLD_STEP_MAX, Math.max(HOLD_STEP_MIN, 120000 / (bpm > 0 ? bpm : 120)));
}

function tierColor(tier) {
  return tier % 2 === 1 ? 'var(--cymbals)' : 'var(--toms)';
}

// What the main switch does, and which gesture it recognized
function showGestures() {
  if (!beat)
    return;

  const playing = status !== STOPPED;
  const numParts = beat.parts.length;
  const canMove = numParts > 1 && [PLAYING, FILL].includes(status);
  const holding = pressed.has('main') && canMove;
  const step = holdStepMs();
  const heldMs = holding ? Math.max(0, performance.now() - mainDownTime) : 0;
  const tier = (holding && heldMs + 1e-6 >= HOLD_INITIAL)
    ? 1 + Math.floor((heldMs - HOLD_INITIAL + 1e-6) / step)
    : 0;
  const moves = holding && tier >= 1 && tier < numParts;
  const cancels = holding && tier >= numParts;

  let coming = -1;
  let baseBg = (pressed.has('main') && !canMove) ? '#c9d6e2' : 'var(--text)';
  let sweepBg = 'var(--cymbals)';
  let sweep = 0;

  if (cancels) {
    baseBg = '#c9d6e2';
  } else if (moves) {
    coming = (part + tier) % numParts;
    baseBg = tierColor(tier);
    const nextTier = tier + 1;
    sweepBg = nextTier >= numParts ? '#c9d6e2' : tierColor(nextTier);
    const tierStart = HOLD_INITIAL + (tier - 1) * step;
    const tierFrac = (heldMs - tierStart) / step;
    if (tierFrac > HOLD_TIER_SETTLE)
      sweep = Math.min(1, Math.max(0, (tierFrac - HOLD_TIER_SETTLE) / (1 - HOLD_TIER_SETTLE)));
  } else if (holding && heldMs >= HOLD_DELAY) {
    coming = (part + 1) % numParts;
    sweepBg = tierColor(1);
    sweep = Math.min(1, Math.max(0, (heldMs - HOLD_DELAY) / (HOLD_INITIAL - HOLD_DELAY)));
  }

  const mainBtn = $('main');
  mainBtn.classList.toggle('can-move', canMove);
  mainBtn.style.setProperty('--base-bg', baseBg);
  mainBtn.style.setProperty('--sweep-bg', sweepBg);
  mainBtn.style.setProperty('--held', `${(sweep * 100).toFixed(2)}%`);

  if (cancels) {
    $('main-label').textContent = 'Cancel';
    $('main-hint').textContent = `Release to stay on ${beat.parts[part].name}`;
  } else if (moves) {
    $('main-label').textContent = `Release for ${beat.parts[coming].name}`;
    if (tier + 1 < numParts) {
      const nextComing = (part + tier + 1) % numParts;
      $('main-hint').textContent = `Keep holding for ${beat.parts[nextComing].name}`;
    } else {
      $('main-hint').textContent = 'Keep holding to cancel';
    }
  } else {
    $('main-label').textContent = 'Start';
    if (kitReady)
      $('main-hint').textContent = needsClick ? 'Click the page once to allow the sound' : 'Press to play the intro';
  }

  $('main-label').hidden = playing && !moves && !cancels;
  $('main-hint').hidden = playing && !moves && !cancels;
  $('gestures').hidden = !playing || moves || cancels;
  $('hold').hidden = numParts === 1;
  $('hold').innerHTML = `<small>Hold</small> ${numParts > 2 ? 'Pick part' : 'Next part'}`;
  $('break').hidden = !beat.hasBreak;
  for (const [id, itsStatus] of [['press', FILL], ['hold', NEXT], ['twice', ENDING]])
    $(id).classList.toggle('recognized', status === itsStatus);

  for (const [index, item] of [...$('parts').children].entries()) {
    index === part ? item.setAttribute('aria-current', 'true') : item.removeAttribute('aria-current');
    const isComing = index === coming;
    item.classList.toggle('coming', isComing);
    item.classList.toggle('tier-even', isComing && tier >= 2 && tier % 2 === 0);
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
  $('tempo').value = bpm;
  $('bpm').value = bpm;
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

let onfirstbeat;
const firstBeat = new Promise((resolve) => { onfirstbeat = resolve; });

async function selectBeat(entry) {
  const response = await fetch(`beats/${encodeURIComponent(entry.file)}`);
  if (!response.ok)
    throw new Error(`Could not download ${entry.name} (${response.status})`);

  const text = await response.text();
  if (entry !== selected)
    return; // Another one was chosen since

  const isCurrent = !audioReady || await engine.request('loadBeat', [entry.file, text, tempoOf(entry)]);
  if (!isCurrent)
    return;

  beat = entry;
  beatText = text;
  $('beat-name').textContent = titleOf(beat);
  $('parts').replaceChildren(...beat.parts.map(({ name }) => Object.assign(document.createElement('li'), { textContent: name })));
  dial.setBeat(beat.signature, previewOf(JSON.parse(text)));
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
  remember({ beat: entry.file });
  const address = new URL(location);
  address.searchParams.set('beat', entry.file.replace(/\.json$/, ''));
  history.replaceState(null, '', address);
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
  const { min, max } = $('tempo');
  chosenTempo = Math.min(Math.max(Math.round(bpm), Number(min)), Number(max));
  applyTempo(chosenTempo);
}

function applyTempo(bpm) {
  setTempo(bpm);
  if (audioReady)
    engine.send('setTempo', bpm, tempoOf(selected));
}

let taps = [];
function tapTempo(time) {
  if (time - taps.at(-1) > LONGEST_TAP)
    taps = [];

  taps = [...taps, time].slice(-TAPS);
  if (taps.length < 2 || !beat)
    return;

  // One tap per beat of the signature, which the dial numbers
  const [, unit] = beat.signature;
  changeTempo(60000 * (taps.length - 1) / (time - taps[0]) * 4 / unit);
}

$('reset-tempo').addEventListener('click', () => {
  chosenTempo = null;
  taps = [];
  applyTempo(Math.round(beat.bpm));
});
$('tempo').addEventListener('input', () => changeTempo(Number($('tempo').value)));
$('slower').addEventListener('click', () => changeTempo(Number($('tempo').value) - 1));
$('quicker').addEventListener('click', () => changeTempo(Number($('tempo').value) + 1));
$('bpm').addEventListener('change', () => {
  const bpm = $('bpm').valueAsNumber;
  bpm ? changeTempo(bpm) : setTempo(Number($('tempo').value));
});
$('bpm').addEventListener('focus', () => $('bpm').select());
$('bpm').addEventListener('keydown', ({ key }) => key === 'Enter' && $('bpm').blur());

// On touch interfaces, tap the tempo readout to type a number or slide to scrub it:
// left/down slows down, right/up speeds up, with coarse horizontal and fine vertical sensitivity.
const tempoValue = document.querySelector('.tempo .value');
const bpmReadout = document.querySelector('.bpm-readout');
const SCRUB_THRESHOLD = 8; // px before a touch becomes a slide
const SCRUB_COARSE_BPM_PER_PX = 0.45; // horizontal (left/right)
const SCRUB_FINE_BPM_PER_PX = 0.15; // vertical (down/up)
let tempoScrub = null;
bpmReadout.addEventListener('pointerdown', (event) => {
  if (event.pointerType !== 'touch' || !event.isPrimary)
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
    bpm: Number($('tempo').value),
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
    bpmReadout.classList.add('scrubbing');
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
  const { min, max } = $('tempo');
  tempoScrub.bpm = Math.min(Math.max(tempoScrub.bpm + deltaX + deltaY, Number(min)), Number(max));
  changeTempo(tempoScrub.bpm);
});
function endTempoScrub(event, cancelled) {
  if (!tempoScrub || event.pointerId !== tempoScrub.id)
    return;

  const wasDragging = tempoScrub.dragging;
  tempoScrub = null;
  tempoValue.classList.remove('scrubbing');
  bpmReadout.classList.remove('scrubbing');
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

function showBeats(beats) {
  const families = new Map();
  for (const entry of beats) {
    const family = familyOfGroup.get(entry.group) ?? entry.group;
    families.set(family, [...(families.get(family) ?? []), entry]);
  }
  const sections = [...families].sort(([a], [b]) => a.localeCompare(b)).map(([family, entries]) => {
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
    $('beat-credit').append(`Beats: ${dataset.length} of the ${beats.length} are cut from the `, link, ' by Google LLC, edited, ', license, '.');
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
  showBeats(beats);
  const shared = new URLSearchParams(location.search).get('beat');
  const find = (name) => beats.find(({ file }) => file === name);
  choose((shared && find(`${shared}.json`)) ?? find(settings.beat) ?? find(FIRST_BEAT) ?? beats[0]);
  // Not with scrollIntoView(), which can scroll the page too
  const current = document.querySelector('.beats [aria-pressed="true"]');
  $('beats-panel').scrollTop = current.offsetTop - $('beats-panel').offsetTop - $('beats-panel').clientHeight / 2;
} catch (error) {
  showError(error);
}
