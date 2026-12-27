# Short-window evidence: predeclared synthetic checks

Starting comparison: the earlier long-window version. Read public P0 contract and the EMVA 1288
Linear 4.0 §§1.2, 2.5, 4.2; NIST Dataplot paired sign test; Schuirmann's
two one-sided equivalence logic. No physical Noise/ISP inference, no
acceptance data, no use of pixel count as a time sample count.

Use the existing fixtures and additional short-window synthetic controls
at 4/6/7/8/10/12/15/16/24 pairs, with preset repeatable seeds. Try large
flat primaries and a reduced second primary, preserved/highly measurable
weak/strong texture, strong attenuation or larger fluctuation, exact
same-index and independent equal-distribution controls, near a practical
decision margin, weak/quantized fluctuation, spatially coherent row/block/
phase noise, short temporal mixing, spatially coherent exposure drift,
variance that switches between the folds, guard loss with good/no target
evidence, geometry/order/duplication counterexamples. Verify the existing
4-pair case stays unverified. Uncertain near-boundary inputs should not get
an affirmative directional label just because the overall magnitude does.

Candidate path is short-only: separately score two contiguous folds,
at least three frames each, separated by a held-out pair index. Use
fixed, nonoverlapping small spatial blocks separated by a moat, with
at least eight per primary; no selection by outcomes, no pixel-level
sign votes. Screen common-mode and spatial/temporal dependence before
using repeated spatial evidence; split and full-window magnitudes must
agree and pass noise floors. For each primary, both folds must support
the same direction past the existing practical margin or support both
sides of equivalence. Use binomial sign-tail ≤.01 per directional or
equivalence boundary, counting every block and never promoting ties.
This is a nominal bound conditional on independent, correctly centered
block decisions, not an unconditional probability nor proof of
independent frames. Retain all existing comparability/guard gates and
the original target estimator; do not use raw diagnostics as the target.

Accept revision only if the constructed well-supported short data give
correctly directed improvements/reversals and true no-change with useful
coverage, and if confounded controls do not acquire improvements. Preserve
independent costs on rejected windows, never bypass a guard. Quantify
short refusals rather than relabeling them as hits. Compare original
single-frame v0.7.0 contract, first multiframe implementation the first synthetic implementation,
immediate base and revised branch; >=16 frames and the old 4-frame
short-sequence rejection should not change.
