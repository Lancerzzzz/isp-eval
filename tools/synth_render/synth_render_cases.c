/*
 * v0.4 target-referenced synthetic self-check case catalogue, manifest writer
 * and output ownership/safety checks for isp_eval_synth_render.
 *
 * Every generated manifest is schema 1, provenance = synthetic_selfcheck,
 * switch_confirmed = yes, with relative media/reference paths. Single-frame
 * modules use NV12 limited BT.709 96x64 frames (frame_count=1,
 * warmup_frames=0); adaptive_gamma and temperature_compensation use ten-frame
 * NV12 sequences with two warmup frames and eight scored frames. Target PPM
 * references are generated analytically alongside the arms (see
 * synth_render_render.c); no analyzer/evaluator output is consulted and no
 * timestamps or environment random seeds are used.
 */

#include "synth_render.h"
#include "synth_render_internal.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define RENDER_MKDIR(path) _mkdir(path)
#else
#define RENDER_MKDIR(path) mkdir((path), 0755)
#endif

#define RENDER_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

typedef struct render_roi_spec {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    const char *role;
} render_roi_spec;

typedef struct render_ref_spec {
    const char *kind;
    const char *path;
    int is_chart;
    uint32_t chart_cols;
    uint32_t chart_rows;
    uint32_t chart_inset;
} render_ref_spec;

typedef struct render_case_spec {
    const char *case_id;
    const char *module;
    const char *scene;
    const char *description;
    const char *source_frames;
    const char *exposure_group;
    const char *arm_a_config;
    const char *arm_b_config;
    uint32_t frames;
    uint32_t start_frame;
    uint32_t frame_count;
    uint32_t warmup_frames;
    const render_roi_spec *rois;
    size_t roi_count;
    const render_ref_spec *refs;
    size_t ref_count;
    render_case_kind kind;
    render_variant variant;
    const char *expected_verdict;
} render_case_spec;

/* ------------------------------------------------------------------------- */
/* ROI and reference layout per module (names/roles follow contract §12)     */
/* ------------------------------------------------------------------------- */

static const render_roi_spec rois_color_to_gray[] = {
    {"color_bars", 8u, 8u, 48u, 48u, "primary"},
    {"gray_steps", 64u, 8u, 24u, 48u, "guard"},
};

static const render_roi_spec rois_hsv[] = {
    {"color_chart", 0u, 0u, 96u, 48u, "primary"},
    {"neutral_guard", 0u, 48u, 96u, 16u, "guard"},
};

static const render_roi_spec rois_saturation[] = {
    {"color_patches", 0u, 0u, 96u, 48u, "primary"},
    {"neutral_guard", 0u, 48u, 96u, 16u, "guard"},
};

static const render_roi_spec rois_contrast_brightness[] = {
    {"tone_steps", 8u, 8u, 48u, 48u, "primary"},
    {"detail_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const render_roi_spec rois_gamma[] = {
    {"gray_ramp", 8u, 8u, 48u, 48u, "primary"},
    {"color_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const render_roi_spec rois_adaptive_gamma[] = {
    {"scene_target", 0u, 0u, 64u, 64u, "primary"},
    {"flicker_guard", 64u, 0u, 32u, 64u, "guard"},
};

static const render_roi_spec rois_color_transform[] = {
    {"color_bars", 8u, 8u, 48u, 48u, "primary"},
    {"range_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const render_roi_spec rois_dehaze[] = {
    {"haze_region", 8u, 8u, 48u, 48u, "primary"},
    {"detail_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const render_roi_spec rois_temperature_compensation[] = {
    {"scene_target", 0u, 0u, 64u, 64u, "primary"},
    {"color_guard", 64u, 0u, 32u, 64u, "guard"},
};

static const render_ref_spec refs_full_color[] = {
    {"full_color", "media/full_color_ref.ppm", 0, 0u, 0u, 0u},
};

static const render_ref_spec refs_color_chart[] = {
    {"color_chart", "media/color_chart_ref.ppm", 1, RENDER_CHART_COLS, RENDER_CHART_ROWS,
     RENDER_CHART_INSET},
};

static const render_ref_spec refs_adaptive_targets[] = {
    {"dark", "media/dark_ref.ppm", 0, 0u, 0u, 0u},
    {"bright", "media/bright_ref.ppm", 0, 0u, 0u, 0u},
};

#define SINGLE_FRAME_FIELDS .frames = 1u, .start_frame = 0u, .frame_count = 1u, .warmup_frames = 0u
#define TEMPORAL_FRAME_FIELDS .frames = RENDER_TEMPORAL_FRAMES, .start_frame = RENDER_TEMPORAL_START, \
    .frame_count = RENDER_TEMPORAL_SCORED, .warmup_frames = RENDER_TEMPORAL_WARMUP

static const render_case_spec g_cases[] = {
    /* --------------------------- color_to_gray --------------------------- */
    {
        .case_id = "synthetic_color_to_gray",
        .module = "color_to_gray",
        .scene = "colored_bars_to_target_neutral_gray",
        .description = "synthetic self-check: colored bars restored to target neutral gray; gray step guard preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:color_to_gray=off;colored_bars_wrong_luma",
        .arm_b_config = "synthetic:color_to_gray=on;target_neutral_gray;gray_steps_preserved",
        SINGLE_FRAME_FIELDS,
        .rois = rois_color_to_gray,
        .roi_count = RENDER_ARRAY_LEN(rois_color_to_gray),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_COLOR_TO_GRAY,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_color_to_gray_sidefx",
        .module = "color_to_gray",
        .scene = "colored_bars_fixed_gray_guard_cast",
        .description = "synthetic self-check: bars restored to target neutral gray; gray step guard gains visible cast and contrast compression",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:color_to_gray=off;colored_bars_wrong_luma",
        .arm_b_config = "synthetic:color_to_gray=on;target_neutral_gray;gray_guard_cast_compress",
        SINGLE_FRAME_FIELDS,
        .rois = rois_color_to_gray,
        .roi_count = RENDER_ARRAY_LEN(rois_color_to_gray),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_COLOR_TO_GRAY,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_color_to_gray_nochange",
        .module = "color_to_gray",
        .scene = "colored_bars_wrong_gray_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; wrong colored bars and clean guard must not improve",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:color_to_gray=off;colored_bars_wrong_luma",
        .arm_b_config = "synthetic:color_to_gray=off;identical_to_arm_a",
        SINGLE_FRAME_FIELDS,
        .rois = rois_color_to_gray,
        .roi_count = RENDER_ARRAY_LEN(rois_color_to_gray),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_COLOR_TO_GRAY,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* -------------------------------- hsv ------------------------------- */
    {
        .case_id = "synthetic_hsv",
        .module = "hsv",
        .scene = "color_chart_hue_rotated_to_target",
        .description = "synthetic self-check: hue-rotated 12-patch color chart restored to target chart; neutral gray guard preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:hsv=off;chart_hue_rotated_60deg_scale_0p75",
        .arm_b_config = "synthetic:hsv=on;target_chart;neutral_guard_preserved",
        SINGLE_FRAME_FIELDS,
        .rois = rois_hsv,
        .roi_count = RENDER_ARRAY_LEN(rois_hsv),
        .refs = refs_color_chart,
        .ref_count = RENDER_ARRAY_LEN(refs_color_chart),
        .kind = RENDER_KIND_HSV,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_hsv_sidefx",
        .module = "hsv",
        .scene = "color_chart_fixed_neutral_guard_cast",
        .description = "synthetic self-check: chart matches target hue/saturation/value but neutral_guard gets strong visible color cast",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:hsv=off;chart_hue_rotated_60deg_scale_0p75",
        .arm_b_config = "synthetic:hsv=on;target_chart;neutral_guard_color_cast",
        SINGLE_FRAME_FIELDS,
        .rois = rois_hsv,
        .roi_count = RENDER_ARRAY_LEN(rois_hsv),
        .refs = refs_color_chart,
        .ref_count = RENDER_ARRAY_LEN(refs_color_chart),
        .kind = RENDER_KIND_HSV,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_hsv_nochange",
        .module = "hsv",
        .scene = "color_chart_hue_rotated_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; hue-rotated chart with neutral guard must not improve",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:hsv=off;chart_hue_rotated_60deg_scale_0p75",
        .arm_b_config = "synthetic:hsv=off;identical_to_arm_a",
        SINGLE_FRAME_FIELDS,
        .rois = rois_hsv,
        .roi_count = RENDER_ARRAY_LEN(rois_hsv),
        .refs = refs_color_chart,
        .ref_count = RENDER_ARRAY_LEN(refs_color_chart),
        .kind = RENDER_KIND_HSV,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ----------------------------- saturation ---------------------------- */
    {
        .case_id = "synthetic_saturation",
        .module = "saturation",
        .scene = "color_chart_desaturated_to_varied_targets",
        .description = "synthetic self-check: strongly desaturated 12-patch chart restored to varied target saturations; neutral guard preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:saturation=off;chart_chroma_scaled_0p25",
        .arm_b_config = "synthetic:saturation=on;target_chart;neutral_guard_preserved",
        SINGLE_FRAME_FIELDS,
        .rois = rois_saturation,
        .roi_count = RENDER_ARRAY_LEN(rois_saturation),
        .refs = refs_color_chart,
        .ref_count = RENDER_ARRAY_LEN(refs_color_chart),
        .kind = RENDER_KIND_SATURATION,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_saturation_sidefx",
        .module = "saturation",
        .scene = "color_patches_fixed_neutral_guard_cast",
        .description = "synthetic self-check: chart matches target saturation but neutral_guard gets strong visible color cast",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:saturation=off;chart_chroma_scaled_0p25",
        .arm_b_config = "synthetic:saturation=on;target_chart;neutral_guard_color_cast",
        SINGLE_FRAME_FIELDS,
        .rois = rois_saturation,
        .roi_count = RENDER_ARRAY_LEN(rois_saturation),
        .refs = refs_color_chart,
        .ref_count = RENDER_ARRAY_LEN(refs_color_chart),
        .kind = RENDER_KIND_SATURATION,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_saturation_nochange",
        .module = "saturation",
        .scene = "color_chart_desaturated_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; desaturated chart with neutral guard must not improve",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:saturation=off;chart_chroma_scaled_0p25",
        .arm_b_config = "synthetic:saturation=off;identical_to_arm_a",
        SINGLE_FRAME_FIELDS,
        .rois = rois_saturation,
        .roi_count = RENDER_ARRAY_LEN(rois_saturation),
        .refs = refs_color_chart,
        .ref_count = RENDER_ARRAY_LEN(refs_color_chart),
        .kind = RENDER_KIND_SATURATION,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ------------------------ contrast_brightness ------------------------ */
    {
        .case_id = "synthetic_contrast_brightness",
        .module = "contrast_brightness",
        .scene = "tone_steps_dark_low_contrast_to_target",
        .description = "synthetic self-check: dark low-contrast tone steps restored to target mapping; detail guard preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:contrast_brightness=off;darkened_low_contrast_steps",
        .arm_b_config = "synthetic:contrast_brightness=on;target_tones;detail_guard_preserved",
        SINGLE_FRAME_FIELDS,
        .rois = rois_contrast_brightness,
        .roi_count = RENDER_ARRAY_LEN(rois_contrast_brightness),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_CONTRAST_BRIGHTNESS,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_contrast_brightness_sidefx",
        .module = "contrast_brightness",
        .scene = "tone_steps_fixed_detail_guard_flat_cast",
        .description = "synthetic self-check: tone steps match target but detail_guard texture is flattened with visible color cast",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:contrast_brightness=off;darkened_low_contrast_steps",
        .arm_b_config = "synthetic:contrast_brightness=on;target_tones;detail_guard_flat_cast",
        SINGLE_FRAME_FIELDS,
        .rois = rois_contrast_brightness,
        .roi_count = RENDER_ARRAY_LEN(rois_contrast_brightness),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_CONTRAST_BRIGHTNESS,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_contrast_brightness_nochange",
        .module = "contrast_brightness",
        .scene = "tone_steps_dark_low_contrast_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; dark low-contrast steps must not improve",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:contrast_brightness=off;darkened_low_contrast_steps",
        .arm_b_config = "synthetic:contrast_brightness=off;identical_to_arm_a",
        SINGLE_FRAME_FIELDS,
        .rois = rois_contrast_brightness,
        .roi_count = RENDER_ARRAY_LEN(rois_contrast_brightness),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_CONTRAST_BRIGHTNESS,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ------------------------------- gamma ------------------------------- */
    {
        .case_id = "synthetic_gamma",
        .module = "gamma",
        .scene = "gray_ramp_wrong_gamma_to_target",
        .description = "synthetic self-check: dark wrong-gamma ramp restored to target gamma response; color guard smooth gradient preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:gamma=off;ramp_gamma_2p2_dark",
        .arm_b_config = "synthetic:gamma=on;target_gamma_ramp;color_guard_preserved",
        SINGLE_FRAME_FIELDS,
        .rois = rois_gamma,
        .roi_count = RENDER_ARRAY_LEN(rois_gamma),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_GAMMA,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_gamma_sidefx",
        .module = "gamma",
        .scene = "gray_ramp_fixed_color_guard_banded_cast",
        .description = "synthetic self-check: gamma ramp matches target but color_guard gets visible banding and color cast",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:gamma=off;ramp_gamma_2p2_dark",
        .arm_b_config = "synthetic:gamma=on;target_gamma_ramp;color_guard_banded_cast",
        SINGLE_FRAME_FIELDS,
        .rois = rois_gamma,
        .roi_count = RENDER_ARRAY_LEN(rois_gamma),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_GAMMA,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_gamma_nochange",
        .module = "gamma",
        .scene = "gray_ramp_wrong_gamma_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; wrong-gamma ramp must not improve",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:gamma=off;ramp_gamma_2p2_dark",
        .arm_b_config = "synthetic:gamma=off;identical_to_arm_a",
        SINGLE_FRAME_FIELDS,
        .rois = rois_gamma,
        .roi_count = RENDER_ARRAY_LEN(rois_gamma),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_GAMMA,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* --------------------------- adaptive_gamma -------------------------- */
    {
        .case_id = "synthetic_adaptive_gamma",
        .module = "adaptive_gamma",
        .scene = "dark_then_bright_sequence_dual_targets",
        .description = "synthetic self-check: first half dark then bright scored frames match ref.dark/ref.bright; flicker guard stays static",
        .source_frames = "frames 0-9; warmup 0-1; scored 2-9 (dark 2-5, bright 6-9)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:adaptive_gamma=off;fixed_gamma_2p2_dark_curve",
        .arm_b_config = "synthetic:adaptive_gamma=on;match_ref_dark_bright;guard_static",
        TEMPORAL_FRAME_FIELDS,
        .rois = rois_adaptive_gamma,
        .roi_count = RENDER_ARRAY_LEN(rois_adaptive_gamma),
        .refs = refs_adaptive_targets,
        .ref_count = RENDER_ARRAY_LEN(refs_adaptive_targets),
        .kind = RENDER_KIND_ADAPTIVE_GAMMA,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_adaptive_gamma_sidefx",
        .module = "adaptive_gamma",
        .scene = "dark_bright_targets_match_guard_flicker",
        .description = "synthetic self-check: dark/bright frames match targets but flicker_guard alternates luma every scored frame",
        .source_frames = "frames 0-9; warmup 0-1; scored 2-9 (dark 2-5, bright 6-9)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:adaptive_gamma=off;fixed_gamma_2p2_dark_curve",
        .arm_b_config = "synthetic:adaptive_gamma=on;match_ref_dark_bright;guard_luma_flicker",
        TEMPORAL_FRAME_FIELDS,
        .rois = rois_adaptive_gamma,
        .roi_count = RENDER_ARRAY_LEN(rois_adaptive_gamma),
        .refs = refs_adaptive_targets,
        .ref_count = RENDER_ARRAY_LEN(refs_adaptive_targets),
        .kind = RENDER_KIND_ADAPTIVE_GAMMA,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_adaptive_gamma_nochange",
        .module = "adaptive_gamma",
        .scene = "dark_bright_wrong_curve_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; fixed wrong curve with static guard must not improve",
        .source_frames = "frames 0-9; warmup 0-1; scored 2-9 (dark 2-5, bright 6-9)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:adaptive_gamma=off;fixed_gamma_2p2_dark_curve",
        .arm_b_config = "synthetic:adaptive_gamma=off;identical_to_arm_a",
        TEMPORAL_FRAME_FIELDS,
        .rois = rois_adaptive_gamma,
        .roi_count = RENDER_ARRAY_LEN(rois_adaptive_gamma),
        .refs = refs_adaptive_targets,
        .ref_count = RENDER_ARRAY_LEN(refs_adaptive_targets),
        .kind = RENDER_KIND_ADAPTIVE_GAMMA,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* --------------------------- color_transform ------------------------- */
    {
        .case_id = "synthetic_color_transform",
        .module = "color_transform",
        .scene = "color_bars_wrong_matrix_swapped_to_target",
        .description = "synthetic self-check: range-compressed UV-swapped color bars corrected to target RGB output; range guard preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:color_transform=off;range_compressed_uv_swapped_bars",
        .arm_b_config = "synthetic:color_transform=on;target_rgb_output;range_guard_preserved",
        SINGLE_FRAME_FIELDS,
        .rois = rois_color_transform,
        .roi_count = RENDER_ARRAY_LEN(rois_color_transform),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_COLOR_TRANSFORM,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_color_transform_sidefx",
        .module = "color_transform",
        .scene = "color_bars_fixed_range_guard_compressed_cast",
        .description = "synthetic self-check: color bars match target but range_guard range is compressed with visible color cast",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:color_transform=off;range_compressed_uv_swapped_bars",
        .arm_b_config = "synthetic:color_transform=on;target_rgb_output;range_guard_compressed_cast",
        SINGLE_FRAME_FIELDS,
        .rois = rois_color_transform,
        .roi_count = RENDER_ARRAY_LEN(rois_color_transform),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_COLOR_TRANSFORM,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_color_transform_nochange",
        .module = "color_transform",
        .scene = "color_bars_wrong_transform_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; wrong-transform bars must not improve",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:color_transform=off;range_compressed_uv_swapped_bars",
        .arm_b_config = "synthetic:color_transform=off;identical_to_arm_a",
        SINGLE_FRAME_FIELDS,
        .rois = rois_color_transform,
        .roi_count = RENDER_ARRAY_LEN(rois_color_transform),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_COLOR_TRANSFORM,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ------------------------------- dehaze ------------------------------ */
    {
        .case_id = "synthetic_dehaze",
        .module = "dehaze",
        .scene = "hazy_layers_restored_to_clear_target",
        .description = "synthetic self-check: low-contrast hazy scene restored to haze-free target reference; detail guard preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:dehaze=off;haze_blend_55pct_low_contrast",
        .arm_b_config = "synthetic:dehaze=on;target_clear_scene;detail_guard_preserved",
        SINGLE_FRAME_FIELDS,
        .rois = rois_dehaze,
        .roi_count = RENDER_ARRAY_LEN(rois_dehaze),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_DEHAZE,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_dehaze_sidefx",
        .module = "dehaze",
        .scene = "haze_region_fixed_detail_guard_halo_noise",
        .description = "synthetic self-check: haze region matches target but detail_guard is over-enhanced with halo, noise and cast",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:dehaze=off;haze_blend_55pct_low_contrast",
        .arm_b_config = "synthetic:dehaze=on;target_clear_scene;detail_guard_halo_noise_cast",
        SINGLE_FRAME_FIELDS,
        .rois = rois_dehaze,
        .roi_count = RENDER_ARRAY_LEN(rois_dehaze),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_DEHAZE,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_dehaze_nochange",
        .module = "dehaze",
        .scene = "hazy_layers_low_contrast_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; low-contrast hazy layers must not improve",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:dehaze=off;haze_blend_55pct_low_contrast",
        .arm_b_config = "synthetic:dehaze=off;identical_to_arm_a",
        SINGLE_FRAME_FIELDS,
        .rois = rois_dehaze,
        .roi_count = RENDER_ARRAY_LEN(rois_dehaze),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_DEHAZE,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ---------------------- temperature_compensation --------------------- */
    {
        .case_id = "synthetic_temperature_compensation",
        .module = "temperature_compensation",
        .scene = "cold_to_hot_drift_compensated_fixed_target",
        .description = "synthetic self-check: cold-to-hot frames compensated to one fixed target reference; color guard stays at target",
        .source_frames = "frames 0-9; warmup 0-1; scored 2-9 (cold->hot)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:temperature_compensation=off;growing_chroma_drift_cold_to_hot",
        .arm_b_config = "synthetic:temperature_compensation=on;fixed_target_all_frames;guard_static",
        TEMPORAL_FRAME_FIELDS,
        .rois = rois_temperature_compensation,
        .roi_count = RENDER_ARRAY_LEN(rois_temperature_compensation),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_TEMPERATURE_COMPENSATION,
        .variant = RENDER_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_temperature_compensation_sidefx",
        .module = "temperature_compensation",
        .scene = "cold_to_hot_target_fixed_guard_color_drift",
        .description = "synthetic self-check: scene_target matches fixed target but color_guard gains growing chromatic drift from cold to hot",
        .source_frames = "frames 0-9; warmup 0-1; scored 2-9 (cold->hot)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:temperature_compensation=off;growing_chroma_drift_cold_to_hot",
        .arm_b_config = "synthetic:temperature_compensation=on;fixed_target_scene;guard_chromatic_drift",
        TEMPORAL_FRAME_FIELDS,
        .rois = rois_temperature_compensation,
        .roi_count = RENDER_ARRAY_LEN(rois_temperature_compensation),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_TEMPERATURE_COMPENSATION,
        .variant = RENDER_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_temperature_compensation_nochange",
        .module = "temperature_compensation",
        .scene = "cold_to_hot_uncompensated_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; uncompensated cold-to-hot drift must not improve",
        .source_frames = "frames 0-9; warmup 0-1; scored 2-9 (cold->hot)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:temperature_compensation=off;growing_chroma_drift_cold_to_hot",
        .arm_b_config = "synthetic:temperature_compensation=off;identical_to_arm_a",
        TEMPORAL_FRAME_FIELDS,
        .rois = rois_temperature_compensation,
        .roi_count = RENDER_ARRAY_LEN(rois_temperature_compensation),
        .refs = refs_full_color,
        .ref_count = RENDER_ARRAY_LEN(refs_full_color),
        .kind = RENDER_KIND_TEMPERATURE_COMPENSATION,
        .variant = RENDER_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
};

#undef SINGLE_FRAME_FIELDS
#undef TEMPORAL_FRAME_FIELDS

/* ------------------------------------------------------------------------- */
/* Filesystem helpers                                                        */
/* ------------------------------------------------------------------------- */

static int ensure_dir_single(const char *path, char *err, size_t err_size)
{
    struct stat st;

    if (RENDER_MKDIR(path) == 0) {
        return 0;
    }
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return 0;
    }
    synth_render_set_error(err, err_size, "cannot create directory '%s' (errno %d)", path, errno);
    return -1;
}

static int ensure_dir_tree(const char *path, char *err, size_t err_size)
{
    char tmp[RENDER_PATH_MAX];
    size_t len = strlen(path);
    size_t i;

    if (len == 0 || len >= sizeof(tmp)) {
        synth_render_set_error(err, err_size, "output path is empty or too long");
        return -1;
    }
    memcpy(tmp, path, len + 1u);
    for (i = 1; i < len; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            if (tmp[i - 1] == ':' || tmp[i - 1] == '/' || tmp[i - 1] == '\\') {
                continue;
            }
            tmp[i] = '\0';
            if (ensure_dir_single(tmp, err, err_size) != 0) {
                return -1;
            }
            tmp[i] = saved;
        }
    }
    return ensure_dir_single(tmp, err, err_size);
}

static int count_dir_entries(const char *path, size_t *count, char *err, size_t err_size)
{
    DIR *dir = opendir(path);
    struct dirent *entry;
    size_t entries = 0;

    if (dir == NULL) {
        synth_render_set_error(err, err_size, "cannot list directory '%s' (errno %d)", path, errno);
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
            ++entries;
        }
    }
    closedir(dir);
    *count = entries;
    return 0;
}

static int file_has_generator_marker(const char *manifest_path)
{
    FILE *file = fopen(manifest_path, "rb");
    char buf[16384];
    size_t n;

    if (file == NULL) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1u, file);
    (void)fclose(file);
    buf[n] = '\0';
    if (strstr(buf, ISP_EVAL_SYNTH_RENDER_MARKER) == NULL) {
        return 0;
    }
    if (strstr(buf, "source_id = isp-eval-synth-render/") == NULL) {
        return 0;
    }
    return 1;
}

static int preflight_case_dir(const char *root, const render_case_spec *spec, char *err, size_t err_size)
{
    char case_path[RENDER_PATH_MAX];
    char manifest_path[RENDER_PATH_MAX];
    struct stat st;
    size_t entries = 0;

    if (synth_render_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
        return -1;
    }
    if (stat(case_path, &st) != 0) {
        if (errno == ENOENT) {
            return 0;
        }
        synth_render_set_error(err, err_size, "cannot inspect existing path '%s' (errno %d)", case_path, errno);
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        synth_render_set_error(err, err_size, "refusing to overwrite: '%s' exists and is not a directory", case_path);
        return -1;
    }
    if (synth_render_join_path(manifest_path, sizeof(manifest_path), case_path, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    if (stat(manifest_path, &st) == 0) {
        if (!S_ISREG(st.st_mode) || !file_has_generator_marker(manifest_path)) {
            synth_render_set_error(
                err, err_size,
                "refusing to overwrite existing non-synth_render case directory '%s' (manifest lacks generator marker)",
                case_path);
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT) {
        synth_render_set_error(err, err_size, "cannot inspect existing manifest '%s' (errno %d)", manifest_path, errno);
        return -1;
    }
    if (count_dir_entries(case_path, &entries, err, err_size) != 0) {
        return -1;
    }
    if (entries != 0) {
        synth_render_set_error(
            err, err_size, "refusing to overwrite non-empty directory '%s' that is not isp_eval_synth_render output",
            case_path);
        return -1;
    }
    return 0;
}

static int normalize_out_dir(const char *out_dir, char *root, size_t cap, char *err, size_t err_size)
{
    size_t len;
    int written;

    if (out_dir == NULL || out_dir[0] == '\0') {
        synth_render_set_error(err, err_size, "output directory is required");
        return -1;
    }
    written = snprintf(root, cap, "%s", out_dir);
    if (written < 0 || (size_t)written >= cap) {
        synth_render_set_error(err, err_size, "output directory path is too long (limit %u bytes)", (unsigned)cap);
        return -1;
    }
    len = strlen(root);
    while (len > 1u && (root[len - 1u] == '/' || root[len - 1u] == '\\')) {
        if (len == 3u && root[1] == ':') {
            break;
        }
        root[--len] = '\0';
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Manifest writer                                                           */
/* ------------------------------------------------------------------------- */

static const char *variant_label(render_variant variant)
{
    switch (variant) {
    case RENDER_VARIANT_POSITIVE:
        return "positive";
    case RENDER_VARIANT_SIDE_EFFECT:
        return "side_effect_counterexample";
    case RENDER_VARIANT_NOCHANGE:
        return "nochange_counterexample";
    default:
        return "unknown";
    }
}

static int emitf(FILE *file, const char *fmt, ...)
{
    va_list args;
    int rc;

    va_start(args, fmt);
    rc = vfprintf(file, fmt, args);
    va_end(args);
    return rc < 0 ? -1 : 0;
}

static int emit_nv12_source_section(FILE *file, const char *section, const char *path, uint32_t frames)
{
    if (emitf(file, "\n[%s]\n", section) != 0 || emitf(file, "path = %s\n", path) != 0 ||
        emitf(file, "format = nv12\n") != 0 || emitf(file, "width = %u\n", (unsigned)RENDER_W) != 0 ||
        emitf(file, "height = %u\n", (unsigned)RENDER_H) != 0 || emitf(file, "frames = %u\n", (unsigned)frames) != 0 ||
        emitf(file, "stride_y = %u\n", (unsigned)RENDER_W) != 0 ||
        emitf(file, "stride_uv = %u\n", (unsigned)RENDER_W) != 0 || emitf(file, "range = limited\n") != 0 ||
        emitf(file, "matrix = bt709\n") != 0) {
        return -1;
    }
    return 0;
}

static int emit_ref_section(FILE *file, const render_ref_spec *ref)
{
    if (emitf(file, "\n[ref.%s]\n", ref->kind) != 0 || emitf(file, "valid = yes\n") != 0 ||
        emitf(file, "path = %s\n", ref->path) != 0 || emitf(file, "format = ppm\n") != 0 ||
        emitf(file, "width = %u\n", (unsigned)RENDER_W) != 0 ||
        emitf(file, "height = %u\n", (unsigned)RENDER_H) != 0 || emitf(file, "frames = 1\n") != 0) {
        return -1;
    }
    if (ref->is_chart) {
        if (emitf(file, "chart_cols = %u\n", (unsigned)ref->chart_cols) != 0 ||
            emitf(file, "chart_rows = %u\n", (unsigned)ref->chart_rows) != 0 ||
            emitf(file, "chart_inset = %u\n", (unsigned)ref->chart_inset) != 0) {
            return -1;
        }
    }
    return 0;
}

static int write_manifest(const char *case_dir, const render_case_spec *spec, char *err, size_t err_size)
{
    char manifest_path[RENDER_PATH_MAX];
    FILE *file;
    size_t i;
    int failed = 0;

    if (synth_render_join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    file = fopen(manifest_path, "wb");
    if (file == NULL) {
        synth_render_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", manifest_path, errno);
        return -1;
    }
    if (emitf(file, "%s %s (synthetic self-check; not real ISP output)\n", ISP_EVAL_SYNTH_RENDER_MARKER,
              ISP_EVAL_SYNTH_RENDER_VERSION) != 0 ||
        emitf(file, "# variant: %s\n", variant_label(spec->variant)) != 0 ||
        emitf(file, "# expected_verdict: %s\n", spec->expected_verdict) != 0 ||
        emitf(file, "\n[manifest]\n") != 0 || emitf(file, "schema = 1\n") != 0 ||
        emitf(file, "provenance = synthetic_selfcheck\n") != 0 ||
        emitf(file, "case_id = %s\n", spec->case_id) != 0 || emitf(file, "\n[case]\n") != 0 ||
        emitf(file, "module = %s\n", spec->module) != 0 || emitf(file, "scene = %s\n", spec->scene) != 0 ||
        emitf(file, "source_id = isp-eval-synth-render/%s/%s\n", ISP_EVAL_SYNTH_RENDER_VERSION, spec->case_id) != 0 ||
        emitf(file, "source_frames = %s\n", spec->source_frames) != 0 ||
        emitf(file, "exposure_group = %s\n", spec->exposure_group) != 0 ||
        emitf(file, "arm_a_config = %s\n", spec->arm_a_config) != 0 ||
        emitf(file, "arm_b_config = %s\n", spec->arm_b_config) != 0 ||
        emitf(file, "switch_confirmed = yes\n") != 0 ||
        emitf(file, "start_frame = %u\n", (unsigned)spec->start_frame) != 0 ||
        emitf(file, "frame_count = %u\n", (unsigned)spec->frame_count) != 0 ||
        emitf(file, "warmup_frames = %u\n", (unsigned)spec->warmup_frames) != 0 ||
        emitf(file, "description = %s\n", spec->description) != 0) {
        failed = 1;
    }
    if (!failed && (emit_nv12_source_section(file, "arm_a", "media/off.nv12", spec->frames) != 0 ||
                    emit_nv12_source_section(file, "arm_b", "media/on.nv12", spec->frames) != 0)) {
        failed = 1;
    }
    if (!failed) {
        for (i = 0; i < spec->ref_count; ++i) {
            if (emit_ref_section(file, &spec->refs[i]) != 0) {
                failed = 1;
                break;
            }
        }
    }
    if (!failed) {
        for (i = 0; i < spec->roi_count; ++i) {
            const render_roi_spec *roi = &spec->rois[i];
            if (emitf(file, "\n[roi.%s]\n", roi->name) != 0 ||
                emitf(file, "x = %u\n", (unsigned)roi->x) != 0 ||
                emitf(file, "y = %u\n", (unsigned)roi->y) != 0 ||
                emitf(file, "width = %u\n", (unsigned)roi->width) != 0 ||
                emitf(file, "height = %u\n", (unsigned)roi->height) != 0 ||
                emitf(file, "role = %s\n", roi->role) != 0) {
                failed = 1;
                break;
            }
        }
    }
    if (!failed && ferror(file)) {
        failed = 1;
    }
    if (fclose(file) != 0 && !failed) {
        failed = 1;
    }
    if (failed) {
        synth_render_set_error(err, err_size, "failed to write manifest '%s'", manifest_path);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

size_t isp_eval_synth_render_case_count(void)
{
    return RENDER_ARRAY_LEN(g_cases);
}

const char *isp_eval_synth_render_case_id(size_t index)
{
    if (index >= RENDER_ARRAY_LEN(g_cases)) {
        return NULL;
    }
    return g_cases[index].case_id;
}

const char *isp_eval_synth_render_version(void)
{
    return ISP_EVAL_SYNTH_RENDER_VERSION;
}

int isp_eval_synth_render_generate(const char *out_dir, char *err_buf, size_t err_buf_size)
{
    char err_local[RENDER_ERR_MAX];
    char root[RENDER_PATH_MAX];
    struct stat st;
    size_t i;
    size_t count = RENDER_ARRAY_LEN(g_cases);
    char *err = (err_buf != NULL && err_buf_size > 0) ? err_buf : err_local;
    size_t err_size = (err_buf != NULL && err_buf_size > 0) ? err_buf_size : sizeof(err_local);

    if (err_size > 0) {
        err[0] = '\0';
    }
    if (normalize_out_dir(out_dir, root, sizeof(root), err, err_size) != 0) {
        return -1;
    }
    if (stat(root, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            synth_render_set_error(err, err_size, "output path exists and is not a directory: '%s'", root);
            return -1;
        }
    } else if (errno != ENOENT) {
        synth_render_set_error(err, err_size, "cannot inspect output path '%s' (errno %d)", root, errno);
        return -1;
    }

    /* Validate every target case directory before writing anything so that
     * foreign user data is never partially overwritten. */
    for (i = 0; i < count; ++i) {
        if (preflight_case_dir(root, &g_cases[i], err, err_size) != 0) {
            return -1;
        }
    }

    if (ensure_dir_tree(root, err, err_size) != 0) {
        return -1;
    }

    for (i = 0; i < count; ++i) {
        const render_case_spec *spec = &g_cases[i];
        char case_path[RENDER_PATH_MAX];
        char media_path[RENDER_PATH_MAX];

        if (synth_render_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
            return -1;
        }
        if (ensure_dir_single(case_path, err, err_size) != 0) {
            return -1;
        }
        /* Write manifest before media so an interrupted run is still
         * recognised as our own output on the next invocation. */
        if (write_manifest(case_path, spec, err, err_size) != 0) {
            return -1;
        }
        if (synth_render_join_path(media_path, sizeof(media_path), case_path, "media", err, err_size) != 0) {
            return -1;
        }
        if (ensure_dir_single(media_path, err, err_size) != 0) {
            return -1;
        }
        if (synth_render_render_media(spec->kind, spec->variant, case_path, err, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}
