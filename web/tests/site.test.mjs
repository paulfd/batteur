// Plays the built site in a browser. Run "npm test" after the build.

import assert from 'node:assert/strict';
import { readFile, readdir } from 'node:fs/promises';
import { after, before, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright';
import { serve } from './server.mjs';

const site = process.env.SITE ?? fileURLToPath(new URL('../build/site', import.meta.url));
const read = (path) => readFile(`${site}/${path}`, 'utf8');

let server;
let browser;

before(async () => {
  server = await serve(site);
  // As strict as the browsers of the visitors about the audio before a click
  browser = await chromium.launch({ args: ['--autoplay-policy=document-user-activation-required'] });
});

after(async () => {
  await browser?.close();
  server?.close();
});

// Stands for the MIDI devices, and for the speakers
function fakeDevices() {
  Object.defineProperty(navigator, 'audioSession', { value: { type: 'auto' } });
  const input = Object.assign(new EventTarget(), { id: 'pedal', name: 'Test pedal', state: 'connected' });
  const access = Object.assign(new EventTarget(), { inputs: new Map([['pedal', input]]) });
  navigator.requestMIDIAccess = async () => access;
  window.sendMidi = (...data) => input.dispatchEvent(Object.assign(new Event('midimessage'), { data }));

  const { connect } = AudioNode.prototype;
  AudioNode.prototype.connect = function (target, ...others) {
    if (target instanceof AudioDestinationNode) {
      window.analyser = new AnalyserNode(this.context, { fftSize: 32768 });
      connect.call(this, window.analyser);
    }
    return connect.call(this, target, ...others);
  };
  window.peak = () => {
    const samples = new Float32Array(window.analyser.fftSize);
    window.analyser.getFloatTimeDomainData(samples);
    return samples.reduce((peak, sample) => Math.max(peak, Math.abs(sample)), 0);
  };
}

async function open(run, options) {
  const context = await browser.newContext(options);
  const page = await context.newPage();
  const problems = [];
  page.setDefaultTimeout(15000);
  page.on('pageerror', (error) => problems.push(String(error)));
  page.on('console', (message) => message.type() === 'error' && problems.push(message.text()));
  page.on('request', (request) => {
    if (!request.url().startsWith(server.url))
      problems.push(`Request to another site: ${request.url()}`);
  });
  await page.addInitScript(fakeDevices);
  await page.goto(server.url);
  await status(page, 'Ready');
  await run(page);
  assert.deepEqual(problems, []);
  await context.close();
}

const status = (page, text) => page.locator('#status', { hasText: text }).waitFor();
const count = (page, text) => page.locator('#count', { hasText: text }).waitFor();
const faster = (page) => page.locator('#tempo').fill('240');

test('follows the gestures on the main switch', () => open(async (page) => {
  const main = page.locator('#main');
  await main.click();
  await status(page, 'Intro');
  await faster(page);
  await status(page, 'Playing');
  assert.ok(await page.evaluate(() => window.peak()) > 0.01);
  await count(page, 'Part 1 of 4');

  await main.click();
  await status(page, 'Fill');
  await status(page, 'Playing');

  await main.click({ delay: 900 });
  await status(page, 'Moving on');
  await count(page, 'Part 2 of 4');
  await status(page, 'Playing');

  await main.dblclick();
  await status(page, 'Ending');
  await status(page, 'Ready');
}));

test('plays with the computer keys', () => open(async (page) => {
  await page.keyboard.press('a');
  await page.waitForFunction(() => window.analyser && window.peak() > 0.01);
  await status(page, 'Ready');
  await page.keyboard.press('Space');
  await status(page, 'Intro');
}));

test('plays with a touch, even on a silent iPhone', () => open(async (page) => {
  await page.locator('#main').tap();
  await status(page, 'Playing');
  assert.ok(await page.evaluate(() => window.peak()) > 0.01);
  assert.equal(await page.evaluate(() => navigator.audioSession.type), 'playback');
}, { hasTouch: true, isMobile: true, viewport: { width: 390, height: 844 } }));

test('resumes the audio at the next touch when the system stopped it', () => open(async (page) => {
  await page.locator('#main').tap();
  await status(page, 'Playing');
  await page.evaluate(() => window.analyser.context.suspend());
  await page.locator('#beat-name').tap();
  await page.waitForFunction(() => window.analyser.context.state === 'running');
}, { hasTouch: true, isMobile: true, viewport: { width: 390, height: 844 } }));

test('starts once when pressed several times before the audio is ready', () => open(async (page) => {
  await page.evaluate(() => {
    const main = document.getElementById('main');
    for (const type of ['keydown', 'keyup', 'keydown', 'keyup', 'keydown', 'keyup'])
      main.dispatchEvent(new KeyboardEvent(type, { code: 'Space', bubbles: true }));
  });
  await page.keyboard.press('Shift'); // Lets the audio start
  await page.locator('#volume').click();
  await page.keyboard.press('a');
  await status(page, 'Intro');
  await faster(page);
  await status(page, 'Playing');
}));

test('goes on with another beat', () => open(async (page) => {
  await page.locator('#main').click();
  await status(page, 'Intro');
  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await page.locator('#beat-name', { hasText: 'Jazz Waltz' }).waitFor();
  assert.equal(await page.locator('#bpm').textContent(), '120');
  await faster(page);
  await status(page, 'Playing');
}));

test('loads all the beats', () => open(async (page) => {
  await page.locator('#accent').click();
  const buttons = page.locator('.beats button');
  const beats = JSON.parse(await read('beats/index.json'));
  assert.equal(await buttons.count(), beats.length);
  for (const { file, name } of beats) {
    await page.locator(`.beats button[data-file="${file}"]`).click();
    await page.locator('#beat-name').getByText(name, { exact: true }).waitFor();
  }
}));

test('learns the MIDI messages, and remembers them', () => open(async (page) => {
  const send = (...data) => page.evaluate((bytes) => window.sendMidi(...bytes), data);
  await page.getByRole('button', { name: 'Connect MIDI' }).click();
  await page.locator('#device', { hasText: 'Test pedal' }).waitFor();

  // The sustain pedal is the default
  await send(0xb0, 64, 127);
  await send(0xb0, 64, 0);
  await status(page, 'Intro');

  await page.getByRole('button', { name: 'Learn: Main switch' }).click();
  await send(0x99, 36, 100);
  await send(0x89, 36, 0);
  await page.locator('#mappings', { hasText: 'Note C2, channel 10' }).waitFor();
  await faster(page);
  await status(page, 'Playing');
  await send(0xb0, 64, 127);
  await send(0xb0, 64, 0);
  await send(0x90, 36, 100); // Another channel
  await send(0x90, 36, 0);
  await page.waitForTimeout(300);
  await status(page, 'Playing');
  await send(0x99, 36, 100);
  await send(0x99, 36, 0);
  await status(page, 'Fill');

  // The same message moves to the other switch
  await page.getByRole('button', { name: 'Learn: Accent switch' }).click();
  await send(0x99, 36, 100);
  assert.match(await page.locator('#mappings tr').first().textContent(), /Not set/);

  await page.reload();
  assert.match(await page.locator('#mappings tr').last().textContent(), /Note C2, channel 10/);
}));

test('plays all the kits', () => open(async (page) => {
  await page.locator('#main').click();
  await status(page, 'Intro');
  for (const kit of await page.locator('#kit option').evaluateAll((options) => options.map(({ value }) => value))) {
    await page.locator('#kit').selectOption(kit);
    await page.locator('#room').click(); // Replaces the previous download
    await page.waitForFunction(() => document.getElementById('kit-progress').textContent === '');
    await page.waitForTimeout(700); // For the analyser to only hear this kit
    assert.ok(await page.evaluate(() => window.peak()) > 0.01, kit);
    await page.locator('#error').waitFor({ state: 'hidden' });
  }
}));

test('has a drum for all the notes of the beats', async () => {
  const kits = (await readdir(`${site}/kits`)).filter((file) => file.endsWith('.sfz'));
  assert.equal(kits.length, 14);
  const keysOf = async (kit) => new Set([...(await read(`kits/${kit}`)).matchAll(/key=(\d+)/g)].map(([, key]) => Number(key)));
  const keysOfKits = await Promise.all(kits.map(keysOf));
  const notesOf = (value) => {
    if (typeof value !== 'object' || value === null)
      return [];

    const notes = (value.notes ?? []).map((note) => note.number ?? note[2]);
    return [...notes, ...Object.entries(value).flatMap(([key, child]) => (key === 'notes' ? [] : notesOf(child)))];
  };
  for (const { file } of JSON.parse(await read('beats/index.json'))) {
    const notes = notesOf(JSON.parse(await read(`beats/${file}`)));
    keysOfKits.forEach((keys, index) => {
      const missing = notes.filter((note) => !keys.has(note));
      assert.deepEqual([...new Set(missing)], [], `${file} with ${kits[index]}`);
    });
  }
});
