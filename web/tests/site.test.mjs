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
  navigator.permissions.query = async () => ({ state: 'granted' });
  window.midiInput = input;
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

async function open(run, options, prepare = async () => {}) {
  const context = await browser.newContext(options);
  try {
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
    await prepare(page);
    await page.goto(server.url);
    await status(page, 'Ready');
    await run(page);
    assert.deepEqual(problems, []);
  } finally {
    await context.close();
  }
}

const status = (page, text) => page.locator('#status', { hasText: text }).waitFor();
const count = (page, text) => page.locator('#count', { hasText: text }).waitFor();
const partIs = (page, text) => page.locator('#parts [aria-current]').getByText(text, { exact: true }).waitFor();
const setBpm = async (page, bpm) => {
  await page.locator('#bpm').fill(String(bpm));
  await page.locator('#bpm').press('Enter');
};
const faster = (page) => setBpm(page, 240);
// What the audio thread says that it played, in window.played
const recordHits = (page) => page.addInitScript(() => {
  window.played = [];
  window.AudioWorkletNode = class extends AudioWorkletNode {
    constructor(...args) {
      super(...args);
      this.port.addEventListener('message', ({ data }) => window.played.push(...(data.state?.hits ?? [])));
    }
  };
});
const openMidi = (page) => page.locator('#connect').click();

test('follows the gestures on the main switch', () => open(async (page) => {
  const main = page.locator('#main');
  await main.click();
  await status(page, 'Intro');
  await faster(page);
  await status(page, 'Playing');
  assert.ok(await page.evaluate(() => window.peak()) > 0.01);
  await partIs(page, 'Cross-stick');

  await main.click();
  await status(page, 'Fill');
  await count(page, '1 of 2');
  await page.locator('#press.recognized').waitFor();
  await status(page, 'Playing');

  await page.waitForTimeout(800); // Not to press twice
  await page.locator('#hold', { hasText: 'Pick part' }).waitFor();
  await main.hover();
  const held = () => main.evaluate((button) => parseFloat(getComputedStyle(button).getPropertyValue('--held')));
  await page.mouse.down();
  await page.waitForTimeout(100);
  assert.equal(await held(), 0); // It could still be a short press
  await page.waitForTimeout(400);
  assert.ok(await held() > 0);
  await page.waitForFunction(() => {
    const label = document.getElementById('main-label');
    const hint = document.getElementById('main-hint');
    const coming = document.querySelector('#parts .coming');
    return !label.hidden
      && label.textContent === 'Release for Hats'
      && hint.textContent === 'Keep holding for Ride'
      && coming?.textContent === 'Hats';
  });
  await page.waitForTimeout(80);
  await page.mouse.up();
  await status(page, 'Moving on');
  await page.locator('#hold.recognized').waitFor();
  await partIs(page, 'Hats');
  await status(page, 'Playing');

  // Tier 2 hold skips directly over Ride to Cross-stick
  await page.waitForTimeout(800);
  await main.hover();
  await page.mouse.down();
  await page.waitForFunction(() => {
    const label = document.getElementById('main-label');
    const coming = document.querySelector('#parts .coming.tier-even');
    return !label.hidden && label.textContent === 'Release for Cross-stick' && coming?.textContent === 'Cross-stick';
  });
  await page.waitForTimeout(80);
  await page.mouse.up();
  await status(page, 'Moving on');
  await partIs(page, 'Cross-stick');
  await status(page, 'Playing');

  // Holding all the way to the cancel tier stays on Cross-stick
  await page.waitForTimeout(800);
  await main.hover();
  await page.mouse.down();
  await page.waitForFunction(() => {
    const label = document.getElementById('main-label');
    const hint = document.getElementById('main-hint');
    return !label.hidden && label.textContent === 'Cancel' && hint.textContent === 'Release to stay on Cross-stick';
  });
  await page.waitForTimeout(80);
  await page.mouse.up();
  await status(page, 'Playing');
  await partIs(page, 'Cross-stick');

  await main.dblclick();
  await status(page, 'Ending');
  await page.locator('#twice.recognized').waitFor();
  await status(page, 'Ready');
}));

test('stops the sound at once, with the button and with Escape', () => open(async (page) => {
  const stops = [
    () => page.locator('#stop').click(),
    () => page.keyboard.press('Escape'),
  ];
  for (const stop of stops) {
    await page.locator('#main').click();
    await status(page, 'Intro');
    await page.waitForFunction(() => window.peak() > 0.01);
    // Escape closes the dialog first
    await page.getByRole('button', { name: 'About and credits' }).click();
    await page.keyboard.press('Escape');
    await page.locator('#about').waitFor({ state: 'hidden' });
    await page.waitForTimeout(100);
    await status(page, 'Intro');
    await stop();
    await status(page, 'Ready');
    await page.locator('#stop').waitFor({ state: 'hidden' });
    await page.waitForTimeout(900); // The length of the analyser
    assert.ok(await page.evaluate(() => window.peak()) < 0.0001);
  }
}));

test('plays a fill when the beat has no other part', () => open(async (page) => {
  await page.getByRole('button', { name: 'Rock Ballad' }).click();
  await page.locator('#main').click();
  await faster(page);
  await status(page, 'Playing');
  await page.locator('#hold').waitFor({ state: 'hidden' });
  await page.locator('#main').click({ delay: 900 });
  await status(page, 'Fill');
}, {}, async (page) => {
  await page.route('**/beats/index.json', async (route) => {
    const response = await route.fetch();
    const beats = await response.json();
    const target = beats.find(({ file }) => file === 'Rock Ballad.json');
    if (target)
      target.parts = [target.parts[0]];

    await route.fulfill({ response, json: beats });
  });
  await page.route('**/beats/Rock%20Ballad.json', async (route) => {
    const response = await route.fetch();
    const beat = await response.json();
    beat.parts = [beat.parts[0]];
    await route.fulfill({ response, json: beat });
  });
}));

test('changes the feel of the beat', () => open(async (page) => {
  const feel = () => page.evaluate(() => window.feels.at(-1));
  const reset = page.locator('#reset-feel');
  const drag = async (id, ratio) => {
    const { x, y, width, height } = await page.locator(`#${id}`).boundingBox();
    await page.mouse.move(x + width / 2, y + height / 2);
    await page.mouse.down();
    await page.mouse.move(x + width * ratio, y + height / 2, { steps: 5 });
    await page.mouse.up();
  };
  await reset.waitFor({ state: 'hidden' });
  await page.locator('#open-feel').waitFor({ state: 'hidden' }); // There is room for the sliders
  await drag('busyness', 1); // Before the audio starts
  await page.locator('.feel .active', { hasText: 'Busier' }).waitFor();
  await page.locator('#main').click();
  await status(page, 'Intro');
  assert.deepEqual(await feel(), [1, 0, -0.25], 'a bit loose by default');
  await drag('tightness', 0);
  assert.deepEqual(await feel(), [1, 0, -1]);
  await drag('tightness', 0.51); // The middle is easy to find
  assert.deepEqual(await feel(), [1, 0, -0.25]);
  await drag('tightness', 0.9);
  await page.locator('#tightness').dblclick({ position: { x: 20, y: 10 } });
  assert.deepEqual(await feel(), [1, 0, -0.25]);
  await page.locator('#intensity').focus();
  await page.keyboard.press('ArrowUp');
  assert.deepEqual(await feel(), [1, 0.01, -0.25]);
  assert.equal(await page.locator('#intensity').getAttribute('aria-valuetext'), 'Harder, 1%');
  await page.keyboard.press('0');
  assert.deepEqual(await feel(), [1, 0, -0.25]);
  const sent = await page.evaluate(() => window.feels.length);
  await reset.click();
  assert.deepEqual(await feel(), [0, 0, -0.25]);
  assert.equal(await page.evaluate(() => window.feels.length), sent + 1);
  await reset.waitFor({ state: 'hidden' });
}, {}, (page) => page.addInitScript(() => {
  window.feels = [];
  const { postMessage } = MessagePort.prototype;
  MessagePort.prototype.postMessage = function (message, ...rest) {
    if (message.method === 'setFeel')
      window.feels.push(message.args);

    return postMessage.call(this, message, ...rest);
  };
})));

test('opens the sliders on a small screen', () => open(async (page) => {
  const sliders = page.locator('#feel');
  const reset = page.locator('#reset-feel');
  await sliders.waitFor({ state: 'hidden' });
  const title = await page.locator('#beat-name').boundingBox();
  await page.getByRole('button', { name: 'Feel', exact: true }).click();
  await sliders.waitFor();
  assert.deepEqual(await page.locator('#beat-name').boundingBox(), title, 'the title stays in place');
  await reset.waitFor({ state: 'hidden' });
  await page.locator('#busyness').press('End');
  await page.getByRole('button', { name: 'Feel, changed' }).click();
  await sliders.waitFor({ state: 'hidden' });
  await reset.click(); // Without opening them again
  await page.getByRole('button', { name: 'Feel', exact: true }).waitFor();
}, { viewport: { width: 390, height: 844 } }));

test('keeps the performance controls in place on phones', async () => {
  for (const [width, height] of [[844, 390], [568, 320], [320, 568], [375, 667], [390, 844]]) {
    await open(async (page) => {
      const places = async () => {
        const boxes = {};
        for (const id of ['main', 'accent', 'stop', 'tap', 'open-feel'])
          boxes[id] = await page.locator(`#${id}`).boundingBox();
        return boxes;
      };
      const isSame = async (after) => assert.deepEqual(await places(), expected, `${after} at ${width} x ${height}`);
      await setBpm(page, 240);
      const expected = await places();
      await page.locator('#main').tap();
      await status(page, 'Playing');
      await isSame('once it plays');
      await page.locator('#open-feel').tap();
      await isSame('with the sliders');
      for (const id of ['busyness', 'intensity', 'tightness']) {
        const { width: length, height: thickness } = await page.locator(`#${id}`).boundingBox();
        assert.ok(length >= 200 && thickness >= 44, `${length} x ${thickness}`);
      }
      await page.locator('#busyness').press('End');
      await isSame('with "Reset"');
      await page.locator('#reset-feel').tap();
      await isSame('after a reset');
      await page.keyboard.down('Space');
      await page.locator('#parts .coming').waitFor();
      await page.locator('#main-label', { hasText: 'Release for' }).waitFor();
      await isSame('while picking a part');
      await page.keyboard.up('Space');
      await page.locator('#parts li:nth-child(2)[aria-current]').waitFor();
      await isSame('in the next part');
      await page.locator('#stop').tap();
      await status(page, 'Ready');
      await isSame('once stopped');
    }, { viewport: { width, height }, hasTouch: true, isMobile: true });
  }
});

test('explains the dial while a slider moves', () => open(async (page) => {
  const hint = page.locator('#dial-hint');
  const drag = async (id, ratio) => {
    const { x, y, width, height } = await page.locator(`#${id}`).boundingBox();
    await page.mouse.move(x + width / 2, y + height / 2);
    await page.mouse.down();
    await page.mouse.move(x + ratio * width, y + height / 2, { steps: 3 });
  };
  const isBack = async () => {
    await page.mouse.up();
    await hint.waitFor({ state: 'hidden' });
    assert.ok(await page.locator('#status').isVisible());
    await page.locator('#reset-feel').click();
  };
  for (const [id, ratio, text] of [
    ['busyness', 0.8, 'Hollow hits will be added'],
    ['busyness', 0.2, 'Faint hits will drop out'],
    ['tightness', 0.2, 'Arcs show timing variation'],
  ]) {
    await drag(id, ratio);
    assert.equal(await hint.textContent(), text);
    await page.locator('#status').waitFor({ state: 'hidden' });
    await isBack();
  }

  // With the keyboard, it stays for a while
  await page.locator('#busyness').press('ArrowRight');
  await hint.waitFor();
  await hint.waitFor({ state: 'hidden' });
  await page.locator('#reset-feel').click();

  // What the drummer is about to do comes first
  await page.locator('#main').click();
  await status(page, 'Playing');
  await drag('busyness', 0.8);
  await hint.waitFor();
  await page.keyboard.press('Space');
  await status(page, 'Fill');
  await hint.waitFor({ state: 'hidden' });
  await isBack();
}));

test('plays the hits that the sliders ask for', () => open(async (page) => {
  const { loops: [{ hits }] } = JSON.parse(await read('beats/index.json')).find(({ name }) => name === 'Motown Soul');
  // To a twelfth of a beat, as the same hit is a bit off from one bar to the other
  const name = ({ note, position }) => `${note} at ${Math.round(position * 12) % 48}/12`;
  // Where each hit of the first part is in the bar, up to some busyness
  const expected = (busyness) => [...new Set(hits
    .filter((hit) => hit[3] <= busyness && (hit[4] ?? Infinity) >= 240)
    .map(([position, note]) => name({ note, position: position % 4 })))].sort();
  // What the audio thread says that it played, on the closest of these places
  const played = async () => {
    await page.waitForTimeout(300); // The next hits have the new positions of the sliders
    await page.evaluate(() => { window.played = []; });
    await page.waitForTimeout(2500); // The loop lasts two bars, of a second each at 240 bpm
    const heard = await page.evaluate(() => window.played);
    const places = hits.map(([position, note]) => ({ note, position: position % 4 }));
    const distance = (a, b) => Math.min(Math.abs(a.position - b.position), 4 - Math.abs(a.position - b.position));
    const names = heard.map((hit) => {
      const [closest] = places.filter(({ note }) => note === hit.note).sort((a, b) => distance(a, hit) - distance(b, hit));
      assert.ok(closest && distance(closest, hit) < 0.06, `${name(hit)} is not in the beat`);
      return name(closest);
    });
    const mean = heard.reduce((sum, { velocity }) => sum + velocity, 0) / heard.length;
    return { names: [...new Set(names)].sort(), mean };
  };
  const slide = (id, key) => page.locator(`#${id}`).press(key);

  await page.getByRole('button', { name: 'Motown Soul' }).click();
  await page.locator('#beat-name', { hasText: 'Motown Soul' }).waitFor();
  await page.locator('#main').click();
  await faster(page);
  await status(page, 'Playing');
  const written = await played();
  assert.deepEqual(written.names, expected(0));
  await slide('busyness', 'Home');
  assert.deepEqual((await played()).names, expected(-1));
  await slide('busyness', 'End');
  assert.deepEqual((await played()).names, expected(1));
  await page.locator('#reset-feel').click();
  await slide('intensity', 'Home');
  const soft = await played();
  assert.deepEqual(soft.names, expected(0));
  assert.ok(soft.mean < 0.8 * written.mean);
  await slide('intensity', 'End');
  assert.ok((await played()).mean > 1.05 * written.mean);
}, {}, recordHits));

test('plays a softer accent when the beat is softer', () => open(async (page) => {
  const accent = async () => {
    await page.evaluate(() => { window.played = []; });
    await page.locator('#accent').click();
    await page.waitForFunction(() => window.played.length > 0);
    return page.evaluate(() => window.played[0].velocity);
  };
  const written = await accent();
  await page.locator('#intensity').press('Home');
  await page.waitForTimeout(200);
  assert.ok(await accent() < 0.7 * written);
}, {}, recordHits));

test('shows on the dial what the feel changes', () => open(async (page) => {
  // The pixels of the kicks, in red, or of the hats, in blue
  const area = (color, id, setting) => page.evaluate(async ([channel, name, value]) => {
    const input = document.getElementById(name);
    input.value = value;
    input.dispatchEvent(new Event('input'));
    await new Promise((resolve) => { requestAnimationFrame(() => requestAnimationFrame(resolve)); });
    const canvas = document.getElementById('dial');
    const { data } = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height);
    let count = 0;
    for (let i = 0; i < data.length; i += 4)
      count += data[i + channel] > data[i + 2 - channel] + 65; // Not the ones that leave
    return count;
  }, [color, id, setting]);
  const [RED, BLUE] = [0, 2];
  const compare = async (leaving) => {
    const [soft, written, hard] = [await area(RED, 'intensity', -1), await area(RED, 'intensity', 0), await area(RED, 'intensity', 1)];
    assert.ok(soft < 0.8 * written && hard > 1.1 * written, `${soft}, ${written}, ${hard}`);
    await area(RED, 'intensity', 0);
    const [simple, middle, busy] = [await area(BLUE, 'busyness', -1), await area(BLUE, 'busyness', 0), await area(BLUE, 'busyness', 1)];
    assert.ok(simple < leaving * middle && busy > 1.1 * middle, `${simple}, ${middle}, ${busy}`);
    await area(BLUE, 'busyness', 0);
  };
  await compare(0.9);

  // The hits that the busyness adds to the second bar show too
  const { loops: [{ hits }] } = JSON.parse(await read('beats/index.json')).find(({ name }) => name === 'Rock');
  const inSecondBar = Math.min(...hits.filter(([position, , , busyness]) => position >= 4 && busyness > 0).map((hit) => hit[3]));
  const drawingAt = async (value, id = 'busyness') => {
    await area(BLUE, id, value);
    return page.evaluate(() => document.getElementById('dial').toDataURL());
  };
  const before = Math.floor(inSecondBar * 100) / 100;
  assert.notEqual(await drawingAt(before), await drawingAt(before + 0.01));
  await area(BLUE, 'busyness', 0);

  // How far the hits can move in a loose beat
  const loose = await drawingAt(-1, 'tightness');
  assert.notEqual(await drawingAt(-0.5, 'tightness'), loose);
  assert.notEqual(await drawingAt(0, 'tightness'), loose);

  // Some of the added hits are too fast for a drummer at a higher tempo
  const slow = await area(BLUE, 'busyness', 1);
  await setBpm(page, 240);
  assert.ok(await area(BLUE, 'busyness', 1) < 0.9 * slow);
  await setBpm(page, 120);
  await area(BLUE, 'busyness', 0);

  await page.locator('#main').click();
  await status(page, 'Playing');
  await page.waitForTimeout(1500);
  // Right away, before the hand comes back. The hits that leave are among faint ones then.
  await compare(1.1);
}));

test('keeps the screen on while it plays', () => open(async (page) => {
  await page.evaluate(() => {
    window.locks = 0;
    Object.defineProperty(navigator, 'wakeLock', { value: {
      async request() {
        window.locks++;
        return Object.assign(new EventTarget(), { async release() { window.locks--; } });
      },
    } });
  });
  await page.locator('#main').click();
  await page.waitForFunction(() => window.locks === 1);
  await page.locator('#stop').click();
  await page.waitForFunction(() => window.locks === 0);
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

test('fits on a phone, with the beats and the sound in panels', () => open(async (page) => {
  const fits = () => page.evaluate(() => {
    const { scrollWidth, scrollHeight, clientWidth, clientHeight } = document.documentElement;
    return scrollWidth <= clientWidth && scrollHeight <= clientHeight;
  });
  for (const viewport of [{ width: 320, height: 568 }, { width: 844, height: 390 }, { width: 390, height: 844 }]) {
    await page.setViewportSize(viewport);
    assert.ok(await fits(), JSON.stringify(viewport));
    assert.ok((await page.locator('#dial').boundingBox()).width > 150);
    await page.locator('#open-feel').tap();
    assert.ok(await fits(), `${JSON.stringify(viewport)} with the feel`);
    await page.locator('#open-feel').tap();
  }
  await page.getByRole('button', { name: 'Beats' }).tap();
  await page.getByRole('button', { name: 'Bossa Nova' }).tap();
  await page.locator('#beat-name', { hasText: 'Bossa Nova' }).waitFor();
  await page.locator('#beats-panel').waitFor({ state: 'hidden' });
  await page.getByRole('button', { name: 'Sound' }).tap();
  await page.locator('#kit').selectOption('Tiny_Red_Zeppelin');
  await page.locator('#sound-panel').getByRole('button', { name: 'Close' }).tap();
  await page.locator('#main').tap();
  await status(page, 'Playing');
  const dialBox = await page.locator('#dial').boundingBox();
  const beatBox = await page.locator('#beat-name').boundingBox();
  const tempoBox = await page.locator('.tempo .value').boundingBox();
  const tapBox = await page.locator('#tap').boundingBox();
  const stopBox = await page.locator('#stop').boundingBox();
  assert.ok(beatBox.y >= dialBox.y + dialBox.height - 1, 'beat info below dial');
  assert.ok(tapBox.x >= tempoBox.x + tempoBox.width - 1, 'tap next to tempo');
  assert.ok(stopBox.x > tapBox.x + tapBox.width, 'stop flushed right');
  assert.ok(Math.abs(stopBox.y - tapBox.y) < 12, 'stop aligned with tempo row');
  assert.ok((await page.locator('#parts').boundingBox()).y > tapBox.y + tapBox.height, 'parts next to the main switch');
  assert.ok(await fits(), 'fits while playing with stop visible');
}, { hasTouch: true, isMobile: true, viewport: { width: 390, height: 844 } }));

test('resumes the audio at the next touch when the system stopped it', () => open(async (page) => {
  await page.locator('#main').tap();
  await status(page, 'Playing');
  await page.evaluate(() => window.analyser.context.suspend());
  await page.locator('#beat-name').tap();
  await page.waitForFunction(() => window.analyser.context.state === 'running');
}, { hasTouch: true, isMobile: true, viewport: { width: 390, height: 844 } }));

test('keeps the space bar for the main switch after a click elsewhere', () => open(async (page) => {
  await page.locator('#main').click();
  await status(page, 'Intro');
  await faster(page);
  await status(page, 'Playing');
  const clicks = [
    async () => {
      await page.getByRole('button', { name: 'Rock Ballad' }).click();
      await page.locator('#beat-name', { hasText: 'Rock Ballad' }).waitFor();
    },
    () => page.locator('#tap').click(),
    () => page.locator('#accent').click(),
    async () => {
      // The list opens outside of the page, so only the last click tells that it's the mouse
      await page.locator('#volume').click();
      await page.locator('#kit').focus();
      await page.locator('#kit').selectOption('Tiny_Red_Zeppelin');
    },
  ];
  for (const click of clicks) {
    await click();
    await status(page, 'Playing');
    await page.waitForTimeout(800); // Not to press twice
    await page.keyboard.press('Space');
    await status(page, 'Fill');
    await faster(page);
    await status(page, 'Playing');
  }

  // With the keyboard alone, the space bar still acts on the focused control
  await page.keyboard.press('Shift');
  await page.getByRole('button', { name: 'About and credits' }).focus();
  await page.keyboard.press('Space');
  await page.locator('#about').waitFor();
}));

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

test('waits for the beats when it is used before', () => {
  let sendBeats;
  const allowed = new Promise((resolve) => { sendBeats = resolve; });
  return open(async (page) => {
    await page.keyboard.press('t');
    await page.keyboard.press('t');
    await page.keyboard.press('Space');
    await page.locator('#accent').click();
    await page.waitForTimeout(500);
    sendBeats();
    await status(page, 'Intro');
    assert.equal(await page.locator('#bpm').inputValue(), '120');
  }, {}, (page) => page.route('**/beats/index.json', async (route) => {
    await allowed;
    await route.continue();
  }));
});

test('plays the beat that was chosen while the audio starts', () => open(async (page) => {
  await page.evaluate(() => {
    document.getElementById('main').dispatchEvent(new KeyboardEvent('keydown', { code: 'Space', bubbles: true }));
    document.getElementById('main').dispatchEvent(new KeyboardEvent('keyup', { code: 'Space', bubbles: true }));
  });
  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await status(page, 'Intro');
  await page.locator('#beat-name', { hasText: 'Jazz Waltz' }).waitFor();
  const loads = await page.evaluate(() => window.sent.filter(({ method }) => method === 'loadBeat'));
  assert.equal(loads.at(-1).args[0], 'Jazz Waltz.json');
}, {}, (page) => page.addInitScript(() => {
  // What the page sends to the engine
  window.sent = [];
  const { postMessage } = MessagePort.prototype;
  MessagePort.prototype.postMessage = function (message, ...rest) {
    window.sent.push({ method: message.method, args: message.method === 'loadBeat' ? message.args : [] });
    return postMessage.call(this, message, ...rest);
  };
})));

test('starts once when a pedal came before the first click', () => open(async (page) => {
  const pedal = () => page.evaluate(() => {
    window.sendMidi(0xb0, 64, 127);
    window.sendMidi(0xb0, 64, 0);
  });
  await page.locator('#connect', { hasText: 'Test pedal' }).waitFor();
  await pedal();
  await page.locator('#main-hint', { hasText: 'Click the page once' }).waitFor();
  await page.waitForTimeout(1000); // For all but the audio to be ready
  await page.locator('#main').click();
  await status(page, 'Intro');
  await page.waitForTimeout(500);
  await status(page, 'Intro');
  await faster(page);
  await status(page, 'Playing');
}, {}, (page) => page.addInitScript(() => {
  localStorage.setItem('batteur.midi.device', '');
  // The scripts of the tests count as clicks, so this stands for the rules of the browsers
  let clicked = false;
  addEventListener('pointerdown', () => { clicked = true; }, { capture: true });
  Object.defineProperty(navigator, 'userActivation', { value: { get hasBeenActive() { return clicked; } } });
  window.AudioContext = class extends AudioContext {
    constructor(options) {
      super(options);
      if (!clicked)
        super.suspend();
    }

    resume() {
      return clicked ? super.resume() : Promise.reject(new Error('Not from a click'));
    }
  };
})));

test('taps the tempo, with a key and with MIDI', () => open(async (page) => {
  // The times are given, since the test itself is not that regular
  const bpm = (times, send) => page.evaluate(([all, code]) => {
    for (const time of all) {
      for (const [type, data] of [['down', [0x90, 60, 100]], ['up', [0x80, 60, 0]]]) {
        const event = code ? new KeyboardEvent(`key${type}`, { code, bubbles: true }) : new Event('midimessage');
        Object.defineProperties(event, { timeStamp: { value: time }, data: { value: data } });
        code ? document.body.dispatchEvent(event) : window.midiInput.dispatchEvent(event);
      }
    }
    return document.getElementById('bpm').value;
  }, [times, send]);
  assert.equal(await bpm([1000], 'KeyT'), '120');
  assert.equal(await bpm([1600, 2210, 2800], 'KeyT'), '100');
  assert.equal(await bpm([9000], 'KeyT'), '100'); // Too late, so it starts again
  assert.equal(await bpm([9400], 'KeyT'), '150');
  assert.equal(await bpm([9410], 'KeyT'), '293');

  await openMidi(page);
  await page.getByRole('button', { name: 'Learn: Tap tempo' }).click();
  await bpm([20000]);
  assert.equal(await bpm([30000, 30750, 31500]), '80');
  await page.locator('#midi').getByRole('button', { name: 'Close' }).click();

  // Tap counts 1 and 4 of a 6/8 bar
  await page.getByRole('button', { name: 'Rock Ballad' }).click();
  await page.locator('#beat-name', { hasText: 'Rock Ballad' }).waitFor();
  assert.equal(await page.locator('#tap').getAttribute('title'), 'Tap every third count starting on 1');
  const dottedQuarter = 60000 / 70 * 1.5;
  assert.equal(await bpm([0, 1, 2, 3, 4, 5].map((beat) => 50000 + beat * dottedQuarter), 'KeyT'), '70');
  assert.equal(await bpm([62000, 66500]), '20');
  assert.equal(await bpm([71001, 73251]), '40');

  // A live change keeps the tempo, but the first quarter-note tap starts a new window.
  assert.equal(await bpm([80000, 80500], 'KeyT'), '180');
  await page.locator('#main').click();
  await status(page, 'Playing');
  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await page.locator('#beat-name', { hasText: 'Jazz Waltz' }).waitFor();
  assert.equal(await page.locator('#tap').getAttribute('title'), 'Tap once per number on the dial');
  assert.equal(await bpm([81000], 'KeyT'), '180');
  assert.equal(await bpm([81500], 'KeyT'), '120');

  // Slow Blues has four dotted-quarter pulses per 12/8 bar.
  await page.getByRole('button', { name: 'Slow Blues' }).click();
  await page.locator('#beat-name', { hasText: 'Slow Blues' }).waitFor();
  assert.equal(await bpm([82000, 83000, 84000, 85000]), '90');
}));

test('changes the beat on the next bar line', () => open(async (page) => {
  const name = page.locator('#beat-name');
  const next = page.locator('#beat-next');
  await setBpm(page, 60); // Bars of 4 seconds
  await page.locator('#main').click();
  await status(page, 'Intro');
  await page.waitForTimeout(300);
  await page.getByRole('button', { name: 'Punk' }).click();
  await next.getByText('Next: Punk').waitFor();
  await page.getByRole('button', { name: 'Jazz Waltz' }).click(); // Takes its place
  await next.getByText('Next: Jazz Waltz').waitFor();
  await page.locator('.beats .next', { hasText: 'Jazz Waltz' }).waitFor();
  await page.locator('.beats button[data-file="Rock.json"]').click(); // Stays with the current one
  await page.locator('#beat-next:empty').waitFor({ state: 'attached' });
  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await next.getByText('Next: Jazz Waltz').waitFor();
  assert.equal(await name.textContent(), 'Rock');

  await name.getByText('Jazz Waltz').waitFor();
  assert.equal(await next.textContent(), '');
  await page.waitForTimeout(200);
  await status(page, 'Playing'); // Without an intro

  // After a stop, it only gets ready
  await setBpm(page, 30);
  await page.getByRole('button', { name: 'Punk' }).click();
  await next.getByText('Next: Punk').waitFor();
  await page.locator('#stop').click();
  await name.getByText('Punk').waitFor();
  await status(page, 'Ready');
}));

test('remembers the choices, and opens the beat of the address', () => open(async (page) => {
  const current = page.locator('.beats [aria-pressed="true"]');
  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await page.locator('#kit').selectOption('Tiny_Buskman');
  await page.locator('#volume').fill('0.5');
  assert.match(page.url(), /\?beat=Jazz\+Waltz$/);

  await page.goto(server.url);
  await status(page, 'Ready');
  assert.match(await current.textContent(), /^Jazz Waltz/);
  assert.equal(await page.locator('#kit').inputValue(), 'Tiny_Buskman');
  assert.equal(await page.locator('#volume').inputValue(), '0.5');

  await page.goto(`${server.url}/?beat=Bossa+Nova`);
  await status(page, 'Ready');
  assert.match(await current.textContent(), /^Bossa Nova/);
}));

test('plays an inline beat and keeps it available when switching beats', () => open(async (page) => {
  const name = 'Été + drums & bass #1';
  const rock = JSON.parse(await read('beats/Rock.json'));
  const description = { name, parts: [rock.parts[0]], break: rock.parts[0].fills[0] };
  const query = new URLSearchParams({ beat: JSON.stringify(description) });
  await page.goto(`${server.url}/?${query}`);
  await status(page, 'Ready');
  const current = page.locator('#beat-name');
  assert.equal(await current.textContent(), name);
  assert.equal(await page.locator('#bpm').inputValue(), '120');
  assert.deepEqual(await page.locator('#parts li').allTextContents(), ['Cross-stick']);
  assert.ok(await page.locator('#break').isVisible());
  assert.equal(await page.evaluate(() => JSON.parse(localStorage['batteur.settings']).beat), 'Rock.json');
  await page.locator('#main').click();
  await status(page, 'Playing');
  await page.waitForFunction(() => window.peak() > 0.01);
  await page.locator('#stop').click();
  await status(page, 'Ready');

  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await current.getByText('Jazz Waltz').waitFor();
  assert.match(page.url(), /\?beat=Jazz\+Waltz$/);
  await page.getByRole('button', { name }).click();
  await current.getByText(name).waitFor();
  assert.equal(new URL(page.url()).searchParams.get('beat'), query.get('beat'));
}));

test('shows the changes of a shared beat on the dial, as for the bundled ones', async () => {
  const text = await read('beats/Rock.json');
  await open(async (page) => {
    const { shared, bundled } = await page.evaluate(async (description) => {
      const { Engine } = await import('./engine.js');
      const index = await (await fetch('beats/index.json')).json();
      return {
        shared: await new Engine({ onstate() {}, onfail() {} }).describeLoops(description),
        bundled: index.find(({ file }) => file === 'Rock.json').loops,
      };
    }, text);
    assert.ok(bundled[0].hits.length > 8);
    assert.deepEqual(shared, bundled);

    await page.goto(`${server.url}/?${new URLSearchParams({ beat: text })}`);
    await status(page, 'Ready');
    await page.waitForTimeout(300);
    const drawing = () => page.locator('#dial').evaluate((canvas) => canvas.toDataURL());
    const before = await drawing();
    await page.locator('#busyness').press('End');
    await page.waitForTimeout(300);
    assert.notEqual(await drawing(), before);
  });
});

test('copies the current beat and tempo into a playable link', () => open(async (page) => {
  await page.evaluate(() => {
    navigator.clipboard.writeText = async (text) => { window.copied = text; };
  });
  await setBpm(page, 153);
  await page.getByRole('button', { name: 'Copy beat link' }).click();
  await page.waitForFunction(() => window.copied);
  const link = await page.evaluate(() => window.copied);
  assert.match(link, /\?beat=gz\.[A-Za-z0-9_-]+$/);
  await page.goto(link);
  await status(page, 'Ready');
  assert.equal(await page.locator('#beat-name').textContent(), 'Rock');
  assert.equal(await page.locator('#bpm').inputValue(), '153');
  assert.equal(await page.locator('.beats [aria-pressed=true]').count(), 1);
  await page.locator('#main').click();
  await status(page, 'Intro');
  await page.waitForFunction(() => window.peak() > 0.01);
}));

test('disables the copy link while another beat waits for the bar line', () => open(async (page) => {
  const copy = page.locator('#copy-beat');
  const name = page.locator('#beat-name');
  await setBpm(page, 60); // Bars of 4 seconds
  await page.locator('#main').click();
  await status(page, 'Intro');
  assert.ok(await copy.isEnabled());

  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await page.locator('#beat-next').getByText('Next: Jazz Waltz').waitFor();
  assert.ok(await copy.isDisabled()); // The link would describe the beat still playing

  await name.getByText('Jazz Waltz').waitFor(); // The switch lands on the bar line
  assert.ok(await copy.isEnabled());
}));

test('recovers from a broken beat link with the last bundled beat', () => open(async (page) => {
  await page.getByRole('button', { name: 'Jazz Waltz' }).click();
  await page.locator('#beat-name', { hasText: 'Jazz Waltz' }).waitFor();
  await page.goto(`${server.url}/?beat=%7Bbad`);
  await status(page, 'Ready');
  await page.locator('#error', { hasText: 'shared beat' }).waitFor();
  assert.match(page.url(), /\?beat=Jazz\+Waltz$/);
  await page.locator('#main').click();
  await status(page, 'Playing');
}));

test('stays at a sensible size on a large screen', () => open(async (page) => {
  const { x, y, width, height } = await page.locator('body').boundingBox();
  assert.ok(width <= 1200 && height <= 800, `${width} x ${height}`);
  assert.ok(Math.abs(x - (2560 - width) / 2) <= 1 && Math.abs(y - (1300 - height) / 2) <= 1);
}, { viewport: { width: 2560, height: 1300 } }));

test('has room for all the tempos', () => open(async (page) => {
  for (const width of [1280, 390, 320]) {
    await page.setViewportSize({ width, height: 800 });
    for (const tempo of [120, 78]) {
      await setBpm(page, tempo);
      const centerOffset = await page.evaluate(() => {
        const pill = document.querySelector('.tempo .value').getBoundingClientRect();
        const note = document.querySelector('.quarter').getBoundingClientRect();
        const input = document.getElementById('bpm');
        const range = input.getBoundingClientRect();
        const contentLeft = note.left;
        const contentRight = range.right - parseFloat(getComputedStyle(input.parentElement, '::after').paddingRight);
        return Math.abs((contentLeft + contentRight) / 2 - (pill.left + pill.width / 2));
      });
      assert.ok(centerOffset <= 2, `tempo ${tempo} off-center by ${centerOffset.toFixed(2)}px at ${width}`);
    }
    await setBpm(page, 120);
    const room = await page.locator('#bpm').evaluate((input) => {
      const { fontFamily, fontSize, fontWeight, fontVariantNumeric } = getComputedStyle(input);
      const text = document.createElement('span');
      Object.assign(text.style, { position: 'absolute', fontFamily, fontSize, fontWeight, fontVariantNumeric });
      document.body.append(text);
      const widths = Array.from({ length: 281 }, (_, index) => {
        text.textContent = 20 + index;
        return text.getBoundingClientRect().width;
      });
      text.remove();
      return input.clientWidth - Math.max(...widths);
    });
    assert.ok(room >= 8, `${room} pixels left at ${width}`);
  }
}));

test('sets the tempo with the buttons and the keyboard', () => open(async (page) => {
  const bpm = page.locator('#bpm');
  await page.getByRole('button', { name: 'Faster' }).click();
  assert.equal(await bpm.inputValue(), '121');
  await page.getByRole('button', { name: 'Slower' }).dblclick();
  assert.equal(await bpm.inputValue(), '119');
  await bpm.click();
  await page.keyboard.type('97');
  await page.keyboard.press('Enter');
  assert.equal(await bpm.inputValue(), '97');
  await bpm.fill('1000');
  await bpm.press('Enter');
  assert.equal(await bpm.inputValue(), '300');
}));

test('scrubs the tempo with a touch slide, coarse horizontally and fine vertically', () => open(async (page) => {
  const bpm = () => page.locator('#bpm').inputValue().then(Number);
  const scrub = (dx, dy) => page.evaluate(([mx, my]) => {
    const el = document.querySelector('.bpm-readout');
    const r = el.getBoundingClientRect();
    const x0 = r.left + r.width / 2;
    const y0 = r.top + r.height / 2;
    const fire = (type, clientX, clientY) => el.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerId: 1, pointerType: 'touch', isPrimary: true, clientX, clientY,
    }));
    fire('pointerdown', x0, y0);
    if (mx || my) {
      fire('pointermove', x0 + mx / 2, y0 + my / 2);
      fire('pointermove', x0 + mx, y0 + my);
    }
    fire('pointerup', x0 + mx, y0 + my);
  }, [dx, dy]);

  const start = await bpm();
  await scrub(80, 0); // Right -> up (coarse)
  const afterRight = await bpm();
  assert.ok(afterRight > start + 25, `expected coarse increase, got ${start} -> ${afterRight}`);

  await scrub(-80, 0); // Left -> down (coarse)
  const afterLeft = await bpm();
  assert.equal(afterLeft, start);

  await scrub(0, -80); // Up -> up (fine)
  const afterUp = await bpm();
  assert.ok(afterUp > start && afterUp - start < afterRight - start,
    `expected fine increase smaller than coarse, got +${afterUp - start} vs +${afterRight - start}`);

  await scrub(0, 80); // Down -> down (fine)
  assert.equal(await bpm(), start);

  // Quick tap without sliding focuses the BPM input
  await scrub(0, 0);
  assert.equal(await page.evaluate(() => document.activeElement?.id), 'bpm');
}, { hasTouch: true, isMobile: true, viewport: { width: 390, height: 844 } }));

test('scrubs the tempo with a mouse drag and shades the whole tempo box', () => open(async (page) => {
  const pill = page.locator('.tempo .value');
  const readout = page.locator('.bpm-readout');
  const box = await readout.boundingBox();
  const start = Number(await page.locator('#bpm').inputValue());
  await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
  await page.mouse.down();
  await page.mouse.move(box.x + box.width / 2 + 80, box.y + box.height / 2, { steps: 4 });
  const dragStyles = await page.evaluate(() => {
    const value = document.querySelector('.tempo .value');
    const readoutEl = document.querySelector('.bpm-readout');
    return {
      scrubbing: value.classList.contains('scrubbing'),
      pillBg: getComputedStyle(value).backgroundColor,
      readoutBg: getComputedStyle(readoutEl).backgroundColor,
    };
  });
  assert.equal(dragStyles.scrubbing, true);
  assert.equal(dragStyles.pillBg, 'rgb(35, 65, 92)');
  assert.equal(dragStyles.readoutBg, 'rgba(0, 0, 0, 0)');
  await page.mouse.up();
  assert.equal(await pill.evaluate((el) => el.classList.contains('scrubbing')), false);
  const after = Number(await page.locator('#bpm').inputValue());
  assert.ok(after > start + 25, `expected mouse drag to raise tempo, got ${start} -> ${after}`);
}));

test('keeps the tempo of the visitor for the other beats while it plays', () => open(async (page) => {
  const bpm = () => page.locator('#bpm').inputValue();
  const choose = async (name) => {
    await page.getByRole('button', { name }).click();
    await page.locator('#beat-name', { hasText: name }).waitFor();
  };
  const reset = page.locator('#reset-tempo');
  await page.locator('#main').click();
  await status(page, 'Intro');
  await setBpm(page, 200);
  await choose('Reggae');
  assert.equal(await bpm(), '200');
  await reset.click();
  assert.equal(await bpm(), '78');
  await reset.waitFor({ state: 'hidden' });

  // A beat that is chosen while stopped has its own tempo
  await setBpm(page, 200);
  await page.locator('#stop').click();
  await status(page, 'Ready');
  assert.equal(await bpm(), '200');
  await choose('Motown Soul');
  assert.equal(await bpm(), '116');
  await reset.waitFor({ state: 'hidden' });
}));

test('loads all the beats', () => open(async (page) => {
  await page.locator('#accent').click();
  const buttons = page.locator('.beats button');
  const beats = JSON.parse(await read('beats/index.json'));
  assert.equal(await buttons.count(), beats.length);
  for (const { file, name } of beats) {
    await page.locator(`.beats button[data-file="${file}"]`).click();
    await page.locator('#beat-name').getByText(name.replace(/(\d)-(\d)$/, '$1/$2'), { exact: true }).waitFor();
  }
}));

test('learns the MIDI messages, and remembers them', () => open(async (page) => {
  const send = (...data) => page.evaluate((bytes) => window.sendMidi(...bytes), data);
  await openMidi(page);
  await page.locator('#device', { hasText: 'Test pedal' }).waitFor();
  assert.equal(await page.locator('#connect').textContent(), 'MIDI: Test pedal');

  // The sustain pedal is the default
  await send(0xb0, 64, 127);
  await send(0xb0, 64, 0);
  await status(page, 'Intro');

  await page.getByRole('button', { name: 'Learn: Main switch' }).click();
  await send(0x99, 36, 100);
  await send(0x89, 36, 0);
  await page.locator('#mappings', { hasText: 'Note C2, channel 10' }).waitFor();
  await page.locator('#midi').getByRole('button', { name: 'Close' }).click();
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
  await openMidi(page);
  await page.getByRole('button', { name: 'Learn: Accent switch' }).click();
  await send(0x99, 36, 100);
  assert.match(await page.locator('#mappings tr').first().textContent(), /Not set/);

  await page.reload();
  assert.match(await page.locator('#mappings tr').nth(1).textContent(), /Note C2, channel 10/);
  // The permission is still there, so it connects by itself
  await page.locator('#connect', { hasText: 'Test pedal' }).waitFor();
}));

test('moves the sliders with MIDI, over the chosen range', () => open(async (page) => {
  const send = (...data) => page.evaluate((bytes) => window.sendMidi(...bytes), data);
  const slider = (id) => page.locator(`#${id}`).evaluate((input) => input.valueAsNumber);
  await openMidi(page);
  const row = page.locator('#mappings tr', { hasText: 'Softer to harder' });
  assert.equal(await row.locator('select').count(), 0);

  await page.getByRole('button', { name: 'Learn: Softer to harder' }).click();
  await send(0x90, 60, 100); // Only a controller can move it
  await send(0xb0, 123, 0); // All notes off
  await row.getByText('Move your pedal').waitFor();
  await send(0xb2, 11, 0); // Any value will do
  await row.getByText('CC 11, channel 3').waitFor();
  assert.equal(await slider('intensity'), -1);

  await row.getByLabel('from').selectOption('-20');
  await row.getByLabel(', to').selectOption('60');
  for (const [value, expected] of [[0, -0.2], [127, 0.6], [64, 0.2], [32, 0]]) {
    await send(0xb2, 11, value);
    assert.equal(await slider('intensity'), expected);
  }
  await send(0xb0, 11, 127); // Another channel
  assert.equal(await slider('intensity'), 0);

  // The ends can be the other way around
  await page.getByRole('button', { name: 'Learn: Simpler to busier' }).click();
  await send(0xb0, 1, 10);
  const busier = page.locator('#mappings tr', { hasText: 'Simpler to busier' });
  await busier.getByLabel('from').selectOption('100');
  await busier.getByLabel(', to').selectOption('0');
  await page.locator('#midi').getByRole('button', { name: 'Close' }).click();
  await send(0xb0, 1, 0);
  assert.equal(await slider('busyness'), 1);
  await page.locator('#dial-hint', { hasText: 'Hollow hits will be added' }).waitFor();
  await page.waitForFunction(() => document.getElementById('dial-hint').textContent === '');
  await send(0xb0, 1, 127);
  assert.equal(await slider('busyness'), 0);

  // A switch that learns the controller takes it from the slider
  await openMidi(page);
  await page.getByRole('button', { name: 'Learn: Accent switch' }).click();
  await send(0xb0, 1, 127);
  await busier.getByText('Not set').waitFor();

  await page.reload();
  await page.locator('#connect', { hasText: 'Test pedal' }).waitFor();
  await send(0xb2, 11, 127);
  assert.equal(await slider('intensity'), 0.6);
}));

test('plays all the kits', () => open(async (page) => {
  await page.locator('#main').click();
  await status(page, 'Intro');
  for (const kit of await page.locator('#kit option').evaluateAll((options) => options.map(({ value }) => value))) {
    await page.locator('#kit').selectOption('Tiny_Black_Pearl');
    await page.locator('#kit').selectOption(kit); // Replaces the previous download
    await page.waitForFunction(() => document.getElementById('kit-progress').textContent === '');
    await page.waitForTimeout(700); // For the analyser to only hear this kit
    assert.ok(await page.evaluate(() => window.peak()) > 0.01, kit);
    await page.locator('#error').waitFor({ state: 'hidden' });
  }
}));

test('has a drum for all the notes of the beats', async () => {
  const kits = (await readdir(`${site}/kits`)).filter((file) => file.endsWith('.sfz'));
  assert.equal(kits.length, 4);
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

test('shows and triggers the break button only when the beat has a break', () => open(async (page) => {
  await page.locator('#break').waitFor({ state: 'hidden' });
  await page.getByRole('button', { name: 'Rock Ballad' }).click();
  await page.locator('#beat-name', { hasText: 'Rock Ballad' }).waitFor();
  await page.locator('#break').waitFor({ state: 'visible' });

  await page.locator('#main').click();
  await status(page, 'Intro');
  await page.locator('#break').click();
  await page.keyboard.press('b');
  const breaks = await page.evaluate(() => window.sent.filter(({ method }) => method === 'playBreak').length);
  assert.ok(breaks >= 2, `Expected at least 2 playBreak messages, got ${breaks}`);
}, {}, async (page) => {
  await page.addInitScript(() => {
    window.sent = [];
    const { postMessage } = MessagePort.prototype;
    MessagePort.prototype.postMessage = function (message, ...rest) {
      window.sent.push({ method: message.method });
      return postMessage.call(this, message, ...rest);
    };
  });
  await page.route('**/beats/index.json', async (route) => {
    const response = await route.fetch();
    const beats = await response.json();
    const target = beats.find(({ file }) => file === 'Rock Ballad.json');
    if (target)
      target.hasBreak = true;

    await route.fulfill({ response, json: beats });
  });
  await page.route('**/beats/Rock%20Ballad.json', async (route) => {
    const response = await route.fetch();
    const beat = await response.json();
    beat.break = beat.parts[0].fills[0];
    await route.fulfill({ response, json: beat });
  });
}));

test('links to the drum kits on GitHub', () => open(async (page) => {
  const kitsUrl = 'https://github.com/paulfd/batteur/tree/master/web/site/kits';
  const soundLink = page.locator('#sound-panel a.kit-download');
  await soundLink.waitFor({ state: 'visible' });
  assert.equal(await soundLink.getAttribute('href'), kitsUrl);
  assert.equal(await soundLink.textContent(), 'Download kits on GitHub');

  await page.getByRole('button', { name: 'About and credits' }).click();
  await page.locator('#about').waitFor({ state: 'visible' });
  const aboutLink = page.locator('#about').getByRole('link', { name: 'Download kits on GitHub' });
  await aboutLink.waitFor({ state: 'visible' });
  assert.equal(await aboutLink.getAttribute('href'), kitsUrl);
}));
