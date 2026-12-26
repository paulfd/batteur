// Runs batteur and sfizz on the audio thread. The page sends { id, method, args }
// messages, and those with an id get an answer. It gets the state of the player back.

import createBatteur from './batteur.js';

const BLOCK_SIZE = 128;
const BLOCKS_PER_REPORT = 8;
const NOTES = 128;
const STOPPED = 0;

// Of the LV2 plug-in, in seconds
const SWITCH_DURATION = 0.75;

// The audio thread has no clock in most browsers, and sfizz reads it
globalThis.performance ??= { now: () => currentTime * 1000 };

class BatteurProcessor extends AudioWorkletProcessor {
  constructor({ processorOptions }) {
    super();
    this.blocks = 0;
    this.hits = [];
    this.lastStatus = STOPPED;
    this.pressTime = -Infinity;
    this.releaseTime = -Infinity;
    this.ready = this.create(processorOptions.wasm);
    this.port.onmessage = ({ data }) => this.receive(data);
  }

  async create(wasm) {
    this.module = await createBatteur({
      // There is no fetch() here, so the page sends the bytes
      instantiateWasm: (imports, done) => {
        const module = new WebAssembly.Module(wasm);
        done(new WebAssembly.Instance(module, imports), module);
        return {};
      },
    });
    this.module._engine_create(sampleRate);
    this.output = [0, 1].map((channel) => this.module._engine_output(channel) / 4);
    this.hitsStart = this.module._engine_hits() / 4;
    this.running = true;
  }

  async receive({ id, method, args }) {
    try {
      await this.ready;
      const result = this[method](...args);
      if (id !== undefined)
        this.port.postMessage({ id, result });
    } catch (error) {
      this.port.postMessage({ id, error: String(error) });
    }
  }

  // The files are [path, ArrayBuffer] pairs, and the first one is the SFZ file
  loadKit(files) {
    const { module } = this;
    for (const [path, data] of files) {
      const pointer = module._malloc(data.byteLength || 1);
      if (!pointer)
        throw new Error('Not enough memory for the drum kit');

      module.HEAPU8.set(new Uint8Array(data), pointer);
      module.ccall('engine_add_file', null, ['string', 'number', 'number'], [path, pointer, data.byteLength]);
      module._free(pointer);
    }

    const loaded = module.ccall('engine_load_kit', 'boolean', ['string'], [files[0][0]]);
    const missing = module.ccall('engine_missing_files', 'string').split('\n').filter(Boolean);
    // The samples are decoded by now
    for (const [path] of files)
      module.ccall('engine_remove_file', null, ['string'], [path]);

    if (!loaded || missing.length > 0)
      throw new Error(`Could not load the drum kit ${missing.join(', ')}`);
  }

  // A beat that replaces another one while it plays starts right away
  loadBeat(name, json) {
    const wasPlaying = this.module._engine_status() !== STOPPED;
    if (!this.module.ccall('engine_load_beat', 'boolean', ['string', 'string'], [name, json]))
      throw new Error(`Could not load ${name}`);

    this.releaseTime = -Infinity;
    if (wasPlaying)
      this.module._engine_start();
  }

  // The same gestures as the main switch of the LV2 plug-in
  pressMain() {
    this.pressTime = currentTime;
  }

  releaseMain() {
    const { module } = this;
    if (module._engine_status() === STOPPED)
      module._engine_start();
    else if (currentTime - this.releaseTime < SWITCH_DURATION)
      module._engine_end();
    else if (currentTime - this.pressTime < SWITCH_DURATION)
      module._engine_fill_in();
    else
      module._engine_next();

    this.releaseTime = currentTime;
  }

  accent(pressed) { this.module._engine_accent(pressed); }
  setTempo(bpm) { this.module._engine_set_tempo(bpm); }

  process(inputs, [output]) {
    if (!this.running)
      return true;

    const { module } = this;
    module._engine_render();
    const heap = module.HEAPF32; // It changes when the memory grows
    output.forEach((channel, index) => {
      const start = this.output[index];
      channel.set(heap.subarray(start, start + BLOCK_SIZE));
    });

    for (let note = 0; note < NOTES; note++) {
      const velocity = heap[this.hitsStart + note];
      if (velocity > 0) {
        this.hits.push({ note, velocity, position: module._engine_bar_position() });
        heap[this.hitsStart + note] = 0;
      }
    }

    if (++this.blocks >= BLOCKS_PER_REPORT) {
      this.blocks = 0;
      this.report();
    }
    return true;
  }

  report() {
    const { module } = this;
    const status = module._engine_status();
    if (status === STOPPED && this.lastStatus === STOPPED && this.hits.length === 0)
      return;

    this.lastStatus = status;
    this.port.postMessage({
      state: {
        status,
        part: module._engine_part(),
        fill: module._engine_fill(),
        position: module._engine_bar_position(),
        hits: this.hits,
      },
    });
    this.hits = [];
  }
}

registerProcessor('batteur', BatteurProcessor);
