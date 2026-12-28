// The MIDI input, and the messages which act on the switches.
//
// A mapping is { type: 'note' | 'cc', number, channel }, with a channel from 0 to 15
// or null for any.

const STORAGE_KEY = 'batteur.midi';
const DEVICE_KEY = 'batteur.midi.device'; // Exists once the visitor has connected
const DEFAULT_MAPPINGS = {
  main: { type: 'cc', number: 64, channel: null }, // The usual sustain pedal
  accent: null,
  break: null,
  tap: null,
};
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

export class MidiInput {
  /**
   * @param {object} callbacks
   * @param {(control: string, pressed: boolean, time: number) => void} callbacks.onswitch
   * @param {(names: { id, name }[]) => void} callbacks.ondevices
   * @param {() => void} callbacks.onmappings the mappings or the learning changed
   * @param {() => void} callbacks.onactivity a message that could act on a switch came in
   * @param {(text: string) => void} callbacks.onmessage a message came in
   */
  constructor(callbacks) {
    Object.assign(this, callbacks);
    this.mappings = restore();
    this.device = restoreDevice() ?? ''; // All of them when empty
    this.learning = null; // The switch that waits for a message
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
      pressed = value >= 64;
    } else {
      return;
    }

    this.onactivity();
    if (pressed) {
      this.onmessage(describe({ type, number, channel }));
      if (this.learning) {
        this.map(this.learning, { type, number, channel });
        return;
      }
    }

    for (const [control, mapping] of Object.entries(this.mappings)) {
      if (mapping?.type === type && mapping.number === number
        && (mapping.channel === null || mapping.channel === channel))
        this.onswitch(control, pressed, timeStamp);
    }
  }

  learn(control) {
    this.learning = control;
    this.onmappings();
  }

  map(control, mapping) {
    // A message only acts on one switch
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
}
