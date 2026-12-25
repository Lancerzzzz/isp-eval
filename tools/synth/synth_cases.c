/*
 * Synthetic self-check case catalogue, manifest writer and output safety
 * checks for isp_eval_synth.
 *
 * Every generated manifest is schema 1, provenance = synthetic_selfcheck,
 * switch_confirmed = yes and uses relative paths. The generated media is
 * analytic (see synth_render.c); no analyzer output is consulted and no
 * timestamps or random seeds from the environment are used.
 */

#include "synth.h"
#include "synth_internal.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define SYNTH_MKDIR(path) _mkdir(path)
#else
#define SYNTH_MKDIR(path) mkdir((path), 0755)
#endif

typedef struct synth_roi_spec {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    const char *role;
} synth_roi_spec;

typedef struct synth_ref_spec_s {
    const char *kind;
    const char *path;
    uint32_t width;
    uint32_t height;
    int is_chart;
    uint32_t chart_cols;
    uint32_t chart_rows;
    uint32_t chart_inset;
} synth_ref_spec_s;

typedef struct synth_case_spec {
    const char *case_id;
    const char *module;
    const char *scene;
    const char *description;
    const char *source_frames;
    const char *exposure_group;
    const char *arm_a_config;
    const char *arm_b_config;
    uint32_t start_frame;
    uint32_t frame_count;
    uint32_t warmup_frames;
    const char *format;
    uint32_t width;
    uint32_t height;
    uint32_t frames;
    const char *range;
    const char *matrix;
    const char *arm_a_path;
    const char *arm_b_path;
    const synth_ref_spec_s *refs;
    size_t ref_count;
    const synth_roi_spec *rois;
    size_t roi_count;
    synth_case_kind kind;
    synth_variant variant;
    const char *expected_verdict;
} synth_case_spec;

#define SYNTH_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

static const synth_roi_spec rois_3dnr[] = {
    {"wall", 0u, 0u, 40u, 48u, "primary"},
    {"moving", 40u, 0u, 24u, 48u, "guard"},
};

static const synth_roi_spec rois_hdr[] = {
    {"bright", 8u, 8u, 48u, 24u, "primary"},
    {"dark", 8u, 36u, 80u, 22u, "primary"},
    {"halo", 56u, 8u, 24u, 24u, "guard"},
};

static const synth_roi_spec rois_wdr[] = {
    {"bright", 8u, 6u, 56u, 24u, "primary"},
    {"dark", 8u, 38u, 80u, 20u, "primary"},
    {"halo", 64u, 6u, 24u, 24u, "guard"},
};

static const synth_roi_spec rois_alsc[] = {
    {"center", 40u, 26u, 16u, 12u, "primary"},
    {"corner_tl", 4u, 4u, 16u, 12u, "primary"},
    {"corner_tr", 76u, 4u, 16u, 12u, "primary"},
    {"corner_bl", 4u, 48u, 16u, 12u, "primary"},
    {"corner_br", 76u, 48u, 16u, 12u, "primary"},
};

static const synth_roi_spec rois_ccm[] = {
    {"chart", 0u, 0u, 96u, 64u, "primary"},
};

static const synth_roi_spec rois_demosaic[] = {
    {"edges", 8u, 8u, 48u, 40u, "primary"},
    {"fine_lines", 60u, 8u, 28u, 40u, "guard"},
};

static const synth_ref_spec_s ref_ccm_chart = {
    "color_chart", "media/chart_ref.ppm", 96u, 64u, 1, 6u, 4u, 2u,
};

static const synth_ref_spec_s ref_demosaic_full_color = {
    "full_color", "media/full_color.ppm", 96u, 64u, 0, 0u, 0u, 0u,
};

static const synth_case_spec g_cases[] = {
    /* ---------------------------- 3DNR ---------------------------------- */
    {
        .case_id = "synthetic_3dnr",
        .module = "3dnr",
        .scene = "dark_wall_moving_edge",
        .description = "synthetic self-check: dark wall temporal noise reduced; moving edge guard stays ghost-free",
        .source_frames = "frames 0-5; compared 1-4",
        .exposure_group = "single",
        .arm_a_config = "synthetic:3dnr=off;temporal_noise=strong",
        .arm_b_config = "synthetic:3dnr=on;temporal_denoise=clean_motion",
        .start_frame = 1u,
        .frame_count = 4u,
        .warmup_frames = 1u,
        .format = "nv12",
        .width = 64u,
        .height = 48u,
        .frames = 6u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_3dnr,
        .roi_count = SYNTH_ARRAY_LEN(rois_3dnr),
        .kind = SYNTH_KIND_3DNR,
        .variant = SYNTH_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_3dnr_ghost",
        .module = "3dnr",
        .scene = "dark_wall_moving_edge_ghost",
        .description = "synthetic self-check: wall denoised but moving edge leaves temporal ghost trail in guard ROI",
        .source_frames = "frames 0-5; compared 1-4",
        .exposure_group = "single",
        .arm_a_config = "synthetic:3dnr=off;temporal_noise=strong",
        .arm_b_config = "synthetic:3dnr=on;temporal_denoise=over_smooth_ghost",
        .start_frame = 1u,
        .frame_count = 4u,
        .warmup_frames = 1u,
        .format = "nv12",
        .width = 64u,
        .height = 48u,
        .frames = 6u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_3dnr,
        .roi_count = SYNTH_ARRAY_LEN(rois_3dnr),
        .kind = SYNTH_KIND_3DNR,
        .variant = SYNTH_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_3dnr_nochange",
        .module = "3dnr",
        .scene = "dark_wall_moving_edge_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frames 0-5; compared 1-4",
        .exposure_group = "single",
        .arm_a_config = "synthetic:3dnr=off;temporal_noise=strong",
        .arm_b_config = "synthetic:3dnr=off;identical_to_arm_a",
        .start_frame = 1u,
        .frame_count = 4u,
        .warmup_frames = 1u,
        .format = "nv12",
        .width = 64u,
        .height = 48u,
        .frames = 6u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_3dnr,
        .roi_count = SYNTH_ARRAY_LEN(rois_3dnr),
        .kind = SYNTH_KIND_3DNR,
        .variant = SYNTH_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ----------------------------- HDR ---------------------------------- */
    {
        .case_id = "synthetic_hdr",
        .module = "hdr",
        .scene = "backlit_window_shadow",
        .description = "synthetic self-check: bright window texture recovered and dark shadow detail lifted without halo",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:hdr=off;bright_clipped_dark_crushed",
        .arm_b_config = "synthetic:hdr=on;tone_compress_texture_clean",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_hdr,
        .roi_count = SYNTH_ARRAY_LEN(rois_hdr),
        .kind = SYNTH_KIND_HDR,
        .variant = SYNTH_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_hdr_sidefx",
        .module = "hdr",
        .scene = "backlit_window_shadow_noisy_halo",
        .description = "synthetic self-check: bright/dark detail improved but dark noise and halo overshoot cost",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:hdr=off;bright_clipped_dark_crushed",
        .arm_b_config = "synthetic:hdr=on;tone_compress_noisy_halo",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_hdr,
        .roi_count = SYNTH_ARRAY_LEN(rois_hdr),
        .kind = SYNTH_KIND_HDR,
        .variant = SYNTH_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_hdr_nochange",
        .module = "hdr",
        .scene = "backlit_window_shadow_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:hdr=off;bright_clipped_dark_crushed",
        .arm_b_config = "synthetic:hdr=off;identical_to_arm_a",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_hdr,
        .roi_count = SYNTH_ARRAY_LEN(rois_hdr),
        .kind = SYNTH_KIND_HDR,
        .variant = SYNTH_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ----------------------------- WDR ---------------------------------- */
    {
        .case_id = "synthetic_wdr",
        .module = "wdr",
        .scene = "backlit_local_texture",
        .description = "synthetic self-check: backlit window and shadow local texture recovered; halo guard clean",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:wdr=off;backlight_clipped_shadow_crushed",
        .arm_b_config = "synthetic:wdr=on;local_tone_mapping_clean",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_wdr,
        .roi_count = SYNTH_ARRAY_LEN(rois_wdr),
        .kind = SYNTH_KIND_WDR,
        .variant = SYNTH_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_wdr_halo",
        .module = "wdr",
        .scene = "backlit_local_texture_halo",
        .description = "synthetic self-check: local texture recovered but bright halo ring and dark noise cost",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:wdr=off;backlight_clipped_shadow_crushed",
        .arm_b_config = "synthetic:wdr=on;local_tone_mapping_halo_noise",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_wdr,
        .roi_count = SYNTH_ARRAY_LEN(rois_wdr),
        .kind = SYNTH_KIND_WDR,
        .variant = SYNTH_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_wdr_nochange",
        .module = "wdr",
        .scene = "backlit_local_texture_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:wdr=off;backlight_clipped_shadow_crushed",
        .arm_b_config = "synthetic:wdr=off;identical_to_arm_a",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_wdr,
        .roi_count = SYNTH_ARRAY_LEN(rois_wdr),
        .kind = SYNTH_KIND_WDR,
        .variant = SYNTH_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ----------------------------- ALSC --------------------------------- */
    {
        .case_id = "synthetic_alsc",
        .module = "alsc",
        .scene = "flat_field_corner_shading",
        .description = "synthetic self-check: corner luma falloff and colour shading corrected to match center",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:alsc=off;vignette_and_color_shading",
        .arm_b_config = "synthetic:alsc=on;flat_field_corrected",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_alsc,
        .roi_count = SYNTH_ARRAY_LEN(rois_alsc),
        .kind = SYNTH_KIND_ALSC,
        .variant = SYNTH_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_alsc_overcorr",
        .module = "alsc",
        .scene = "flat_field_corner_overcorrection",
        .description = "synthetic self-check: corners over-brightened with reverse luminance deviation; unsaturated",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:alsc=off;vignette_and_color_shading",
        .arm_b_config = "synthetic:alsc=on;overcorrection_reverse_luma_unsaturated",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_alsc,
        .roi_count = SYNTH_ARRAY_LEN(rois_alsc),
        .kind = SYNTH_KIND_ALSC,
        .variant = SYNTH_VARIANT_SIDE_EFFECT,
        .expected_verdict = "worse",
    },
    {
        .case_id = "synthetic_alsc_overcorr_saturated",
        .module = "alsc",
        .scene = "flat_field_corner_saturated_overcorrection",
        .description = "synthetic self-check negative: saturated corner overcorrection must be rejected, not improved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:alsc=off;vignette_and_color_shading",
        .arm_b_config = "synthetic:alsc=on;overcorrection_saturated_invalid",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_alsc,
        .roi_count = SYNTH_ARRAY_LEN(rois_alsc),
        .kind = SYNTH_KIND_ALSC,
        .variant = SYNTH_VARIANT_UNVERIFIED_NEGATIVE,
        .expected_verdict = "unverified",
    },
    {
        .case_id = "synthetic_alsc_nochange",
        .module = "alsc",
        .scene = "flat_field_corner_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:alsc=off;vignette_and_color_shading",
        .arm_b_config = "synthetic:alsc=off;identical_to_arm_a",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "nv12",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = "limited",
        .matrix = "bt709",
        .arm_a_path = "media/off.nv12",
        .arm_b_path = "media/on.nv12",
        .refs = NULL,
        .ref_count = 0,
        .rois = rois_alsc,
        .roi_count = SYNTH_ARRAY_LEN(rois_alsc),
        .kind = SYNTH_KIND_ALSC,
        .variant = SYNTH_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ----------------------------- CCM ---------------------------------- */
    {
        .case_id = "synthetic_ccm",
        .module = "ccm",
        .scene = "color_chart_24_known",
        .description = "synthetic self-check: colour chart corrected toward known chart reference; neutrals stay neutral",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:ccm=off;desaturated_green_cast",
        .arm_b_config = "synthetic:ccm=on;near_chart_reference",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "ppm",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = NULL,
        .matrix = NULL,
        .arm_a_path = "media/off.ppm",
        .arm_b_path = "media/on.ppm",
        .refs = &ref_ccm_chart,
        .ref_count = 1u,
        .rois = rois_ccm,
        .roi_count = SYNTH_ARRAY_LEN(rois_ccm),
        .kind = SYNTH_KIND_CCM,
        .variant = SYNTH_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_ccm_neutral_cast",
        .module = "ccm",
        .scene = "color_chart_24_neutral_cast",
        .description = "synthetic self-check: colour patches closer to reference but neutral row has cast and clipping",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:ccm=off;desaturated_green_cast",
        .arm_b_config = "synthetic:ccm=on;color_fixed_neutral_cast_clip",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "ppm",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = NULL,
        .matrix = NULL,
        .arm_a_path = "media/off.ppm",
        .arm_b_path = "media/on.ppm",
        .refs = &ref_ccm_chart,
        .ref_count = 1u,
        .rois = rois_ccm,
        .roi_count = SYNTH_ARRAY_LEN(rois_ccm),
        .kind = SYNTH_KIND_CCM,
        .variant = SYNTH_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_ccm_nochange",
        .module = "ccm",
        .scene = "color_chart_24_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:ccm=off;desaturated_green_cast",
        .arm_b_config = "synthetic:ccm=off;identical_to_arm_a",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "ppm",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = NULL,
        .matrix = NULL,
        .arm_a_path = "media/off.ppm",
        .arm_b_path = "media/on.ppm",
        .refs = &ref_ccm_chart,
        .ref_count = 1u,
        .rois = rois_ccm,
        .roi_count = SYNTH_ARRAY_LEN(rois_ccm),
        .kind = SYNTH_KIND_CCM,
        .variant = SYNTH_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* --------------------------- Demosaic -------------------------------- */
    {
        .case_id = "synthetic_demosaic",
        .module = "demosaic",
        .scene = "slanted_edge_fine_lines",
        .description = "synthetic self-check: false color removed to match full-color ref; fine-line guard lossless",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:demosaic=off;false_color_zipper",
        .arm_b_config = "synthetic:demosaic=on;false_color_removed_fine_lines_lossless",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "ppm",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = NULL,
        .matrix = NULL,
        .arm_a_path = "media/off.ppm",
        .arm_b_path = "media/on.ppm",
        .refs = &ref_demosaic_full_color,
        .ref_count = 1u,
        .rois = rois_demosaic,
        .roi_count = SYNTH_ARRAY_LEN(rois_demosaic),
        .kind = SYNTH_KIND_DEMOSAIC,
        .variant = SYNTH_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_demosaic_blur",
        .module = "demosaic",
        .scene = "slanted_edge_fine_lines_blur",
        .description = "synthetic self-check: false color removed but fine-line guard blurred, real edge degradation cost",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:demosaic=off;false_color_zipper",
        .arm_b_config = "synthetic:demosaic=on;false_color_removed_blurred",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "ppm",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = NULL,
        .matrix = NULL,
        .arm_a_path = "media/off.ppm",
        .arm_b_path = "media/on.ppm",
        .refs = &ref_demosaic_full_color,
        .ref_count = 1u,
        .rois = rois_demosaic,
        .roi_count = SYNTH_ARRAY_LEN(rois_demosaic),
        .kind = SYNTH_KIND_DEMOSAIC,
        .variant = SYNTH_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_demosaic_nochange",
        .module = "demosaic",
        .scene = "slanted_edge_fine_lines_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:demosaic=off;false_color_zipper",
        .arm_b_config = "synthetic:demosaic=off;identical_to_arm_a",
        .start_frame = 0u,
        .frame_count = 1u,
        .warmup_frames = 0u,
        .format = "ppm",
        .width = 96u,
        .height = 64u,
        .frames = 1u,
        .range = NULL,
        .matrix = NULL,
        .arm_a_path = "media/off.ppm",
        .arm_b_path = "media/on.ppm",
        .refs = &ref_demosaic_full_color,
        .ref_count = 1u,
        .rois = rois_demosaic,
        .roi_count = SYNTH_ARRAY_LEN(rois_demosaic),
        .kind = SYNTH_KIND_DEMOSAIC,
        .variant = SYNTH_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
};

/* ------------------------------------------------------------------------- */
/* Public case registry                                                      */
/* ------------------------------------------------------------------------- */

size_t isp_eval_synth_case_count(void)
{
    return SYNTH_ARRAY_LEN(g_cases);
}

const char *isp_eval_synth_case_id(size_t index)
{
    if (index >= SYNTH_ARRAY_LEN(g_cases)) {
        return NULL;
    }
    return g_cases[index].case_id;
}

const char *isp_eval_synth_version(void)
{
    return ISP_EVAL_SYNTH_VERSION;
}

/* ------------------------------------------------------------------------- */
/* Directory helpers and safe output handling                                */
/* ------------------------------------------------------------------------- */

static int ensure_dir_single(const char *path, char *err, size_t err_size)
{
    struct stat st;

    if (stat(path, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            return 0;
        }
        synth_set_error(err, err_size, "path exists and is not a directory: '%s'", path);
        return -1;
    }
    if (SYNTH_MKDIR(path) != 0) {
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            return 0;
        }
        synth_set_error(err, err_size, "cannot create directory '%s' (errno %d)", path, errno);
        return -1;
    }
    return 0;
}

static int ensure_dir_tree(const char *path, char *err, size_t err_size)
{
    char tmp[SYNTH_PATH_MAX];
    size_t len = strlen(path);
    size_t i;

    if (len == 0 || len >= sizeof(tmp)) {
        synth_set_error(err, err_size, "output path is empty or too long");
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
        synth_set_error(err, err_size, "cannot list directory '%s' (errno %d)", path, errno);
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
    char buf[8192];
    size_t n;

    if (file == NULL) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1u, file);
    (void)fclose(file);
    buf[n] = '\0';
    if (strstr(buf, ISP_EVAL_SYNTH_MARKER) == NULL) {
        return 0;
    }
    if (strstr(buf, "source_id = isp-eval-synth/") == NULL) {
        return 0;
    }
    return 1;
}

static int preflight_case_dir(const char *root, const synth_case_spec *spec, char *err, size_t err_size)
{
    char case_path[SYNTH_PATH_MAX];
    char manifest_path[SYNTH_PATH_MAX];
    struct stat st;
    size_t entries = 0;

    if (synth_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
        return -1;
    }
    if (stat(case_path, &st) != 0) {
        if (errno == ENOENT) {
            return 0;
        }
        synth_set_error(err, err_size, "cannot inspect existing path '%s' (errno %d)", case_path, errno);
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        synth_set_error(err, err_size, "refusing to overwrite: '%s' exists and is not a directory", case_path);
        return -1;
    }
    if (synth_join_path(manifest_path, sizeof(manifest_path), case_path, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    if (stat(manifest_path, &st) == 0) {
        if (!S_ISREG(st.st_mode) || !file_has_generator_marker(manifest_path)) {
            synth_set_error(err, err_size,
                            "refusing to overwrite existing non-synth case directory '%s' (manifest lacks generator marker)",
                            case_path);
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT) {
        synth_set_error(err, err_size, "cannot inspect existing manifest '%s' (errno %d)", manifest_path, errno);
        return -1;
    }
    if (count_dir_entries(case_path, &entries, err, err_size) != 0) {
        return -1;
    }
    if (entries != 0) {
        synth_set_error(err, err_size,
                        "refusing to overwrite non-empty directory '%s' that is not isp_eval_synth output",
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
        synth_set_error(err, err_size, "output directory is required");
        return -1;
    }
    written = snprintf(root, cap, "%s", out_dir);
    if (written < 0 || (size_t)written >= cap) {
        synth_set_error(err, err_size, "output directory path is too long (limit %u bytes)", (unsigned)cap);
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

static const char *variant_label(synth_variant variant)
{
    switch (variant) {
    case SYNTH_VARIANT_POSITIVE:
        return "positive";
    case SYNTH_VARIANT_SIDE_EFFECT:
        return "side_effect_counterexample";
    case SYNTH_VARIANT_NOCHANGE:
        return "nochange_counterexample";
    case SYNTH_VARIANT_UNVERIFIED_NEGATIVE:
        return "negative_saturation_guard";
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

/* Emit one source section (arm or reference). Returns 0 on success. */
static int emit_source_section(FILE *file, const char *section, const char *path, const char *format, uint32_t width,
                               uint32_t height, uint32_t frames, const char *range, const char *matrix)
{
    if (emitf(file, "\n[%s]\n", section) != 0 || emitf(file, "path = %s\n", path) != 0 ||
        emitf(file, "format = %s\n", format) != 0 || emitf(file, "width = %u\n", (unsigned)width) != 0 ||
        emitf(file, "height = %u\n", (unsigned)height) != 0 || emitf(file, "frames = %u\n", (unsigned)frames) != 0) {
        return -1;
    }
    if (strcmp(format, "nv12") == 0) {
        if (range == NULL || matrix == NULL) {
            return -1;
        }
        if (emitf(file, "stride_y = %u\n", (unsigned)width) != 0 ||
            emitf(file, "stride_uv = %u\n", (unsigned)width) != 0 || emitf(file, "range = %s\n", range) != 0 ||
            emitf(file, "matrix = %s\n", matrix) != 0) {
            return -1;
        }
    }
    return 0;
}

static int write_manifest(const char *case_dir, const synth_case_spec *spec, char *err, size_t err_size)
{
    char manifest_path[SYNTH_PATH_MAX];
    FILE *file;
    size_t i;
    int failed = 0;

    if (synth_join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    file = fopen(manifest_path, "wb");
    if (file == NULL) {
        synth_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", manifest_path, errno);
        return -1;
    }
    if (emitf(file, "%s %s (synthetic self-check; not real ISP output)\n", ISP_EVAL_SYNTH_MARKER, ISP_EVAL_SYNTH_VERSION) != 0 ||
        emitf(file, "# variant: %s\n", variant_label(spec->variant)) != 0 ||
        emitf(file, "# expected_verdict: %s\n", spec->expected_verdict) != 0 ||
        emitf(file, "\n[manifest]\n") != 0 || emitf(file, "schema = 1\n") != 0 ||
        emitf(file, "provenance = synthetic_selfcheck\n") != 0 || emitf(file, "case_id = %s\n", spec->case_id) != 0 ||
        emitf(file, "\n[case]\n") != 0 || emitf(file, "module = %s\n", spec->module) != 0 ||
        emitf(file, "scene = %s\n", spec->scene) != 0 ||
        emitf(file, "source_id = isp-eval-synth/%s/%s\n", ISP_EVAL_SYNTH_VERSION, spec->case_id) != 0 ||
        emitf(file, "source_frames = %s\n", spec->source_frames) != 0 ||
        emitf(file, "exposure_group = %s\n", spec->exposure_group) != 0 ||
        emitf(file, "arm_a_config = %s\n", spec->arm_a_config) != 0 ||
        emitf(file, "arm_b_config = %s\n", spec->arm_b_config) != 0 ||
        emitf(file, "switch_confirmed = yes\n") != 0 || emitf(file, "start_frame = %u\n", (unsigned)spec->start_frame) != 0 ||
        emitf(file, "frame_count = %u\n", (unsigned)spec->frame_count) != 0 ||
        emitf(file, "warmup_frames = %u\n", (unsigned)spec->warmup_frames) != 0 ||
        emitf(file, "description = %s\n", spec->description) != 0) {
        failed = 1;
    }
    if (!failed &&
        (emit_source_section(file, "arm_a", spec->arm_a_path, spec->format, spec->width, spec->height, spec->frames,
                             spec->range, spec->matrix) != 0 ||
         emit_source_section(file, "arm_b", spec->arm_b_path, spec->format, spec->width, spec->height, spec->frames,
                             spec->range, spec->matrix) != 0)) {
        failed = 1;
    }
    for (i = 0; i < spec->ref_count && !failed; ++i) {
        const synth_ref_spec_s *ref = &spec->refs[i];
        char section[64];
        int n = snprintf(section, sizeof(section), "ref.%s", ref->kind);
        if (n <= 0 || (size_t)n >= sizeof(section)) {
            failed = 1;
            break;
        }
        if (emitf(file, "\n[%s]\n", section) != 0 || emitf(file, "valid = yes\n") != 0 ||
            emitf(file, "path = %s\n", ref->path) != 0 || emitf(file, "format = ppm\n") != 0 ||
            emitf(file, "width = %u\n", (unsigned)ref->width) != 0 ||
            emitf(file, "height = %u\n", (unsigned)ref->height) != 0 || emitf(file, "frames = 1\n") != 0) {
            failed = 1;
            break;
        }
        if (ref->is_chart &&
            (emitf(file, "chart_cols = %u\n", (unsigned)ref->chart_cols) != 0 ||
             emitf(file, "chart_rows = %u\n", (unsigned)ref->chart_rows) != 0 ||
             emitf(file, "chart_inset = %u\n", (unsigned)ref->chart_inset) != 0)) {
            failed = 1;
            break;
        }
    }
    if (!failed) {
        for (i = 0; i < spec->roi_count; ++i) {
            const synth_roi_spec *roi = &spec->rois[i];
            if (emitf(file, "\n[roi.%s]\n", roi->name) != 0 || emitf(file, "x = %u\n", (unsigned)roi->x) != 0 ||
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
        synth_set_error(err, err_size, "failed to write manifest '%s'", manifest_path);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Public generation entry point                                             */
/* ------------------------------------------------------------------------- */

int isp_eval_synth_generate(const char *out_dir, char *err_buf, size_t err_buf_size)
{
    char err_local[SYNTH_ERR_MAX];
    char root[SYNTH_PATH_MAX];
    struct stat st;
    size_t i;
    size_t count = SYNTH_ARRAY_LEN(g_cases);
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
            synth_set_error(err, err_size, "output path exists and is not a directory: '%s'", root);
            return -1;
        }
    } else if (errno != ENOENT) {
        synth_set_error(err, err_size, "cannot inspect output path '%s' (errno %d)", root, errno);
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
        const synth_case_spec *spec = &g_cases[i];
        char case_path[SYNTH_PATH_MAX];
        char media_path[SYNTH_PATH_MAX];

        if (synth_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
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
        if (synth_join_path(media_path, sizeof(media_path), case_path, "media", err, err_size) != 0) {
            return -1;
        }
        if (ensure_dir_single(media_path, err, err_size) != 0) {
            return -1;
        }
        if (synth_render_media(spec->kind, spec->variant, case_path, err, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}
