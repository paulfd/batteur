import assert from 'node:assert/strict';
import { readFile, readdir } from 'node:fs/promises';
import { test } from 'node:test';
import { gzipSync } from 'node:zlib';
import { beatQuery, sharedBeat } from '../site/beat.js';

const beats = new URL('../../beats/', import.meta.url);

test('all bundled descriptions round-trip, including attribution', async () => {
  for (const file of await readdir(beats)) {
    if (!file.endsWith('.json'))
      continue;

    const text = await readFile(new URL(file, beats), 'utf8');
    const query = await beatQuery(text, 135);
    const shared = await sharedBeat(query);
    assert.deepEqual(JSON.parse(shared.text), { ...JSON.parse(text), bpm: 135 }, file);
  }
});

test('accepts object notes and supplies the defaults of the player', async () => {
  const note = { time: 0, duration: 0.125, number: 36, velocity: 0.8 };
  const shared = await sharedBeat(JSON.stringify({ name: 'Test', parts: [{ sequence: { notes: [note] } }] }));
  assert.deepEqual(shared.signature, [4, 4]);
  assert.equal(shared.bpm, 120);
  assert.deepEqual(shared.parts, [{ name: 'Part 1', fills: 0 }]);
});

test('rejects broken, file-backed and oversized descriptions', async () => {
  const beat = JSON.parse(await readFile(new URL('Rock.json', beats), 'utf8'));
  for (const changes of [
    { name: 12 }, { signature: [4, 0] }, { bpm: -1 }, { parts: [] },
    { parts: [...beat.parts, { sequence: { notes: [] } }] },
    { break: { filename: 'drums.mid' } },
    { intro: { notes: [[0, 0, 128, 1]] } },
  ])
    await assert.rejects(sharedBeat(JSON.stringify({ ...beat, ...changes })));

  await assert.rejects(sharedBeat('gz.bad'));
  const large = JSON.stringify({ ...beat, comment: 'x'.repeat(65536) });
  await assert.rejects(sharedBeat(large), /too large/);
  await assert.rejects(sharedBeat('gz.' + gzipSync(large).toString('base64url')), /too large/);
});
