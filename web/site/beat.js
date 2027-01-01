// The same entry for a beat in the index and one sent in the address.
export function beatEntry(file, beat) {
  return {
    file,
    name: beat.name,
    group: beat.group,
    bpm: beat.bpm ?? 120,
    signature: beat.quarters_per_bar !== undefined ? [beat.quarters_per_bar, 4]
      : beat.signature ?? [4, 4],
    author: beat.author,
    license: beat.license,
    source: beat.source,
    hasBreak: Boolean(beat.break),
    parts: beat.parts.map(({ name, fills = [] }, index) => ({ name: name || `Part ${index + 1}`, fills: fills.length })),
  };
}

// Keep the JSON passed to the audio worklet small, even for compressed links.
const MAX_BYTES = 64 * 1024;
const GZ_PREFIX = 'gz.';

export async function beatQuery(text, bpm) {
  const json = JSON.stringify({ ...JSON.parse(text), bpm });
  const blob = new Blob([json]);
  if (blob.size > MAX_BYTES)
    throw new Error('Beat too large');

  if (!globalThis.CompressionStream)
    return json;

  const stream = blob.stream().pipeThrough(new CompressionStream('gzip'));
  const bytes = new Uint8Array(await new Response(stream).arrayBuffer());
  if (GZ_PREFIX.length + Math.ceil(bytes.length * 4 / 3) > MAX_BYTES)
    throw new Error('Beat too large');

  const base64 = btoa(String.fromCharCode(...bytes));
  return GZ_PREFIX + base64.replaceAll('+', '-').replaceAll('/', '_').replace(/=+$/, '');
}

async function unpack(query) {
  const base64 = query.slice(GZ_PREFIX.length).replaceAll('-', '+').replaceAll('_', '/');
  const bytes = Uint8Array.from(atob(base64), (char) => char.charCodeAt(0));
  const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('gzip'));
  const reader = stream.getReader();
  // Read chunk by chunk into a buffer capped at MAX_BYTES, so a zip bomb cannot force a larger allocation
  const output = new Uint8Array(MAX_BYTES);
  let length = 0;
  while (true) {
    const { done, value } = await reader.read();
    if (done)
      return new TextDecoder('utf-8', { fatal: true }).decode(output.subarray(0, length));

    if (length + value.length > MAX_BYTES) {
      await reader.cancel();
      throw new Error('Beat too large');
    }
    output.set(value, length);
    length += value.length;
  }
}

export function noteValues(note) {
  return Array.isArray(note) ? note : [note.time, note.duration, note.number, note.velocity];
}

function validNote(note) {
  if (!note || (Array.isArray(note) && note.length !== 4))
    return false;

  const [time, duration, number, velocity] = noteValues(note);
  return Number.isFinite(time) && time >= 0 && Number.isFinite(duration) && duration >= 0
    && Number.isInteger(number) && number >= 0 && number <= 127
    && Number.isFinite(velocity) && velocity >= 0 && velocity <= 1;
}

// The native reader skips malformed parts. Reject them here so the controls
// and the player always agree on the part and fill numbers.
function validSequence(sequence) {
  return sequence && typeof sequence === 'object' && !('filename' in sequence)
    && (sequence.bars === undefined || (Number.isInteger(sequence.bars) && sequence.bars > 0 && sequence.bars <= 0xffffffff))
    && Array.isArray(sequence.notes) && sequence.notes.length > 0 && sequence.notes.every(validNote);
}

function validPart(part) {
  return part && (part.name === undefined || typeof part.name === 'string') && validSequence(part.sequence)
    && (part.fills === undefined || (Array.isArray(part.fills) && part.fills.every(validSequence)))
    && (part.transition === undefined || validSequence(part.transition));
}

export async function sharedBeat(query) {
  const link = query?.trimStart();
  if (!link?.startsWith(GZ_PREFIX) && !link?.startsWith('{'))
    return null; // A bundled beat, by name

  if (link.length > MAX_BYTES)
    throw new Error('Beat too large');

  const beat = JSON.parse(link.startsWith(GZ_PREFIX) ? await unpack(link) : link);
  if (typeof beat.name !== 'string' || !beat.name.trim()
      || !Array.isArray(beat.parts) || !beat.parts.length || !beat.parts.every(validPart)
      || ![beat.intro, beat.break, beat.ending].every((seq) => seq === undefined || validSequence(seq)))
    throw new Error('Invalid beat');

  const entry = beatEntry('shared', beat); // Bundled files always end in .json
  const { bpm, signature } = entry;
  if (!Number.isFinite(bpm) || bpm < 20 || bpm > 300
      || !Array.isArray(signature) || signature.length !== 2
      || !signature.every((n) => Number.isInteger(n) && n > 0 && n <= 64))
    throw new Error('Invalid tempo or signature');

  const text = JSON.stringify(beat);
  if (new Blob([text]).size > MAX_BYTES)
    throw new Error('Beat too large');

  // The original query, so the address round-trips unchanged
  return { ...entry, group: 'Shared beat', text, query };
}
