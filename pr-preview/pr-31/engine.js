// Plays the beats in the page: downloads the kit, and talks to the audio thread.

const PARALLEL_DOWNLOADS = 8;
const KITS_FOLDER = 'kits/';
const SAMPLE_RATE = 44100; // Of all the samples of the kits

async function download(path, signal) {
  const response = await fetch(new URL(path, import.meta.url), { signal });
  if (!response.ok)
    throw new Error(`Could not download ${path} (${response.status})`);

  return response.arrayBuffer();
}

// The audio thread has no time to decode the FLAC files while it plays, so it gets WAV
// files. The samples have 16 bits, which the conversion keeps as they are.
const decoder = new OfflineAudioContext(1, 1, SAMPLE_RATE);
const WAV_HEADER_SIZE = 44;
const ascii = (text) => [...text].reduce((value, letter) => value * 256 + letter.charCodeAt(0), 0);

async function decode(flac) {
  const samples = (await decoder.decodeAudioData(flac)).getChannelData(0);
  const wav = new ArrayBuffer(WAV_HEADER_SIZE + 2 * samples.length);
  const header = new DataView(wav);
  header.setUint32(0, ascii('RIFF'));
  header.setUint32(4, wav.byteLength - 8, true); // The size of what follows
  header.setUint32(8, ascii('WAVE'));
  header.setUint32(12, ascii('fmt '));
  header.setUint32(16, 16, true); // The size of the format
  header.setUint16(20, 1, true); // Integers
  header.setUint16(22, 1, true); // Channels
  header.setUint32(24, SAMPLE_RATE, true);
  header.setUint32(28, 2 * SAMPLE_RATE, true); // Bytes per second
  header.setUint16(32, 2, true); // Bytes per sample, for all the channels
  header.setUint16(34, 16, true); // Bits per sample
  header.setUint32(36, ascii('data'));
  header.setUint32(40, 2 * samples.length, true);
  const integers = new Int16Array(wav, WAV_HEADER_SIZE);
  for (let i = 0; i < samples.length; i++)
    integers[i] = Math.max(-32768, Math.min(32767, Math.round(32768 * samples[i])));

  return wav;
}

// The files are [path, content] pairs, and the first one is the SFZ file
async function downloadKit(file, onprogress, signal) {
  const path = KITS_FOLDER + file;
  const sfz = await download(path, signal);
  const text = new TextDecoder().decode(sfz);
  const folder = `${KITS_FOLDER}${text.match(/default_path=(\S+)/)[1]}`;
  const names = [...new Set([...text.matchAll(/sample=(\S+)/g)].map(([, name]) => name))];
  const samples = [];
  let next = 0;
  const worker = async () => {
    while (next < names.length) {
      const sample = folder + names[next++];
      samples.push([`/${sample}`, await decode(await download(sample, signal))]);
      signal.throwIfAborted();
      onprogress(samples.length / names.length);
    }
  };
  await Promise.all(Array.from({ length: PARALLEL_DOWNLOADS }, worker));
  return [[`/${path}`, sfz], ...samples];
}

export class Engine {
  /**
   * @param {object} options
   * @param {(state) => void} options.onstate the state of the player, see processor.js
   * @param {(error: Error) => void} options.onfail the audio cannot go on
   */
  constructor({ onstate, onfail }) {
    this.onstate = onstate;
    this.onfail = onfail;
    this.requests = new Map();
    this.nextId = 0;
    this.files = null; // The kit to send to the audio thread
    this.firstKit = new Promise((resolve) => { this.onfirstkit = resolve; });
    // The downloads do not wait for the visitor, but the audio has to
    this.wasm = download('batteur.wasm');
    this.wasm.catch(onfail);
  }

  /**
   * The hits of a beat for the dial, as the index has them for the bundled beats. This runs the
   * library in the page, since the audio thread only starts with a click.
   *
   * @param {string} text the description of the beat
   * @returns {Promise<{ bars: number, hits: number[][] }[]>} the loop of each part
   */
  async describeLoops(text) {
    const wasm = await WebAssembly.compile(await this.wasm);
    const { default: createBatteur } = await import('./batteur.js');
    const batteur = await createBatteur({
      instantiateWasm: (imports, done) => {
        WebAssembly.instantiate(wasm, imports).then((instance) => done(instance, wasm));
        return {};
      },
    });
    return JSON.parse(batteur.ccall('engine_describe_loops', 'string', ['string', 'string'], ['shared', text]));
  }

  /**
   * Start the audio. The browsers only allow it from a click or a key.
   */
  start() {
    if (!this.context) {
      // Otherwise the silent switch of an iPhone mutes the page
      if (navigator.audioSession)
        navigator.audioSession.type = 'playback';

      this.context = new AudioContext({ latencyHint: 'interactive' });
      this.volume = new GainNode(this.context);
      this.started = this.connect();
    }
    if (this.context.state !== 'running')
      this.context.resume().catch(() => {}); // Refused outside of a click, the next one tries again

    return this.started;
  }

  // Without a click, it is ready but does not run
  whenRunning() {
    return new Promise((resolve) => {
      const check = () => {
        if (this.context.state !== 'running')
          return;

        this.context.removeEventListener('statechange', check);
        resolve();
      };
      this.context.addEventListener('statechange', check);
      check();
    });
  }

  async connect() {
    const { context } = this;
    const [wasm] = await Promise.all([
      this.wasm,
      context.audioWorklet.addModule(new URL('processor.js', import.meta.url)),
    ]);
    this.node = new AudioWorkletNode(context, 'batteur', {
      numberOfInputs: 0,
      outputChannelCount: [2],
      processorOptions: { wasm },
    });
    this.node.connect(this.volume).connect(context.destination);
    this.node.port.onmessage = ({ data }) => this.receive(data);
    this.node.onprocessorerror = () => this.onfail(new Error('The audio stopped working'));
    await this.firstKit;
    await this.sendKit();
  }

  /**
   * Change the kit. The previous one plays until then. This rejects with an
   * AbortError if another call replaces it.
   *
   * @param {string} file the name of its SFZ file
   * @param {(ratio: number) => void} onprogress the download, up to 1
   */
  async loadKit(file, onprogress) {
    this.kitDownload?.abort();
    this.kitDownload = new AbortController();
    const { signal } = this.kitDownload;
    this.files = await downloadKit(file, onprogress, signal);
    this.onfirstkit();
    await this.sendKit();
    signal.throwIfAborted();
  }

  // Returns when the audio thread has the last kit, or right away before it starts
  sendKit() {
    if (this.node && this.files) {
      const { files } = this;
      this.files = null;
      this.sent = this.request('loadKit', [files], files.map(([, data]) => data));
    }
    return this.sent;
  }

  receive({ state, id, result, error }) {
    if (state) {
      this.onstate(state);
      return;
    }

    const request = this.requests.get(id);
    this.requests.delete(id);
    if (error)
      request ? request.reject(new Error(error)) : console.error(error);
    else
      request?.resolve(result);
  }

  send(method, ...args) {
    this.node.port.postMessage({ method, args });
  }

  request(method, args, transfer = []) {
    return new Promise((resolve, reject) => {
      const id = this.nextId++;
      this.requests.set(id, { resolve, reject });
      this.node.port.postMessage({ id, method, args }, transfer);
    });
  }

  setVolume(gain) {
    this.volume?.gain.setTargetAtTime(gain, this.context.currentTime, 0.01);
  }
}
