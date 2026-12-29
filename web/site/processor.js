// Runs batteur and sfizz on the audio thread. The page sends { id, method, args }
// messages, and those with an id get an answer. It gets the state of the player back.

import createBatteur from './batteur.js';

const BLOCK_SIZE = 128;
const BLOCKS_PER_REPORT = 8;
const BLOCKS_PER_SAMPLE = 4; // When a kit loads while another one plays
const NOTES = 128;
const STOPPED = 0;

// The audio thread has no clock in most browsers, and sfizz reads it
globalThis.performance ??= { now: () => currentTime * 1000 };

class BatteurProcessor extends AudioWorkletProcessor {
  constructor({ processorOptions }) {
    super();
    this.holdDuration = processorOptions.holdDuration; // In seconds
    this.blocks = 0;
    this.hits = [];
    this.hasKit = false;
    this.loading = null; // The kit that loads in steps
    this.lastStatus = STOPPED;
    this.beatLoaded = null; // Answers when the next beat replaces the current one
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
      const result = await this[method](...args);
      if (id !== undefined)
        this.port.postMessage({ id, result });
    } catch (error) {
      this.port.postMessage({ id, error: String(error) });
    }
  }

  // The files are [path, ArrayBuffer] pairs, and the first one is the SFZ file.
  // While another kit plays, they load one at a time between the blocks of audio.
  loadKit(files) {
    if (this.loading) {
      this.removeFiles(this.loading.files);
      this.loading.finish();
      this.loading = null;
    }

    this.module._engine_prepare_kit();
    this.addFile(files[0]);
    return new Promise((resolve, reject) => {
      this.loading = { files, count: 1, finish: resolve, fail: reject };
      while (!this.hasKit && this.loading)
        this.loadNextSample();
    });
  }

  addFile([path, data]) {
    const { module } = this;
    const pointer = module._malloc(data.byteLength || 1);
    if (!pointer)
      throw new Error('Not enough memory for the drum kit');

    module.HEAPU8.set(new Uint8Array(data), pointer);
    module.ccall('engine_add_file', null, ['string', 'number', 'number'], [path, pointer, data.byteLength]);
    module._free(pointer);
  }

  removeFiles(files) {
    for (const [path] of files)
      this.module.ccall('engine_remove_file', null, ['string'], [path]);
  }

  loadNextSample() {
    const { module, loading } = this;
    const { files, finish, fail } = loading;
    const [main] = files[0];
    try {
      this.addFile(files[loading.count++]);
      const isLast = loading.count >= files.length;
      if (!this.hasKit && !isLast)
        return;

      const loaded = module.ccall('engine_load_kit', 'boolean', ['string'], [main]);
      if (!isLast)
        return;

      const missing = module.ccall('engine_missing_files', 'string').split('\n').filter(Boolean);
      this.removeFiles(files);
      if (!loaded || missing.length > 0)
        throw new Error(`Could not load the drum kit ${missing.join(', ')}`);

      module._engine_use_kit();
      this.hasKit = true;
      this.loading = null;
      finish();
    } catch (error) {
      this.removeFiles(files);
      this.loading = null;
      fail(error);
    }
  }

  // A beat that replaces another one while it plays starts on the next bar line.
  // The answer comes then, or right away when nothing plays. It is false if yet another beat took its place.
  loadBeat(name, json, bpm) {
    this.cancelBeat();
    if (!this.module.ccall('engine_load_beat', 'boolean', ['string', 'string', 'number'], [name, json, bpm]))
      throw new Error(`Could not load ${name}`);

    this.releaseTime = -Infinity;
    if (!this.module._engine_beat_waits())
      return true;

    return new Promise((resolve) => { this.beatLoaded = resolve; });
  }

  cancelBeat() {
    this.module._engine_cancel_beat();
    this.beatLoaded?.(false);
    this.beatLoaded = null;
  }

  // The same gestures as the main switch of the plug-in
  pressMain() {
    this.pressTime = currentTime;
  }

  releaseMain() {
    const { module } = this;
    if (module._engine_status() === STOPPED) {
      module._engine_start();
      this.releaseTime = currentTime;
      return;
    }

    const totalParts = module._engine_total_parts();
    const bpm = module._engine_tempo ? module._engine_tempo() : 120;
    const held = currentTime - this.pressTime;
    const step = Math.min(1.20, Math.max(0.85, 120 / (bpm > 0 ? bpm : 120)));
    const tier = (totalParts > 1 && held + 1e-9 >= this.holdDuration)
      ? 1 + Math.floor((held - this.holdDuration + 1e-9) / step)
      : 0;
    if (tier >= 1 && tier < totalParts) {
      const target = (module._engine_part() + tier) % totalParts;
      module._engine_go_to_part(target);
      this.releaseTime = currentTime;
    } else if (tier >= totalParts && totalParts > 1) {
      // Canceled hold: keep double-tap window expired so a subsequent tap plays a fill
      this.releaseTime = -Infinity;
    } else if (currentTime - this.releaseTime < this.holdDuration) {
      module._engine_end();
      this.releaseTime = currentTime;
    } else {
      module._engine_fill_in();
      this.releaseTime = currentTime;
    }
  }

  accent(pressed) { this.module._engine_accent(pressed); }
  playBreak() { this.module._engine_break(); }
  silence() { this.module._engine_silence(); }
  setTempo(bpm, nextBpm) { this.module._engine_set_tempo(bpm, nextBpm); }

  process(inputs, [output]) {
    if (!this.running)
      return true;

    const { module } = this;
    module._engine_render();
    if (this.beatLoaded && !module._engine_beat_waits()) {
      this.releaseTime = -Infinity;
      this.beatLoaded(true);
      this.beatLoaded = null;
    }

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

    if (this.loading && currentFrame / BLOCK_SIZE % BLOCKS_PER_SAMPLE === 0)
      this.loadNextSample();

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
