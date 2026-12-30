// Copies the beats next to the page, with an index of what the page shows of them, and
// the hits of their loops for the dial.
// Usage: node list-beats.mjs <beats folder> <folder of the page, with batteur.wasm>

import { mkdir, readFile, readdir, writeFile } from 'node:fs/promises';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const [source, site] = process.argv.slice(2);
const destination = join(site, 'beats');
const loops = join(site, 'loops');
const files = (await readdir(source)).filter((file) => file.endsWith('.json')).sort();

const { default: createBatteur } = await import(pathToFileURL(resolve(site, 'batteur.js')));
const wasm = new WebAssembly.Module(await readFile(join(site, 'batteur.wasm')));
const batteur = await createBatteur({
  instantiateWasm: (imports, done) => {
    done(new WebAssembly.Instance(wasm, imports), wasm);
    return {};
  },
});

await mkdir(destination, { recursive: true });
await mkdir(loops, { recursive: true });
const beats = await Promise.all(files.map(async (file) => {
  const text = await readFile(join(source, file), 'utf8');
  const beat = JSON.parse(text);
  // Without the indentation, the beats are several times smaller
  await writeFile(join(destination, file), JSON.stringify(beat));
  await writeFile(join(loops, file), batteur.ccall('engine_describe_loops', 'string', ['string', 'string'], [file, text]));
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
