// Draws the bar as a dial. A hand goes around it once per bar, and each hit leaves
// a mark at its place in the bar, on the ring of its drum.

const TURN = 2 * Math.PI;

const INNER = 0.3;
const OUTER = 0.835;
const RING_WIDTH = 0.08;

// From the rim to the center
const RINGS = [
  { name: 'cymbals', radius: 0.785, notes: [49, 51, 52, 53, 55, 57, 58, 59] },
  { name: 'hats', radius: 0.68, notes: [26, 42, 44, 46] },
  { name: 'toms', radius: 0.575, notes: [41, 43, 45, 47, 48, 50] },
  { name: 'snare', radius: 0.47, notes: [37, 38, 39, 40] },
  { name: 'kick', radius: 0.365, notes: [35, 36] },
];
const NAMES_LEFT = 0.06; // Where the names of the drums start, just after the first beat
const ringOfNote = new Map(RINGS.flatMap((ring) => ring.notes.map((note) => [note, ring])));

// The velocity of a hit of the loops, as VariedNote::variation() in src/VariedBeat.cpp, but
// without what changes from one time to the next in a loose beat
function velocityWith({ intensity, tightness }, { velocity, tightVelocity, accent }) {
  const even = velocity + Math.max(0, tightness) * (tightVelocity - velocity);
  return intensity > 0
    ? even ** (1 - intensity * (0.04 + 0.6 * accent ** 1.5))
    : even * (1 + intensity * (0.25 + 0.2 * accent));
}

const SAME_PLACE = 0.12; // In beats
const HOLLOW = 0.006;

export class Dial {
  constructor(canvas) {
    this.canvas = canvas;
    this.context = canvas.getContext('2d');
    this.calm = matchMedia('(prefers-reduced-motion: reduce)');
    this.marks = [];
    this.loops = [[]];
    this.part = 0;
    this.feel = { busyness: 0, intensity: 0, tightness: 0 };
    this.tempo = 120;
    this.looping = false;
    this.changeTime = -Infinity; // Of which hits play
    this.beats = 4;
    this.divisions = 4;
    this.barDuration = 2;
    this.position = 0;
    this.sequencePosition = 0;
    this.time = 0;
    this.playing = false;
    this.frame = 0;
    this.namesOpacity = 1;
    this.lastDraw = 0;
    document.fonts.addEventListener('loadingdone', () => this.resize());
    new ResizeObserver(() => this.resize()).observe(canvas);
  }

  resize() {
    const size = Math.round(this.canvas.clientWidth * devicePixelRatio);
    if (size === 0)
      return;

    this.canvas.width = size;
    this.canvas.height = size;
    const style = getComputedStyle(this.canvas);
    this.colors = Object.fromEntries(['band', 'edge', 'soft', 'text', ...RINGS.map(({ name }) => name)]
      .map((name) => [name, style.getPropertyValue(`--${name}`)]));
    this.font = style.fontFamily;
    this.measureNames();
    this.redraw();
  }

  /**
   * Show what a bar of the beat looks like, until it plays.
   *
   * @param {[number, number]} signature
   * @param {number[][][]} loops the hits of each part, as engine_describe_loops() lists them
   */
  setBeat([beats, unit], loops) {
    if (beats !== this.beats)
      this.marks = []; // They would move

    this.beats = beats;
    this.divisions = Math.max(1, 16 / unit); // Up to the sixteenths
    this.part = 0;
    this.loops = loops.map((loop) => {
      const hits = loop.map(([position, note, velocity, busyness, fastestTempo, accent, tightVelocity, looseShift]) => ({
        position: position % beats,
        bar: Math.floor(position / beats),
        note,
        velocity,
        busyness,
        fastestTempo: fastestTempo ?? Infinity,
        accent,
        tightVelocity,
        looseShift,
      }));
      hits.bars = 1 + Math.max(0, ...hits.map(({ bar }) => bar));
      return hits;
    });
    this.redraw();
  }

  /**
   * Show right away what changes in the hits: their sizes, how far they can move, and the
   * ones that come or go.
   *
   * @param {{ busyness: number, intensity: number, tightness: number }} feel from -1 to 1
   */
  setFeel(feel) {
    if (feel.busyness !== this.feel.busyness)
      this.changeTime = performance.now() / 1000;

    this.feel = feel;
    this.redraw();
  }

  /**
   * @param {number} bpm
   * @param {number} barDuration in seconds
   */
  setTempo(bpm, barDuration) {
    if (bpm !== this.tempo)
      this.changeTime = performance.now() / 1000;

    this.tempo = bpm;
    this.barDuration = barDuration;
    this.redraw();
  }

  // As VariedNote::plays() in src/VariedBeat.h
  plays({ busyness, fastestTempo }) {
    return busyness <= this.feel.busyness && this.tempo <= fastestTempo;
  }

  setState({ position, sequencePosition, part, hits, playing, looping }) {
    const now = performance.now() / 1000;
    this.position = position;
    this.time = now;
    this.sequencePosition = sequencePosition;
    this.part = part;
    this.playing = playing;
    this.looping = looping;
    for (const hit of hits)
      this.marks.push({ ...hit, time: now, feel: this.feel, origin: this.originOf(hit) });

    this.redraw();
  }

  redraw() {
    this.frame ||= requestAnimationFrame(() => {
      this.frame = 0;
      this.draw();
    });
  }

  draw() {
    const { context, canvas, colors } = this;
    if (!colors)
      return;

    const now = performance.now() / 1000;
    const scale = canvas.width / 2;
    context.setTransform(scale, 0, 0, scale, scale, scale);
    context.clearRect(-1, -1, 2, 2);

    context.strokeStyle = colors.band;
    context.lineWidth = RING_WIDTH;
    for (const { radius } of RINGS) {
      context.beginPath();
      context.arc(0, 0, radius, 0, TURN);
      context.stroke();
    }
    this.drawTicks();

    // The names leave the place to the hits when it plays
    const change = Math.min(0.1, now - this.lastDraw) / 0.4;
    this.lastDraw = now;
    this.namesOpacity = this.playing ? Math.max(0, this.namesOpacity - change) : Math.min(1, this.namesOpacity + change);

    const elapsed = (now - this.time) / this.barDuration * this.beats;
    const position = this.position + elapsed;
    const angle = position / this.beats * TURN;
    if (this.playing)
      this.drawTrail(angle);

    // The marks last until the hand comes back
    this.marks = this.marks.filter(({ time }) => now - time < this.barDuration);
    if (this.playing || this.marks.length > 0) {
      // Until the hand has been everywhere since the change
      const changes = this.looping && now - this.changeTime < this.barDuration
        ? this.changesFrom(this.sequencePosition + elapsed)
        : { coming: [], leaving: new Set() };
      for (const hit of changes.coming)
        this.drawHit(hit, 1, 0, true);

      for (const mark of this.marks) {
        const age = (now - mark.time) / this.barDuration;
        const flash = this.calm.matches ? 0 : Math.max(0, 1 - (now - mark.time) / 0.18);
        // The last bar stays behind the hand, as a hint of the next one
        const opacity = Math.max(0.35, Math.min(1, 2.2 - 2.4 * age));
        this.drawHit(mark, changes.leaving.has(mark) ? 0.12 : opacity, flash);
      }
    } else {
      // The first bar, with the hits that the busyness adds to any of them
      const written = this.loops[0].filter(({ bar, busyness }) => bar === 0 && busyness <= 0);
      for (const hit of written)
        this.drawHit(hit, this.plays(hit) ? 0.6 : 0.12);

      const added = [];
      for (const hit of this.loops[0]) {
        const isAdded = hit.busyness > 0 && this.plays(hit);
        if (isAdded && ![...written, ...added].some((other) => this.isSamePlace(hit, other)))
          added.push(hit);
      }
      for (const hit of added)
        this.drawHit(hit, 0.9, 0, true);
    }

    this.drawNames();

    if (this.playing) {
      context.save();
      context.rotate(angle);
      context.fillStyle = colors.text;
      context.fillRect(-0.005, -OUTER, 0.01, OUTER - INNER);
      context.restore();
    }

    if (this.playing || this.marks.length > 0 || this.namesOpacity < 1)
      this.redraw();
  }

  // The browsers can round or limit the sizes of the fonts, so the texts are drawn in
  // the pixels of the canvas instead of parts of its radius
  setFont(size) {
    this.context.font = `600 ${size * this.canvas.width / 2}px ${this.font}`;
    this.context.textAlign = 'center';
    this.context.textBaseline = 'middle';
  }

  drawText(text, x, y) {
    const { context } = this;
    const scale = this.canvas.width / 2;
    context.save();
    context.scale(1 / scale, 1 / scale);
    context.fillText(text, x * scale, y * scale);
    context.restore();
  }

  drawTicks() {
    const { context, colors } = this;
    const count = this.beats * this.divisions;
    for (let tick = 0; tick < count; tick++) {
      const onBeat = tick % this.divisions === 0;
      context.save();
      context.rotate(tick / count * TURN);
      context.fillStyle = onBeat ? colors.text : colors.edge;
      if (onBeat)
        context.fillRect(-0.006, -0.915, 0.012, 0.055);
      else
        context.fillRect(-0.003, -0.895, 0.006, 0.03);
      context.restore();
    }

    context.fillStyle = colors.soft;
    this.setFont(0.06);
    for (let beat = 0; beat < this.beats; beat++) {
      const angle = beat / this.beats * TURN;
      this.drawText(beat + 1, 0.96 * Math.sin(angle), -0.96 * Math.cos(angle));
    }
  }

  // The names start on a vertical line, and follow their rings from there
  measureNames() {
    const { context } = this;
    // At least 10 pixels, as long as it fits in the ring
    this.namesSize = Math.min(0.075, Math.max(0.055, 20 / this.canvas.clientWidth));
    this.setFont(this.namesSize);
    const scale = this.canvas.width / 2;
    this.names = new Map(RINGS.map((ring) => {
      const letters = [...ring.name[0].toUpperCase() + ring.name.slice(1)]
        .map((letter) => ({ letter, angle: context.measureText(letter).width / scale / ring.radius }));
      const start = Math.asin(NAMES_LEFT / ring.radius);
      return [ring, { letters, start, end: letters.reduce((sum, { angle }) => sum + angle, start) }];
    }));
  }

  drawNames() {
    const { context, colors } = this;
    if (this.namesOpacity === 0)
      return;

    this.setFont(this.namesSize);
    context.globalAlpha = this.namesOpacity;
    for (const [{ name, radius }, { letters, start }] of this.names) {
      let position = start;
      context.fillStyle = colors[name];
      for (const { letter, angle } of letters) {
        context.save();
        context.rotate(position + angle / 2);
        this.drawText(letter, 0, -radius);
        context.restore();
        position += angle;
      }
    }
    context.globalAlpha = 1;
  }

  drawTrail(angle) {
    const { context } = this;
    if (!context.createConicGradient)
      return;

    context.save();
    context.rotate(angle - TURN / 4);
    const gradient = context.createConicGradient(0, 0, 0);
    gradient.addColorStop(0.86, 'rgb(255 255 255 / 0%)');
    gradient.addColorStop(1, 'rgb(255 255 255 / 25%)');
    context.fillStyle = gradient;
    context.beginPath();
    context.arc(0, 0, OUTER, -0.14 * TURN, 0);
    context.arc(0, 0, INNER, 0, -0.14 * TURN, true);
    context.fill();
    context.restore();
  }

  isSamePlace(a, b) {
    const distance = Math.abs(a.position - b.position);
    return a.note === b.note && Math.min(distance, this.beats - distance) < SAME_PLACE;
  }

  // The hit of the loop that was just played. The fills have their own hits, in between.
  originOf(hit) {
    const similar = this.loops[this.part]?.filter((other) => this.isSamePlace(hit, other)) ?? [];
    const difference = (other) => Math.abs(velocityWith(this.feel, other) - hit.velocity);
    return similar.sort((a, b) => difference(a) - difference(b))[0]
      ?? { ...hit, accent: 0.5, tightVelocity: hit.velocity, looseShift: 0 };
  }

  // What the busyness or the tempo changes the next time that the hand goes over each place
  changesFrom(sequencePosition) {
    const loop = this.loops[this.part] ?? [];
    const bar = Math.floor(sequencePosition / this.beats);
    const hand = sequencePosition - bar * this.beats;
    const next = loop.filter((hit) => hit.bar === (hit.position > hand ? bar : bar + 1) % loop.bars);
    const [coming, silent] = [next.filter((hit) => this.plays(hit)), next.filter((hit) => !this.plays(hit))];
    const isIn = (hits, hit) => hits.some((other) => this.isSamePlace(hit, other));
    return {
      coming: coming.filter((hit) => !isIn(this.marks, hit)),
      leaving: new Set(this.marks.filter((mark) => mark.time < this.changeTime && isIn(silent, mark) && !isIn(coming, mark))),
    };
  }

  // A mark was played with the feel of that time
  velocityOf({ velocity, origin, feel }) {
    return velocity * velocityWith(this.feel, origin) / velocityWith(feel, origin);
  }

  // Where a hit can be when the beat is loose. The ones on the first beat never come early,
  // also when they are written just ahead of it.
  drawReach(ring, { position, looseShift }, width) {
    const reach = -this.feel.tightness * looseShift;
    if (reach <= 0)
      return;

    const barStart = position > this.beats - SAME_PLACE ? position : 0;
    const { context } = this;
    const angleOf = (place) => place / this.beats * TURN - TURN / 4;
    context.save();
    context.globalAlpha *= 0.4;
    context.strokeStyle = this.colors[ring.name];
    context.lineWidth = width;
    context.lineCap = 'round';
    context.beginPath();
    context.arc(0, 0, ring.radius, angleOf(Math.max(barStart, position - reach)), angleOf(position + reach));
    context.stroke();
    context.restore();
  }

  // A hollow hit is about to come, or is added to the beat while it is stopped
  drawHit(hit, opacity, flash = 0, isHollow = false) {
    const { note, position } = hit;
    const ring = ringOfNote.get(note);
    if (!ring)
      return;

    const { context } = this;
    const place = position / this.beats * TURN;
    const angle = place - TURN / 4;
    const velocity = hit.origin ? this.velocityOf(hit) : velocityWith(this.feel, hit);
    const size = 0.008 + 0.032 * velocity + 0.02 * flash;
    // Very faint behind a name
    const { start, end } = this.names.get(ring);
    const margin = size / ring.radius;
    const covered = place > start - margin && place < end + margin;
    context.globalAlpha = covered ? opacity * (1 - 0.8 * this.namesOpacity) : opacity;
    this.drawReach(ring, hit.origin ?? hit, size);
    context.fillStyle = this.colors[ring.name];
    context.beginPath();
    context.arc(ring.radius * Math.cos(angle), ring.radius * Math.sin(angle), size, 0, TURN);
    if (isHollow) {
      context.strokeStyle = context.fillStyle;
      context.lineWidth = HOLLOW;
      context.stroke();
      context.globalAlpha *= 0.3;
    }
    context.fill();
    context.globalAlpha = 1;
  }
}
