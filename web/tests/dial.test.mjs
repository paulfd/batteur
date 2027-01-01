// What the dial shows. tests/UiLogicT.cpp checks that the plugins show the same.

import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { test } from 'node:test';
import { DialModel } from '../site/dial-model.js';

const { cases } = JSON.parse(await readFile(new URL('../../tests/files/dial.json', import.meta.url), 'utf8'));

for (const { name, signature, loops, steps } of cases) {
  test(`dial: ${name}`, () => {
    const model = new DialModel();
    model.setBeat(signature, loops);
    for (const { time, tempo, feel, state, dots } of steps) {
      if (tempo)
        model.setTempo(tempo, time);
      if (feel)
        model.setFeel(feel, time);
      if (state)
        model.setState(state, time);
      if (!dots)
        continue;

      const shown = model.dots(time);
      assert.equal(shown.length, dots.length, `at ${time} s`);
      for (const [i, expected] of dots.entries()) {
        for (const [key, value] of Object.entries(expected))
          assert.ok(Math.abs(shown[i][key] - value) < 1e-3, `${key} of hit ${i} at ${time} s: ${shown[i][key]}, not ${value}`);
      }
    }
  });
}
