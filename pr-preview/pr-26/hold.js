// Stepped-hold timing shared between the page (main.js) and the audio worklet (processor.js).

export const DOUBLE_TAP_SEC = 0.75;
export const HOLD_INITIAL_SEC = 0.75;
export const HOLD_STEP_MIN_SEC = 0.85;
export const HOLD_STEP_MAX_SEC = 1.20;
export const HOLD_INITIAL_SETTLE = 0.40; // Initial sweep starts at 0.30s / 0.75s
export const HOLD_TIER_SETTLE = 0.30; // Solid-color dwell before next-tier sweep starts

export function holdStepSeconds(bpm) {
  const safe = Number.isFinite(bpm) && bpm > 0 ? bpm : 120;
  return Math.min(HOLD_STEP_MAX_SEC, Math.max(HOLD_STEP_MIN_SEC, 120 / safe));
}

export function holdProgress(heldSeconds, bpm, numParts) {
  if (heldSeconds <= 0)
    return 0;

  const maxSteps = Math.max(1, numParts);
  if (heldSeconds < HOLD_INITIAL_SEC)
    return Math.min(maxSteps, heldSeconds / HOLD_INITIAL_SEC);

  return Math.min(maxSteps, 1 + (heldSeconds - HOLD_INITIAL_SEC) / holdStepSeconds(bpm));
}

export function holdTier(progress, numParts) {
  return numParts > 1 ? Math.min(Math.max(0, Math.floor(progress)), numParts) : 0;
}

export function holdSweep(progress, tier, numParts) {
  if (tier >= numParts)
    return 0;

  const frac = progress - tier;
  const settle = tier === 0 ? HOLD_INITIAL_SETTLE : HOLD_TIER_SETTLE;
  return frac < settle ? 0 : Math.min(1, Math.max(0, (frac - settle) / (1 - settle)));
}
