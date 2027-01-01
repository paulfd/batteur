// Draws the bar as a dial. A hand goes around it once per bar, and each hit leaves
// a mark at its place in the bar, on the ring of its drum.

import { DialModel } from './dial-model.js';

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

const HOLLOW = 0.006;

const secondsNow = () => performance.now() / 1000;

export class Dial {
  constructor(canvas) {
    this.canvas = canvas;
    this.context = canvas.getContext('2d');
    this.calm = matchMedia('(prefers-reduced-motion: reduce)');
    this.model = new DialModel();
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
   * @param {{ bars: number, hits: number[][] }[]} loops as engine_describe_loops() lists them
   */
  setBeat(signature, loops) {
    this.model.setBeat(signature, loops);
    this.redraw();
  }

  /**
   * Show right away what changes in the hits: their sizes, how far they can move, and the
   * ones that come or go.
   *
   * @param {{ busyness: number, intensity: number, tightness: number }} feel from -1 to 1
   */
  setFeel(feel) {
    this.model.setFeel(feel, secondsNow());
    this.redraw();
  }

  setTempo(bpm) {
    this.model.setTempo(bpm, secondsNow());
    this.redraw();
  }

  setState(state) {
    this.model.setState(state, secondsNow());
    this.redraw();
  }

  redraw() {
    this.frame ||= requestAnimationFrame(() => {
      this.frame = 0;
      this.draw();
    });
  }

  draw() {
    const { context, canvas, colors, model } = this;
    if (!colors)
      return;

    const now = secondsNow();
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
    this.namesOpacity = model.playing ? Math.max(0, this.namesOpacity - change) : Math.min(1, this.namesOpacity + change);

    const angle = model.handAt(now) / model.beats * TURN;
    if (model.playing)
      this.drawTrail(angle);

    model.prune(now);
    for (const dot of model.dots(now))
      this.drawDot(dot);

    this.drawNames();

    if (model.playing) {
      context.save();
      context.rotate(angle);
      context.fillStyle = colors.text;
      context.fillRect(-0.005, -OUTER, 0.01, OUTER - INNER);
      context.restore();
    }

    if (model.playing || model.marks.length > 0 || this.namesOpacity < 1)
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
    const { context, colors, model: { beats, unit } } = this;
    const divisions = Math.max(1, 16 / unit); // Up to the sixteenths
    const count = beats * divisions;
    for (let tick = 0; tick < count; tick++) {
      const onBeat = tick % divisions === 0;
      const isFirst = tick === 0; // The landmark to play along
      context.save();
      context.rotate(tick / count * TURN);
      context.fillStyle = onBeat ? colors.text : colors.edge;
      if (isFirst)
        context.fillRect(-0.013, -0.915, 0.026, 0.085);
      else if (onBeat)
        context.fillRect(-0.006, -0.9, 0.012, 0.04);
      else
        context.fillRect(-0.003, -0.895, 0.006, 0.03);
      context.restore();
    }

    for (let beat = 0; beat < beats; beat++) {
      const angle = beat / beats * TURN;
      context.fillStyle = beat === 0 ? colors.text : colors.soft;
      this.setFont(beat === 0 ? 0.095 : 0.06);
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

  // Where a hit can be when the beat is loose
  drawReach(ring, { reachStart, reachEnd }, width) {
    if (reachStart === reachEnd)
      return;

    const { context } = this;
    const angleOf = (place) => place / this.model.beats * TURN - TURN / 4;
    context.save();
    context.globalAlpha *= 0.4;
    context.strokeStyle = this.colors[ring.name];
    context.lineWidth = width;
    context.lineCap = 'round';
    context.beginPath();
    context.arc(0, 0, ring.radius, angleOf(reachStart), angleOf(reachEnd));
    context.stroke();
    context.restore();
  }

  drawDot(dot) {
    const { note, position, velocity, opacity, flash, isHollow } = dot;
    const ring = ringOfNote.get(note);
    if (!ring)
      return;

    const { context } = this;
    const place = position / this.model.beats * TURN;
    const angle = place - TURN / 4;
    const size = 0.008 + 0.032 * velocity + (this.calm.matches ? 0 : 0.02 * flash);
    // Very faint behind a name
    const { start, end } = this.names.get(ring);
    const margin = size / ring.radius;
    const covered = place > start - margin && place < end + margin;
    context.globalAlpha = covered ? opacity * (1 - 0.8 * this.namesOpacity) : opacity;
    this.drawReach(ring, dot, size);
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
