# Y module follow-up: fixed synthetic expectations

These cases were specified against the first synthetic implementation,
before editing the evaluator. They are synthetic controls, not an acceptance
set. Do not use the user examples to select thresholds. Main input windows:
8/16/24/32/64, noise/geometry seeds fixed in the C fixture. 8 frames should
not receive an improvement; no absence of improvement is counted as a hit.

- Periodic embossing on both sides of an unchanged isolated step. Use a
  balanced square-wave component with periods 2/6/10/16, contrast amplitudes
  4/8/13/18 codes, horizontal, vertical and diagonal orientations, varied
  phase. Keep, erase, and erase only a 16×16 part on one side. Clean
  comparisons need a valid weak row; attenuated comparisons should show loss,
  never clean. A 4×4 weak ROI cannot establish support. A separate flat ROI
  with stable texture should invalidate its target, not the measured loss
  in a spatially comparable weak ROI. Include preservation and identity
  with no second mean brightness level, using a structured anchor.
- Independent random noise and exact same-index copy, equal and differing
  noise scales; a first-difference (negative lag-one) noise control with no
  replay; two-frame adjacent blending and positive history controls with
  lower apparent target RMS; ordinary high-variance random ROI means vs.
  spatially coherent exposure ramp. Distinguish raw window observation from
  a qualified target. Always retain exact freeze/replay checks.
- Positive and negative B offset relative to A, with nonidentical bytes
  (affine temporal-noise scale, independent added noise, some level changes):
  offsets ±1/±2/±5/±9 and several frame counts. Use the same underlying
  temporally white spatial noise process in both streams at the displaced
  index. Expected: an identified signed nonzero peak and no improvement.
  Aligned shared signals, A=A, and independent noise (no identifying peak)
  must not be labelled as wrong pairing. Exact FPN/texture compensation
  remains unidentifiable, outside physical claims.

Scores below support remain unavailable, not zero. On a confounded window,
preserve raw window RMS as a diagnostic; only claim weak loss as measured
when its own spatial and temporal support is comparable. No automatic
re-pairing is permitted.
