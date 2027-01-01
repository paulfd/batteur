// The MIDI input, and the messages which act on the switches and the sliders.
//
// A mapping is { type: 'note' | 'cc', number, channel }, with a channel from 0 to 15
// or null for any. The one of a slider is always a controller, and has the positions of the
// slider at both ends of it, { from, to }, in percent. `from` can be the highest.

const STORAGE_KEY = 'batteur.midi';
const DEVICE_KEY = 'batteur.midi.device'; // Exists once the visitor has connected
const DEFAULT_MAPPINGS = {
  main: { type: 'cc', number: 64, channel: null }, // The usual sustain pedal
  accent: null,
  break: null,
  tap: null,
  busyness: null,
  intensity: null,
  tightness: null,
};
const SLIDERS = ['busyness', 'intensity', 'tightness'];
const FULL_RANGE = { from: -100, to: 100 };
const MAX_VALUE = 127;
const CHANNEL_MODE = 120; // The controllers from there on are commands, such as "all notes off"
const NOTE_NAMES = ['C', 'C♯', 'D', 'D♯', 'E', 'F', 'F♯', 'G', 'G♯', 'A', 'A♯', 'B'];

function restore() {
  try {
    return { ...DEFAULT_MAPPINGS, ...JSON.parse(localStorage.getItem(STORAGE_KEY)) };
  } catch {
    return { ...DEFAULT_MAPPINGS };
  }
}

function save(key, value) {
  try {
    localStorage.setItem(key, value);
  } catch {
    // It lasts as long as the page then
  }
}

function restoreDevice() {
  try {
    return localStorage.getItem(DEVICE_KEY);
  } catch {
    return null;
  }
}

export function describe(mapping) {
  if (!mapping)
    return 'Not set';

  const { type, number, channel } = mapping;
  const name = type === 'cc'
    ? `CC ${number}${number === 64 ? ' (sustain)' : ''}`
    : `Note ${NOTE_NAMES[number % 12]}${Math.floor(number / 12) - 1}`;
  return channel === null ? name : `${name}, channel ${channel + 1}`;
}

/** The position of a slider, from -1 to 1, for a value of its controller. */
export function positionOf({ from, to }, value) {
  const position = (from + (to - from) * value / MAX_VALUE) / 100;
  // No value is right in the middle of 0 and 127, so the closest ones stand for it
  const step = Math.abs(to - from) / MAX_VALUE / 100;
  return Math.abs(position) < step ? 0 : position;
}

export class MidiInput {
  /**
   * @param {object} callbacks
   * @param {(control: string, pressed: boolean, time: number) => void} callbacks.onswitch
   * @param {(control: string, position: number) => void} callbacks.onslide
   * @param {(names: { id, name }[]) => void} callbacks.ondevices
   * @param {() => void} callbacks.onmappings the mappings or the learning changed
   * @param {() => void} callbacks.onactivity a message that could act on a control came in
   * @param {(text: string) => void} callbacks.onmessage a message came in
   */
  constructor(callbacks) {
    Object.assign(this, callbacks);
    this.mappings = restore();
    this.device = restoreDevice() ?? ''; // All of them when empty
    this.learning = null; // The control that waits for a message
    this.receive = this.receive.bind(this);
    this.connection = null; // Two of them would get each message twice
  }

  static get supported() { return 'requestMIDIAccess' in navigator; }

  /**
   * Connect again without a question, if the visitor did in an earlier visit.
   *
   * @returns {Promise<boolean>} whether it could
   */
  async reconnect() {
    if (!MidiInput.supported || restoreDevice() === null)
      return false;

    try {
      const { state } = await navigator.permissions.query({ name: 'midi' });
      if (state !== 'granted')
        return false;

      await this.connect();
      return true;
    } catch {
      return false; // Not all the browsers know this permission
    }
  }

  choose(device) {
    this.device = device;
    save(DEVICE_KEY, device);
  }

  connect() {
    this.connection ??= this.open().catch((error) => {
      this.connection = null;
      throw error;
    });
    return this.connection;
  }

  async open() {
    this.access = await navigator.requestMIDIAccess();
    save(DEVICE_KEY, this.device);
    this.access.addEventListener('statechange', () => this.update());
    this.update();
  }

  update() {
    const inputs = [...this.access.inputs.values()].filter(({ state }) => state === 'connected');
    // Adding the same listener again does nothing
    for (const input of inputs)
      input.addEventListener('midimessage', this.receive);

    this.ondevices(inputs.map(({ id, name }) => ({ id, name })));
  }

  receive({ data, target, timeStamp }) {
    if (this.access.inputs.get(this.device)?.state === 'connected' && target?.id !== this.device)
      return;

    const kind = data[0] & 0xf0;
    const channel = data[0] & 0x0f;
    const [, number, value] = data;
    let type;
    let pressed;
    if (kind === 0x90 || kind === 0x80) {
      type = 'note';
      pressed = kind === 0x90 && value > 0;
    } else if (kind === 0xb0) {
      type = 'cc';
      if (number >= CHANNEL_MODE)
        return;

      pressed = value >= 64;
    } else {
      return;
    }

    this.onactivity();
    if (pressed || type === 'cc')
      this.onmessage(describe({ type, number, channel }));

    if (SLIDERS.includes(this.learning)) {
      if (type === 'cc') {
        const { from, to } = this.mappings[this.learning] ?? FULL_RANGE;
        this.map(this.learning, { type, number, channel, from, to });
      }
    } else if (this.learning && pressed) {
      this.map(this.learning, { type, number, channel });
      return;
    }

    for (const [control, mapping] of Object.entries(this.mappings)) {
      if (mapping?.type !== type || mapping.number !== number
        || (mapping.channel !== null && mapping.channel !== channel))
        continue;

      if (SLIDERS.includes(control))
        this.onslide(control, positionOf(mapping, value));
      else
        this.onswitch(control, pressed, timeStamp);
    }
  }

  learn(control) {
    this.learning = control;
    this.onmappings();
  }

  map(control, mapping) {
    // A message only acts on one control
    for (const [other, current] of Object.entries(this.mappings)) {
      if (mapping && current?.type === mapping.type && current.number === mapping.number
        && (current.channel === null || current.channel === mapping.channel))
        this.mappings[other] = null;
    }
    this.mappings[control] = mapping;
    this.learning = null;
    save(STORAGE_KEY, JSON.stringify(this.mappings));
    this.onmappings();
  }

  /** @param {{ from?: number, to?: number }} range in percent */
  setRange(control, range) {
    Object.assign(this.mappings[control], range);
    save(STORAGE_KEY, JSON.stringify(this.mappings));
  }
}
