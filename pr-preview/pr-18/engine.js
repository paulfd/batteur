// Plays the beats in the page: downloads the kit, and talks to the audio thread.

const PARALLEL_DOWNLOADS = 8;
const KITS_FOLDER = 'kits/';

async function download(path, signal) {
  const response = await fetch(new URL(path, import.meta.url), { signal });
  if (!response.ok)
    throw new Error(`Could not download ${path} (${response.status})`);

  return response.arrayBuffer();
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
      samples.push([`/${sample}`, await download(sample, signal)]);
      signal.throwIfAborted();
      onprogress(samples.length / names.length);
    }
  };
  await Promise.all(Array.from({ length: PARALLEL_DOWNLOADS }, worker));
  return [[`/${path}`, sfz], ...samples];
}

export class Engine {
  /**
   * @param {object} callbacks
   * @param {(state) => void} callbacks.onstate the state of the player, see processor.js
   * @param {(error: Error) => void} callbacks.onfail the audio cannot go on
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
    this.files = await downloadKit(file, onprogress, this.kitDownload.signal);
    this.onfirstkit();
    await this.sendKit();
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
