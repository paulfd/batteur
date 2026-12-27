// Copies the beats next to the page, with an index of what the page shows of them.
// Usage: node list-beats.mjs <beats folder> <output folder>

import { mkdir, readFile, readdir, writeFile } from 'node:fs/promises';
import { join } from 'node:path';

const [source, destination] = process.argv.slice(2);
const files = (await readdir(source)).filter((file) => file.endsWith('.json')).sort();

await mkdir(destination, { recursive: true });
const beats = await Promise.all(files.map(async (file) => {
  const text = await readFile(join(source, file), 'utf8');
  const beat = JSON.parse(text);
  // Without the indentation, the beats are several times smaller
  await writeFile(join(destination, file), JSON.stringify(beat));
  return {
    file,
    name: beat.name,
    group: beat.group,
    bpm: beat.bpm,
    signature: beat.signature ?? [4, 4],
    author: beat.author,
    license: beat.license,
    source: beat.source,
    hasBreak: Boolean(beat.break),
    parts: beat.parts.map(({ name, fills = [] }) => ({ name, fills: fills.length })),
  };
}));
await writeFile(join(destination, 'index.json'), JSON.stringify(beats));
