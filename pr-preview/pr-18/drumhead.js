// Draws the bar on a drum head. A hand goes around it once per bar, and each hit
// leaves a mark at its place in the bar, on the ring of its drum.

const TURN = 2 * Math.PI;

// From the rim to the center
const RINGS = [
  { name: 'cymbals', radius: 0.86, notes: [49, 51, 52, 53, 55, 57, 58, 59] },
  { name: 'hats', radius: 0.74, notes: [26, 42, 44, 46] },
  { name: 'toms', radius: 0.62, notes: [41, 43, 45, 47, 48, 50] },
  { name: 'snare', radius: 0.5, notes: [37, 38, 39, 40] },
  { name: 'kick', radius: 0.38, notes: [35, 36] },
];
const ringOfNote = new Map(RINGS.flatMap((ring) => ring.notes.map((note) => [note, ring])));

export class Drumhead {
  constructor(canvas) {
    this.canvas = canvas;
    this.context = canvas.getContext('2d');
    this.calm = matchMedia('(prefers-reduced-motion: reduce)');
    this.marks = [];
    this.preview = [];
    this.beats = 4;
    this.barDuration = 2;
    this.position = 0;
    this.time = 0;
    this.playing = false;
    this.frame = 0;
    new ResizeObserver(() => this.resize()).observe(canvas);
  }

  resize() {
    const size = Math.round(this.canvas.clientWidth * devicePixelRatio);
    if (size === 0)
      return;

    this.canvas.width = size;
    this.canvas.height = size;
    const style = getComputedStyle(this.canvas);
    this.colors = Object.fromEntries(['line', 'hand', ...RINGS.map(({ name }) => name)]
      .map((name) => [name, style.getPropertyValue(`--${name}`)]));
    this.redraw();
  }

  /**
   * Show what a bar of the beat looks like, until it plays.
   *
   * @param {number} beats in the bar
   * @param {{ note, velocity, position }[]} hits
   */
  setBeat(beats, hits) {
    this.beats = beats;
    this.preview = hits;
    this.redraw();
  }

  setBarDuration(seconds) {
    this.barDuration = seconds;
  }

  setState({ position, hits, playing }) {
    const now = performance.now() / 1000;
    this.position = position;
    this.time = now;
    this.playing = playing;
    for (const hit of hits)
      this.marks.push({ ...hit, time: now });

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

    context.strokeStyle = colors.line;
    context.lineWidth = 0.006;
    for (const { radius } of RINGS) {
      context.beginPath();
      context.arc(0, 0, radius, 0, TURN);
      context.stroke();
    }

    // The lugs of the drum are the beats of the bar
    for (let beat = 0; beat < this.beats; beat++) {
      context.save();
      context.rotate(beat / this.beats * TURN);
      context.fillStyle = beat === 0 ? colors.hand : colors.line;
      context.fillRect(-0.0125, -0.99, 0.025, beat === 0 ? 0.075 : 0.05);
      context.restore();
    }

    // The marks last until the hand comes back
    this.marks = this.marks.filter(({ time }) => now - time < this.barDuration);
    if (this.playing || this.marks.length > 0) {
      for (const mark of this.marks) {
        const age = (now - mark.time) / this.barDuration;
        const flash = this.calm.matches ? 0 : Math.max(0, 1 - (now - mark.time) / 0.18);
        this.drawHit(mark, Math.min(1, 3 * (1 - age)), flash);
      }
    } else {
      for (const hit of this.preview)
        this.drawHit(hit, 0.55, 0);
    }

    if (this.playing) {
      const position = this.position + (now - this.time) / this.barDuration * this.beats;
      context.save();
      context.rotate(position / this.beats * TURN);
      context.fillStyle = colors.hand;
      context.fillRect(-0.006, -0.93, 0.012, 0.61);
      context.restore();
    }

    if (this.playing || this.marks.length > 0)
      this.redraw();
  }

  drawHit({ note, velocity, position }, opacity, flash) {
    const ring = ringOfNote.get(note);
    if (!ring)
      return;

    const { context } = this;
    const angle = position / this.beats * TURN - TURN / 4;
    context.globalAlpha = opacity;
    context.fillStyle = this.colors[ring.name];
    context.beginPath();
    context.arc(ring.radius * Math.cos(angle), ring.radius * Math.sin(angle),
      0.016 + 0.034 * velocity + 0.03 * flash, 0, TURN);
    context.fill();
    context.globalAlpha = 1;
  }
}
