# UV and tone scope: prespecified paired controls

Replay identical inputs and ROIs on the previous synthetic comparison baseline and the revision. Factor out
shape, timing and photometry. Several noise seeds are implementations of
the same scenes. Check 8/16/32/64 pairs and both shift signs / axes.

- Same-index UV in both arms: fixed geometry with random perturbations, and
  a weak, spatially inconsistent, shared chroma perturbation (including the
  reference frame). These are not corroboration of a spatial displacement.
  Repeat with independent weak Y loss and with loss below independent Y
  registration support. Preserve the former if timing and geometry permit;
  do not upgrade unknown Y registration based on relative rank alone.
- Shift the structured part of U by one UV cell: one arm only, both arms,
  sustained or transient, with and without corroborating Y motion. Separate
  within-arm motion from same-time cross-arm mismatch; identical A/B UV is
  not grounds to pass real motion. Keep repeat/freeze and normal Y guards.
- Translate a high-contrast off-center feature through the ROI boundary:
  raw coordinate mean and/or contrast may change even for a pure shift.
  Mix with an independent tone change in an unmoved flat ROI and with weak
  detail loss in another guard. Contrast same-index independent brightness
  and gain changes, and within-arm drift. Unqualified raw rows remain
  observations, never standalone evidence for an attributable tone cost.

Inspect unchanged old controls, false gains/refusals, and independently
retained cost by case/length. Also check UV outside ROIs, legacy guide and
real summary/CSV/HTML. Do not adjust threshold to any unseen input.
