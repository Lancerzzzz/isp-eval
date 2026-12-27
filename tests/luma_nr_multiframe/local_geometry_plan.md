# Same-guard local geometry controls

Hold other geometry, Y noise and ROIs fixed. Introduce a pure one-pixel shift
of a patch of resolved weak texture inside one otherwise unchanged guard.
Compare actual attenuation of that same patch with no displacement. Also
combine the shift with a disjoint attenuation in the same guard or in
a separately declared ROI; include a mild continuous slope, noisy unchanged
texture, and whole-arm motion. Switch side, axis, support size and time
window. Use the exact same generator on the parent and revised evaluators.

An independently supported shifted patch must not be attributed as texture
erasure just because the whole guard remains aligned. A diagnostic shift is
never a re-pairing. A second real loss needs non-overlapping comparable
support; a mixed window that cannot isolate the loss should state the limit,
not treat an unknown zero-lag result as proof. Do not relax narrow-band
attenuation or existing short-window assertions.
