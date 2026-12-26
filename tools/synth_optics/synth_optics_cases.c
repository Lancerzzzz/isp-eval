/*
 * v0.3 optics-module synthetic self-check case catalogue, manifest writer,
 * and output ownership/safety checks for isp_eval_synth_optics.
 *
 * Every generated manifest is schema 1, provenance = synthetic_selfcheck,
 * switch_confirmed = yes, single-frame NV12 limited BT.709, with relative
 * media paths. The generated media is analytic (see synth_optics_render.c);
 * no analyzer/evaluator output is consulted and no timestamps or environment
 * random seeds are used.
 */

#include "synth_optics.h"
#include "synth_optics_internal.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define OPTICS_MKDIR(path) _mkdir(path)
#else
#define OPTICS_MKDIR(path) mkdir((path), 0755)
#endif

#define OPTICS_W 96u
#define OPTICS_H 64u
#define OPTICS_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

typedef struct optics_roi_spec {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    const char *role;
} optics_roi_spec;

typedef struct optics_case_spec {
    const char *case_id;
    const char *module;
    const char *scene;
    const char *description;
    const char *source_frames;
    const char *exposure_group;
    const char *arm_a_config;
    const char *arm_b_config;
    const optics_roi_spec *rois;
    size_t roi_count;
    optics_case_kind kind;
    optics_variant variant;
    const char *expected_verdict;
} optics_case_spec;

static const optics_roi_spec rois_obc[] = {
    {"black", 8u, 8u, 40u, 48u, "primary"},
    {"shadows", 56u, 8u, 32u, 48u, "guard"},
};

/* LSC follows the ALSC five-primary centre + four-corner ROI layout. */
static const optics_roi_spec rois_lsc[] = {
    {"center", 40u, 26u, 16u, 12u, "primary"},
    {"corner_tl", 4u, 4u, 16u, 12u, "primary"},
    {"corner_tr", 76u, 4u, 16u, 12u, "primary"},
    {"corner_bl", 4u, 48u, 16u, 12u, "primary"},
    {"corner_br", 76u, 48u, 16u, 12u, "primary"},
};

static const optics_roi_spec rois_crosstalk[] = {
    {"maze", 8u, 8u, 48u, 48u, "primary"},
    {"texture", 64u, 8u, 24u, 48u, "guard"},
};

static const optics_roi_spec rois_false_color[] = {
    {"neutral_edges", 8u, 8u, 48u, 48u, "primary"},
    {"color_detail", 64u, 8u, 24u, 48u, "guard"},
};

static const optics_roi_spec rois_pfc[] = {
    {"fringe", 8u, 8u, 48u, 48u, "primary"},
    {"purple", 64u, 8u, 24u, 48u, "guard"},
};

static const optics_case_spec g_cases[] = {
    /* ------------------------------- obc --------------------------------- */
    {
        .case_id = "synthetic_obc",
        .module = "obc",
        .scene = "dark_field_lifted_black_shadows_preserved",
        .description = "synthetic self-check: lifted dark-field black level lowered near nominal black; near-black shadow steps preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:obc=off;black_level_lifted_y=40",
        .arm_b_config = "synthetic:obc=on;black_level_restored_y=18",
        .rois = rois_obc,
        .roi_count = OPTICS_ARRAY_LEN(rois_obc),
        .kind = OPTICS_KIND_OBC,
        .variant = OPTICS_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_obc_sidefx",
        .module = "obc",
        .scene = "dark_field_lifted_black_shadows_partial_loss",
        .description = "synthetic self-check: dark-field black level corrected; darkest near-black step 20 compressed to 22 locally while other shadow gradation is kept",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:obc=off;black_level_lifted_y=40",
        .arm_b_config = "synthetic:obc=on;black_level_restored_y=18;compress_darkest_shadow_step_20_to_22",
        .rois = rois_obc,
        .roi_count = OPTICS_ARRAY_LEN(rois_obc),
        .kind = OPTICS_KIND_OBC,
        .variant = OPTICS_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_obc_nochange",
        .module = "obc",
        .scene = "dark_field_lifted_black_shadows_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:obc=off;black_level_lifted_y=40",
        .arm_b_config = "synthetic:obc=off;identical_to_arm_a",
        .rois = rois_obc,
        .roi_count = OPTICS_ARRAY_LEN(rois_obc),
        .kind = OPTICS_KIND_OBC,
        .variant = OPTICS_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ------------------------------- lsc --------------------------------- */
    {
        .case_id = "synthetic_lsc",
        .module = "lsc",
        .scene = "flat_field_corner_falloff_color_cast",
        .description = "synthetic self-check: dark corner luma falloff flattened relative to center; corners stay neutral and unsaturated",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:lsc=off;corner_luma_falloff_26pct",
        .arm_b_config = "synthetic:lsc=on;corners_flat_luma_neutral_chroma",
        .rois = rois_lsc,
        .roi_count = OPTICS_ARRAY_LEN(rois_lsc),
        .kind = OPTICS_KIND_LSC,
        .variant = OPTICS_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_lsc_sidefx",
        .module = "lsc",
        .scene = "flat_field_corner_falloff_corner_color_cast",
        .description = "synthetic self-check: corner luma falloff flattened but corners gain an unsaturated chroma cast",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:lsc=off;corner_luma_falloff_26pct",
        .arm_b_config = "synthetic:lsc=on;corners_flat_luma;corner_chroma_cast_u140_v140",
        .rois = rois_lsc,
        .roi_count = OPTICS_ARRAY_LEN(rois_lsc),
        .kind = OPTICS_KIND_LSC,
        .variant = OPTICS_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_lsc_nochange",
        .module = "lsc",
        .scene = "flat_field_corner_falloff_color_cast_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:lsc=off;corner_luma_falloff_26pct",
        .arm_b_config = "synthetic:lsc=off;identical_to_arm_a",
        .rois = rois_lsc,
        .roi_count = OPTICS_ARRAY_LEN(rois_lsc),
        .kind = OPTICS_KIND_LSC,
        .variant = OPTICS_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ---------------------------- crosstalk ------------------------------ */
    {
        .case_id = "synthetic_crosstalk",
        .module = "crosstalk",
        .scene = "flat_field_maze_artifact_texture_guard",
        .description = "synthetic self-check: alternating-luma maze crosstalk pattern on a flat field removed; real guard texture preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:crosstalk=off;maze_alternating_luma_on_flat",
        .arm_b_config = "synthetic:crosstalk=on;maze_removed;texture_preserved",
        .rois = rois_crosstalk,
        .roi_count = OPTICS_ARRAY_LEN(rois_crosstalk),
        .kind = OPTICS_KIND_CROSSTALK,
        .variant = OPTICS_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_crosstalk_sidefx",
        .module = "crosstalk",
        .scene = "flat_field_maze_artifact_texture_blurred",
        .description = "synthetic self-check: maze pattern removed but over-aggressive processing blurs the real guard texture",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:crosstalk=off;maze_alternating_luma_on_flat",
        .arm_b_config = "synthetic:crosstalk=on;maze_removed;blur_guard_texture",
        .rois = rois_crosstalk,
        .roi_count = OPTICS_ARRAY_LEN(rois_crosstalk),
        .kind = OPTICS_KIND_CROSSTALK,
        .variant = OPTICS_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_crosstalk_nochange",
        .module = "crosstalk",
        .scene = "flat_field_maze_artifact_texture_guard_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:crosstalk=off;maze_alternating_luma_on_flat",
        .arm_b_config = "synthetic:crosstalk=off;identical_to_arm_a",
        .rois = rois_crosstalk,
        .roi_count = OPTICS_ARRAY_LEN(rois_crosstalk),
        .kind = OPTICS_KIND_CROSSTALK,
        .variant = OPTICS_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* --------------------------- false_color ----------------------------- */
    {
        .case_id = "synthetic_false_color",
        .module = "false_color",
        .scene = "neutral_edges_false_color_true_color_detail",
        .description = "synthetic self-check: magenta/green false color removed from a neutral black-white mesh; guard true color detail preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:false_color=off;bw_mesh_with_magenta_green_false_color",
        .arm_b_config = "synthetic:false_color=on;false_color_removed;color_detail_preserved",
        .rois = rois_false_color,
        .roi_count = OPTICS_ARRAY_LEN(rois_false_color),
        .kind = OPTICS_KIND_FALSE_COLOR,
        .variant = OPTICS_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_false_color_sidefx",
        .module = "false_color",
        .scene = "neutral_edges_false_color_color_detail_desaturated",
        .description = "synthetic self-check: neutral-edge false color removed but true guard color detail is desaturated to neutral",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:false_color=off;bw_mesh_with_magenta_green_false_color",
        .arm_b_config = "synthetic:false_color=on;false_color_removed;desaturate_guard_color_detail",
        .rois = rois_false_color,
        .roi_count = OPTICS_ARRAY_LEN(rois_false_color),
        .kind = OPTICS_KIND_FALSE_COLOR,
        .variant = OPTICS_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_false_color_nochange",
        .module = "false_color",
        .scene = "neutral_edges_false_color_true_color_detail_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:false_color=off;bw_mesh_with_magenta_green_false_color",
        .arm_b_config = "synthetic:false_color=off;identical_to_arm_a",
        .rois = rois_false_color,
        .roi_count = OPTICS_ARRAY_LEN(rois_false_color),
        .kind = OPTICS_KIND_FALSE_COLOR,
        .variant = OPTICS_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ------------------------------- pfc --------------------------------- */
    {
        .case_id = "synthetic_pfc",
        .module = "pfc",
        .scene = "high_contrast_edge_purple_fringe_purple_object",
        .description = "synthetic self-check: narrow purple fringe beside a high-contrast edge removed; real guard purple object preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:pfc=off;narrow_purple_fringe_at_bw_edge",
        .arm_b_config = "synthetic:pfc=on;fringe_removed;purple_object_preserved",
        .rois = rois_pfc,
        .roi_count = OPTICS_ARRAY_LEN(rois_pfc),
        .kind = OPTICS_KIND_PFC,
        .variant = OPTICS_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_pfc_sidefx",
        .module = "pfc",
        .scene = "high_contrast_edge_purple_fringe_purple_faded",
        .description = "synthetic self-check: purple fringe removed but the real guard purple object is desaturated/faded",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:pfc=off;narrow_purple_fringe_at_bw_edge",
        .arm_b_config = "synthetic:pfc=on;fringe_removed;fade_guard_purple_object",
        .rois = rois_pfc,
        .roi_count = OPTICS_ARRAY_LEN(rois_pfc),
        .kind = OPTICS_KIND_PFC,
        .variant = OPTICS_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_pfc_nochange",
        .module = "pfc",
        .scene = "high_contrast_edge_purple_fringe_purple_object_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:pfc=off;narrow_purple_fringe_at_bw_edge",
        .arm_b_config = "synthetic:pfc=off;identical_to_arm_a",
        .rois = rois_pfc,
        .roi_count = OPTICS_ARRAY_LEN(rois_pfc),
        .kind = OPTICS_KIND_PFC,
        .variant = OPTICS_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ------------- obc crushed (16th; retains original sidefx data) ------ */
    {
        .case_id = "synthetic_obc_crushed",
        .module = "obc",
        .scene = "dark_field_lifted_black_shadows_crushed",
        .description = "synthetic self-check: original over-aggressive sidefx; black level corrected but all near-black shadow steps clipped to black 16",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:obc=off;black_level_lifted_y=40",
        .arm_b_config = "synthetic:obc=on;black_level_restored_y=18;clip_shadows_to_black",
        .rois = rois_obc,
        .roi_count = OPTICS_ARRAY_LEN(rois_obc),
        .kind = OPTICS_KIND_OBC,
        .variant = OPTICS_VARIANT_CRUSHED,
        .expected_verdict = "worse",
    },
};

/* ------------------------------------------------------------------------- */
/* Filesystem helpers                                                        */
/* ------------------------------------------------------------------------- */

static int ensure_dir_single(const char *path, char *err, size_t err_size)
{
    struct stat st;

    if (OPTICS_MKDIR(path) == 0) {
        return 0;
    }
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return 0;
    }
    synth_optics_set_error(err, err_size, "cannot create directory '%s' (errno %d)", path, errno);
    return -1;
}

static int ensure_dir_tree(const char *path, char *err, size_t err_size)
{
    char tmp[OPTICS_PATH_MAX];
    size_t len = strlen(path);
    size_t i;

    if (len == 0 || len >= sizeof(tmp)) {
        synth_optics_set_error(err, err_size, "output path is empty or too long");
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
        synth_optics_set_error(err, err_size, "cannot list directory '%s' (errno %d)", path, errno);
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
    if (strstr(buf, ISP_EVAL_SYNTH_OPTICS_MARKER) == NULL) {
        return 0;
    }
    if (strstr(buf, "source_id = isp-eval-synth-optics/") == NULL) {
        return 0;
    }
    return 1;
}

static int preflight_case_dir(const char *root, const optics_case_spec *spec, char *err, size_t err_size)
{
    char case_path[OPTICS_PATH_MAX];
    char manifest_path[OPTICS_PATH_MAX];
    struct stat st;
    size_t entries = 0;

    if (synth_optics_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
        return -1;
    }
    if (stat(case_path, &st) != 0) {
        if (errno == ENOENT) {
            return 0;
        }
        synth_optics_set_error(err, err_size, "cannot inspect existing path '%s' (errno %d)", case_path, errno);
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        synth_optics_set_error(err, err_size, "refusing to overwrite: '%s' exists and is not a directory", case_path);
        return -1;
    }
    if (synth_optics_join_path(manifest_path, sizeof(manifest_path), case_path, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    if (stat(manifest_path, &st) == 0) {
        if (!S_ISREG(st.st_mode) || !file_has_generator_marker(manifest_path)) {
            synth_optics_set_error(
                err, err_size,
                "refusing to overwrite existing non-synth_optics case directory '%s' (manifest lacks generator marker)",
                case_path);
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT) {
        synth_optics_set_error(err, err_size, "cannot inspect existing manifest '%s' (errno %d)", manifest_path, errno);
        return -1;
    }
    if (count_dir_entries(case_path, &entries, err, err_size) != 0) {
        return -1;
    }
    if (entries != 0) {
        synth_optics_set_error(
            err, err_size, "refusing to overwrite non-empty directory '%s' that is not isp_eval_synth_optics output",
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
        synth_optics_set_error(err, err_size, "output directory is required");
        return -1;
    }
    written = snprintf(root, cap, "%s", out_dir);
    if (written < 0 || (size_t)written >= cap) {
        synth_optics_set_error(err, err_size, "output directory path is too long (limit %u bytes)", (unsigned)cap);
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

static const char *variant_label(optics_variant variant)
{
    switch (variant) {
    case OPTICS_VARIANT_POSITIVE:
        return "positive";
    case OPTICS_VARIANT_SIDE_EFFECT:
    case OPTICS_VARIANT_CRUSHED:
        return "side_effect_counterexample";
    case OPTICS_VARIANT_NOCHANGE:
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

static int emit_source_section(FILE *file, const char *section, const char *path)
{
    if (emitf(file, "\n[%s]\n", section) != 0 || emitf(file, "path = %s\n", path) != 0 ||
        emitf(file, "format = nv12\n") != 0 || emitf(file, "width = %u\n", (unsigned)OPTICS_W) != 0 ||
        emitf(file, "height = %u\n", (unsigned)OPTICS_H) != 0 || emitf(file, "frames = 1\n") != 0 ||
        emitf(file, "stride_y = %u\n", (unsigned)OPTICS_W) != 0 ||
        emitf(file, "stride_uv = %u\n", (unsigned)OPTICS_W) != 0 || emitf(file, "range = limited\n") != 0 ||
        emitf(file, "matrix = bt709\n") != 0) {
        return -1;
    }
    return 0;
}

static int write_manifest(const char *case_dir, const optics_case_spec *spec, char *err, size_t err_size)
{
    char manifest_path[OPTICS_PATH_MAX];
    FILE *file;
    size_t i;
    int failed = 0;

    if (synth_optics_join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    file = fopen(manifest_path, "wb");
    if (file == NULL) {
        synth_optics_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", manifest_path, errno);
        return -1;
    }
    if (emitf(file, "%s %s (synthetic self-check; not real ISP output)\n", ISP_EVAL_SYNTH_OPTICS_MARKER,
              ISP_EVAL_SYNTH_OPTICS_VERSION) != 0 ||
        emitf(file, "# variant: %s\n", variant_label(spec->variant)) != 0 ||
        emitf(file, "# expected_verdict: %s\n", spec->expected_verdict) != 0 ||
        emitf(file, "\n[manifest]\n") != 0 || emitf(file, "schema = 1\n") != 0 ||
        emitf(file, "provenance = synthetic_selfcheck\n") != 0 ||
        emitf(file, "case_id = %s\n", spec->case_id) != 0 || emitf(file, "\n[case]\n") != 0 ||
        emitf(file, "module = %s\n", spec->module) != 0 || emitf(file, "scene = %s\n", spec->scene) != 0 ||
        emitf(file, "source_id = isp-eval-synth-optics/%s/%s\n", ISP_EVAL_SYNTH_OPTICS_VERSION, spec->case_id) != 0 ||
        emitf(file, "source_frames = %s\n", spec->source_frames) != 0 ||
        emitf(file, "exposure_group = %s\n", spec->exposure_group) != 0 ||
        emitf(file, "arm_a_config = %s\n", spec->arm_a_config) != 0 ||
        emitf(file, "arm_b_config = %s\n", spec->arm_b_config) != 0 ||
        emitf(file, "switch_confirmed = yes\n") != 0 || emitf(file, "start_frame = 0\n") != 0 ||
        emitf(file, "frame_count = 1\n") != 0 || emitf(file, "warmup_frames = 0\n") != 0 ||
        emitf(file, "description = %s\n", spec->description) != 0) {
        failed = 1;
    }
    if (!failed && (emit_source_section(file, "arm_a", "media/off.nv12") != 0 ||
                    emit_source_section(file, "arm_b", "media/on.nv12") != 0)) {
        failed = 1;
    }
    if (!failed) {
        for (i = 0; i < spec->roi_count; ++i) {
            const optics_roi_spec *roi = &spec->rois[i];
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
        synth_optics_set_error(err, err_size, "failed to write manifest '%s'", manifest_path);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

size_t isp_eval_synth_optics_case_count(void)
{
    return OPTICS_ARRAY_LEN(g_cases);
}

const char *isp_eval_synth_optics_case_id(size_t index)
{
    if (index >= OPTICS_ARRAY_LEN(g_cases)) {
        return NULL;
    }
    return g_cases[index].case_id;
}

const char *isp_eval_synth_optics_version(void)
{
    return ISP_EVAL_SYNTH_OPTICS_VERSION;
}

int isp_eval_synth_optics_generate(const char *out_dir, char *err_buf, size_t err_buf_size)
{
    char err_local[OPTICS_ERR_MAX];
    char root[OPTICS_PATH_MAX];
    struct stat st;
    size_t i;
    size_t count = OPTICS_ARRAY_LEN(g_cases);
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
            synth_optics_set_error(err, err_size, "output path exists and is not a directory: '%s'", root);
            return -1;
        }
    } else if (errno != ENOENT) {
        synth_optics_set_error(err, err_size, "cannot inspect output path '%s' (errno %d)", root, errno);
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
        const optics_case_spec *spec = &g_cases[i];
        char case_path[OPTICS_PATH_MAX];
        char media_path[OPTICS_PATH_MAX];

        if (synth_optics_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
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
        if (synth_optics_join_path(media_path, sizeof(media_path), case_path, "media", err, err_size) != 0) {
            return -1;
        }
        if (ensure_dir_single(media_path, err, err_size) != 0) {
            return -1;
        }
        if (synth_optics_render_media(spec->kind, spec->variant, case_path, err, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}
