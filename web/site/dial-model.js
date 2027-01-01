// What the dial shows, apart from the drawing in dial.js. This is the same as
// plugins/ui/DialModel.h: tests/files/dial.json tells what both have to show.

const SAME_PLACE = 0.12; // In beats
const FLASH_DURATION = 0.18; // In seconds
const LEAVING_OPACITY = 0.12;

// The velocity of a hit of the loops, as VariedNote::variation() in src/VariedBeat.cpp, but
// without what changes from one time to the next in a loose beat
function velocityWith({ intensity, tightness }, { velocity, tightVelocity, accent }) {
  const even = Math.min(1, velocity + Math.max(0, tightness) * (tightVelocity - velocity));
  const played = intensity > 0
    ? even ** (1 - intensity * (0.04 + 0.6 * accent ** 1.5))
    : even * (1 + intensity * (0.25 + 0.2 * accent));
  return Math.max(played, Math.min(velocity, 0.01));
}

/** All the times are in seconds, and the positions in beats within the bar */
export class DialModel {
  constructor() {
    this.beats = 4;
    this.unit = 4;
    this.loops = [];
    this.part = 0;
    this.feel = { busyness: 0, intensity: 0, tightness: 0 };
    this.tempo = 120;
    this.marks = []; // The hits of the last bar
    this.changeTime = -Infinity; // Of which hits play
    this.position = 0;
    this.sequencePosition = 0;
    this.time = 0; // Of these positions
    this.playing = false;
    this.looping = false;
  }

  /**
   * @param {[number, number]} signature
   * @param {{ bars: number, hits: number[][] }[]} loops the one of each part, as
   *   engine_describe_loops() lists them
   */
  setBeat([beats, unit], loops) {
    if (beats !== this.beats)
      this.marks = []; // They would move

    this.beats = beats;
    this.unit = unit;
    this.part = 0;
    this.loops = loops.map(({ bars, hits }) => ({
      bars,
      hits: hits.map(([position, note, velocity, busyness, fastestTempo, accent, tightVelocity, looseShift]) => ({
        position: position % beats,
        bar: Math.floor(position / beats),
        note,
        velocity,
        busyness,
        fastestTempo: fastestTempo ?? Infinity,
        accent,
        tightVelocity,
        looseShift,
      })),
    }));
  }

  /** @param {{ busyness: number, intensity: number, tightness: number }} feel from -1 to 1 */
  setFeel(feel, now) {
    if (feel.busyness !== this.feel.busyness)
      this.changeTime = now;

    this.feel = feel;
  }

  setTempo(bpm, now) {
    if (bpm !== this.tempo)
      this.changeTime = now;

    this.tempo = bpm;
  }

  /** @param {{ note: number, velocity: number, position: number }[]} state.hits since the last state */
  setState({ position, sequencePosition, part, hits, playing, looping }, now) {
    this.position = position;
    this.sequencePosition = sequencePosition;
    this.time = now;
    this.part = part;
    this.playing = playing;
    this.looping = looping;
    for (const { note, velocity, position: place } of hits)
      this.marks.push({ note, velocity, position: place, time: now, feel: this.feel, origin: this.originOf({ note, velocity, position: place }) });
  }

  get barDuration() {
    return this.beats * (4 / this.unit) * 60 / this.tempo;
  }

  elapsedBeats(now) {
    return (now - this.time) / this.barDuration * this.beats;
  }

  /** Where the hand is, which can be past the end of the bar */
  handAt(now) {
    return this.position + this.elapsedBeats(now);
  }

  /** The marks last until the hand comes back */
  prune(now) {
    this.marks = this.marks.filter(({ time }) => now - time < this.barDuration);
  }

  /**
   * The hits to draw. A hollow one is about to come, or is added to the beat while it is
   * stopped. Between `reachStart` and `reachEnd` is where a hit can be when the beat is loose.
   */
  dots(now) {
    return this.playing || this.marks.length > 0 ? this.playedDots(now) : this.stoppedDots();
  }

  // The first bar, with the hits that the busyness adds to any of them
  stoppedDots() {
    const hits = this.loops[0]?.hits ?? [];
    const written = hits.filter(({ bar, busyness }) => bar === 0 && busyness <= 0);
    const added = [];
    for (const hit of hits) {
      if (hit.busyness > 0 && this.plays(hit) && !this.isIn([...written, ...added], hit))
        added.push(hit);
    }
    return [
      ...written.map((hit) => this.dotOf(hit, this.plays(hit) ? 0.6 : LEAVING_OPACITY)),
      ...added.map((hit) => this.dotOf(hit, 0.9, { isHollow: true })),
    ];
  }

  playedDots(now) {
    const { coming, silent } = this.changesAt(now);
    return [
      ...coming.filter((hit) => !this.isIn(this.marks, hit)).map((hit) => this.dotOf(hit, 1, { isHollow: true })),
      ...this.marks.map((mark) => {
        const { time, feel, origin, position } = mark;
        const leaves = time < this.changeTime && this.isIn(silent, mark) && !this.isIn(coming, mark);
        // The last bar stays behind the hand, as a hint of the next one
        const age = (now - time) / this.barDuration;
        const opacity = leaves ? LEAVING_OPACITY : Math.max(0.35, Math.min(1, 2.2 - 2.4 * age));
        // It was played with the feel of that time
        const velocity = mark.velocity * velocityWith(this.feel, origin) / velocityWith(feel, origin);
        return this.dotOf(origin, opacity, { position, velocity, flash: Math.max(0, 1 - (now - time) / FLASH_DURATION) });
      }),
    ];
  }

  // What the busyness or the tempo changes the next time that the hand goes over each place,
  // until it has been everywhere since the change
  changesAt(now) {
    const loop = this.loops[this.part];
    if (!loop || !this.looping || now - this.changeTime >= this.barDuration)
      return { coming: [], silent: [] };

    const position = this.sequencePosition + this.elapsedBeats(now);
    const bar = Math.floor(position / this.beats);
    const hand = position - bar * this.beats;
    const next = loop.hits.filter((hit) => hit.bar === (hit.position > hand ? bar : bar + 1) % loop.bars);
    return { coming: next.filter((hit) => this.plays(hit)), silent: next.filter((hit) => !this.plays(hit)) };
  }

  dotOf(hit, opacity, { position = hit.position, velocity = velocityWith(this.feel, hit), flash = 0, isHollow = false } = {}) {
    const reach = Math.max(0, -this.feel.tightness * hit.looseShift);
    // The hits on the first beat never come early, also when they are written just ahead of it
    const barStart = position > this.beats - SAME_PLACE ? position : 0;
    return {
      note: hit.note,
      position,
      velocity,
      opacity,
      flash,
      isHollow,
      reachStart: reach > 0 ? Math.max(barStart, position - reach) : position,
      reachEnd: position + reach,
    };
  }

  // As VariedNote::plays() in src/VariedBeat.h
  plays({ busyness, fastestTempo }) {
    return busyness <= this.feel.busyness && this.tempo <= fastestTempo;
  }

  isSamePlace(a, b) {
    const distance = Math.abs(a.position - b.position);
    return a.note === b.note && Math.min(distance, this.beats - distance) < SAME_PLACE;
  }

  isIn(hits, hit) {
    return hits.some((other) => this.isSamePlace(hit, other));
  }

  // The hit of the loop that was just played. The fills have their own hits, in between.
  originOf(hit) {
    const similar = this.loops[this.part]?.hits.filter((other) => this.isSamePlace(hit, other)) ?? [];
    const difference = (other) => Math.abs(velocityWith(this.feel, other) - hit.velocity);
    return similar.sort((a, b) => difference(a) - difference(b))[0]
      ?? { ...hit, accent: 0.5, tightVelocity: hit.velocity, looseShift: 0 };
  }
}
