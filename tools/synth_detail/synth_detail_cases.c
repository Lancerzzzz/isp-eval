/*
 * v0.2 detail-module synthetic self-check case catalogue, manifest writer,
 * and output ownership/safety checks for isp_eval_synth_detail.
 *
 * Every generated manifest is schema 1, provenance = synthetic_selfcheck,
 * switch_confirmed = yes, single-frame NV12 limited BT.709, with relative
 * media paths. The generated media is analytic (see synth_detail_render.c);
 * no analyzer/evaluator output is consulted and no timestamps or environment
 * random seeds are used.
 */

#include "synth_detail.h"
#include "synth_detail_internal.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define DETAIL_MKDIR(path) _mkdir(path)
#else
#define DETAIL_MKDIR(path) mkdir((path), 0755)
#endif

#define DETAIL_W 96u
#define DETAIL_H 64u
#define DETAIL_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

typedef struct detail_roi_spec {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    const char *role;
} detail_roi_spec;

typedef struct detail_case_spec {
    const char *case_id;
    const char *module;
    const char *scene;
    const char *description;
    const char *source_frames;
    const char *exposure_group;
    const char *arm_a_config;
    const char *arm_b_config;
    const detail_roi_spec *rois;
    size_t roi_count;
    detail_case_kind kind;
    detail_variant variant;
    const char *expected_verdict;
} detail_case_spec;

static const detail_roi_spec rois_luma_nr[] = {
    {"flat", 8u, 8u, 40u, 48u, "primary"},
    {"fine_lines", 56u, 8u, 32u, 48u, "guard"},
};

static const detail_roi_spec rois_chroma_nr[] = {
    {"chroma_flat", 8u, 8u, 40u, 48u, "primary"},
    {"color_edges", 56u, 8u, 32u, 48u, "guard"},
};

static const detail_roi_spec rois_sharpness[] = {
    {"edge", 40u, 8u, 16u, 48u, "primary"},
    {"flat", 56u, 8u, 32u, 48u, "guard"},
};

static const detail_roi_spec rois_dpc[] = {
    {"defects", 8u, 8u, 48u, 48u, "primary"},
    {"detail", 64u, 8u, 24u, 48u, "guard"},
};

static const detail_roi_spec rois_despike[] = {
    {"spikes", 8u, 8u, 48u, 48u, "primary"},
    {"highlights", 64u, 8u, 24u, 48u, "guard"},
};

static const detail_case_spec g_cases[] = {
    /* ---------------------------- luma_nr -------------------------------- */
    {
        .case_id = "synthetic_luma_nr",
        .module = "luma_nr",
        .scene = "gray_flat_noise_fine_lines",
        .description = "synthetic self-check: gray flat luma noise reduced; fine-line guard texture preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:luma_nr=off;flat_noise=strong",
        .arm_b_config = "synthetic:luma_nr=on;spatial_denoise=gentle",
        .rois = rois_luma_nr,
        .roi_count = DETAIL_ARRAY_LEN(rois_luma_nr),
        .kind = DETAIL_KIND_LUMA_NR,
        .variant = DETAIL_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_luma_nr_sidefx",
        .module = "luma_nr",
        .scene = "gray_flat_noise_fine_lines_lost",
        .description = "synthetic self-check: gray flat luma noise reduced; guard fine lines over-smoothed away",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:luma_nr=off;flat_noise=strong",
        .arm_b_config = "synthetic:luma_nr=on;spatial_denoise=over_smooth_guard",
        .rois = rois_luma_nr,
        .roi_count = DETAIL_ARRAY_LEN(rois_luma_nr),
        .kind = DETAIL_KIND_LUMA_NR,
        .variant = DETAIL_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_luma_nr_nochange",
        .module = "luma_nr",
        .scene = "gray_flat_noise_fine_lines_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:luma_nr=off;flat_noise=strong",
        .arm_b_config = "synthetic:luma_nr=off;identical_to_arm_a",
        .rois = rois_luma_nr,
        .roi_count = DETAIL_ARRAY_LEN(rois_luma_nr),
        .kind = DETAIL_KIND_LUMA_NR,
        .variant = DETAIL_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* --------------------------- chroma_nr ------------------------------- */
    {
        .case_id = "synthetic_chroma_nr",
        .module = "chroma_nr",
        .scene = "gray_chroma_noise_color_edges",
        .description = "synthetic self-check: gray-plane UV chroma noise reduced; saturated color edges preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:chroma_nr=off;uv_noise=strong",
        .arm_b_config = "synthetic:chroma_nr=on;chroma_denoise=gentle",
        .rois = rois_chroma_nr,
        .roi_count = DETAIL_ARRAY_LEN(rois_chroma_nr),
        .kind = DETAIL_KIND_CHROMA_NR,
        .variant = DETAIL_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_chroma_nr_sidefx",
        .module = "chroma_nr",
        .scene = "gray_chroma_noise_color_edges_erased",
        .description = "synthetic self-check: UV chroma noise reduced; guard color edges desaturated away",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:chroma_nr=off;uv_noise=strong",
        .arm_b_config = "synthetic:chroma_nr=on;chroma_denoise=desaturate_guard",
        .rois = rois_chroma_nr,
        .roi_count = DETAIL_ARRAY_LEN(rois_chroma_nr),
        .kind = DETAIL_KIND_CHROMA_NR,
        .variant = DETAIL_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_chroma_nr_nochange",
        .module = "chroma_nr",
        .scene = "gray_chroma_noise_color_edges_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:chroma_nr=off;uv_noise=strong",
        .arm_b_config = "synthetic:chroma_nr=off;identical_to_arm_a",
        .rois = rois_chroma_nr,
        .roi_count = DETAIL_ARRAY_LEN(rois_chroma_nr),
        .kind = DETAIL_KIND_CHROMA_NR,
        .variant = DETAIL_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ---------------------------- sharpness ------------------------------ */
    {
        .case_id = "synthetic_sharpness",
        .module = "sharpness",
        .scene = "vertical_step_flat_guard",
        .description = "synthetic self-check: single vertical gray step narrows from 8px ramp to 1px; flat guard clean",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:sharpness=off;wide_soft_edge=8px",
        .arm_b_config = "synthetic:sharpness=on;edge=1px;no_overshoot",
        .rois = rois_sharpness,
        .roi_count = DETAIL_ARRAY_LEN(rois_sharpness),
        .kind = DETAIL_KIND_SHARPNESS,
        .variant = DETAIL_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_sharpness_sidefx",
        .module = "sharpness",
        .scene = "vertical_step_overshoot_noise",
        .description = "synthetic self-check: vertical step narrows but guard shows overshoot halo and amplified flat noise",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:sharpness=off;wide_soft_edge=8px",
        .arm_b_config = "synthetic:sharpness=on;edge=1px;overshoot=36;flat_noise=7",
        .rois = rois_sharpness,
        .roi_count = DETAIL_ARRAY_LEN(rois_sharpness),
        .kind = DETAIL_KIND_SHARPNESS,
        .variant = DETAIL_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_sharpness_nochange",
        .module = "sharpness",
        .scene = "vertical_step_flat_guard_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:sharpness=off;wide_soft_edge=8px",
        .arm_b_config = "synthetic:sharpness=off;identical_to_arm_a",
        .rois = rois_sharpness,
        .roi_count = DETAIL_ARRAY_LEN(rois_sharpness),
        .kind = DETAIL_KIND_SHARPNESS,
        .variant = DETAIL_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ------------------------------- dpc --------------------------------- */
    {
        .case_id = "synthetic_dpc",
        .module = "dpc",
        .scene = "gray_dots_clusters_real_detail",
        .description = "synthetic self-check: bright/dark dots and small clusters corrected; real thin lines/spots preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:dpc=off;defects=dots_and_clusters",
        .arm_b_config = "synthetic:dpc=on;correct_defects=all;protect_detail",
        .rois = rois_dpc,
        .roi_count = DETAIL_ARRAY_LEN(rois_dpc),
        .kind = DETAIL_KIND_DPC,
        .variant = DETAIL_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_dpc_sidefx",
        .module = "dpc",
        .scene = "gray_dots_clusters_real_detail_erased",
        .description = "synthetic self-check: defects corrected but over-aggressive DPC erases real thin lines and bright spots",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:dpc=off;defects=dots_and_clusters",
        .arm_b_config = "synthetic:dpc=on;correct_defects=all;erase_guard_detail",
        .rois = rois_dpc,
        .roi_count = DETAIL_ARRAY_LEN(rois_dpc),
        .kind = DETAIL_KIND_DPC,
        .variant = DETAIL_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_dpc_nochange",
        .module = "dpc",
        .scene = "gray_dots_clusters_real_detail_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:dpc=off;defects=dots_and_clusters",
        .arm_b_config = "synthetic:dpc=off;identical_to_arm_a",
        .rois = rois_dpc,
        .roi_count = DETAIL_ARRAY_LEN(rois_dpc),
        .kind = DETAIL_KIND_DPC,
        .variant = DETAIL_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
    /* ----------------------------- despike ------------------------------- */
    {
        .case_id = "synthetic_despike",
        .module = "despike",
        .scene = "gray_impulses_real_highlights",
        .description = "synthetic self-check: isolated 1px abnormal impulses removed; real small bright spots preserved",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:despike=off;isolated_impulses=24",
        .arm_b_config = "synthetic:despike=on;remove_impulses=all;protect_highlights",
        .rois = rois_despike,
        .roi_count = DETAIL_ARRAY_LEN(rois_despike),
        .kind = DETAIL_KIND_DESPIKE,
        .variant = DETAIL_VARIANT_POSITIVE,
        .expected_verdict = "improved",
    },
    {
        .case_id = "synthetic_despike_sidefx",
        .module = "despike",
        .scene = "gray_impulses_real_highlights_erased",
        .description = "synthetic self-check: impulses removed but over-aggressive despike erases real small bright spots",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:despike=off;isolated_impulses=24",
        .arm_b_config = "synthetic:despike=on;remove_impulses=all;erase_guard_highlights",
        .rois = rois_despike,
        .roi_count = DETAIL_ARRAY_LEN(rois_despike),
        .kind = DETAIL_KIND_DESPIKE,
        .variant = DETAIL_VARIANT_SIDE_EFFECT,
        .expected_verdict = "improved_with_cost",
    },
    {
        .case_id = "synthetic_despike_nochange",
        .module = "despike",
        .scene = "gray_impulses_real_highlights_nochange",
        .description = "synthetic self-check: arm_b identical to arm_a; must report no significant change",
        .source_frames = "frame 0 (single)",
        .exposure_group = "single",
        .arm_a_config = "synthetic:despike=off;isolated_impulses=24",
        .arm_b_config = "synthetic:despike=off;identical_to_arm_a",
        .rois = rois_despike,
        .roi_count = DETAIL_ARRAY_LEN(rois_despike),
        .kind = DETAIL_KIND_DESPIKE,
        .variant = DETAIL_VARIANT_NOCHANGE,
        .expected_verdict = "no_significant_change",
    },
};

/* ------------------------------------------------------------------------- */
/* Filesystem helpers                                                        */
/* ------------------------------------------------------------------------- */

static int ensure_dir_single(const char *path, char *err, size_t err_size)
{
    struct stat st;

    if (DETAIL_MKDIR(path) == 0) {
        return 0;
    }
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return 0;
    }
    synth_detail_set_error(err, err_size, "cannot create directory '%s' (errno %d)", path, errno);
    return -1;
}

static int ensure_dir_tree(const char *path, char *err, size_t err_size)
{
    char tmp[DETAIL_PATH_MAX];
    size_t len = strlen(path);
    size_t i;

    if (len == 0 || len >= sizeof(tmp)) {
        synth_detail_set_error(err, err_size, "output path is empty or too long");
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
        synth_detail_set_error(err, err_size, "cannot list directory '%s' (errno %d)", path, errno);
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
    if (strstr(buf, ISP_EVAL_SYNTH_DETAIL_MARKER) == NULL) {
        return 0;
    }
    if (strstr(buf, "source_id = isp-eval-synth-detail/") == NULL) {
        return 0;
    }
    return 1;
}

static int preflight_case_dir(const char *root, const detail_case_spec *spec, char *err, size_t err_size)
{
    char case_path[DETAIL_PATH_MAX];
    char manifest_path[DETAIL_PATH_MAX];
    struct stat st;
    size_t entries = 0;

    if (synth_detail_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
        return -1;
    }
    if (stat(case_path, &st) != 0) {
        if (errno == ENOENT) {
            return 0;
        }
        synth_detail_set_error(err, err_size, "cannot inspect existing path '%s' (errno %d)", case_path, errno);
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        synth_detail_set_error(err, err_size, "refusing to overwrite: '%s' exists and is not a directory", case_path);
        return -1;
    }
    if (synth_detail_join_path(manifest_path, sizeof(manifest_path), case_path, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    if (stat(manifest_path, &st) == 0) {
        if (!S_ISREG(st.st_mode) || !file_has_generator_marker(manifest_path)) {
            synth_detail_set_error(
                err, err_size,
                "refusing to overwrite existing non-synth_detail case directory '%s' (manifest lacks generator marker)",
                case_path);
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT) {
        synth_detail_set_error(err, err_size, "cannot inspect existing manifest '%s' (errno %d)", manifest_path, errno);
        return -1;
    }
    if (count_dir_entries(case_path, &entries, err, err_size) != 0) {
        return -1;
    }
    if (entries != 0) {
        synth_detail_set_error(
            err, err_size, "refusing to overwrite non-empty directory '%s' that is not isp_eval_synth_detail output",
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
        synth_detail_set_error(err, err_size, "output directory is required");
        return -1;
    }
    written = snprintf(root, cap, "%s", out_dir);
    if (written < 0 || (size_t)written >= cap) {
        synth_detail_set_error(err, err_size, "output directory path is too long (limit %u bytes)", (unsigned)cap);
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

static const char *variant_label(detail_variant variant)
{
    switch (variant) {
    case DETAIL_VARIANT_POSITIVE:
        return "positive";
    case DETAIL_VARIANT_SIDE_EFFECT:
        return "side_effect_counterexample";
    case DETAIL_VARIANT_NOCHANGE:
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
        emitf(file, "format = nv12\n") != 0 || emitf(file, "width = %u\n", (unsigned)DETAIL_W) != 0 ||
        emitf(file, "height = %u\n", (unsigned)DETAIL_H) != 0 || emitf(file, "frames = 1\n") != 0 ||
        emitf(file, "stride_y = %u\n", (unsigned)DETAIL_W) != 0 ||
        emitf(file, "stride_uv = %u\n", (unsigned)DETAIL_W) != 0 || emitf(file, "range = limited\n") != 0 ||
        emitf(file, "matrix = bt709\n") != 0) {
        return -1;
    }
    return 0;
}

static int write_manifest(const char *case_dir, const detail_case_spec *spec, char *err, size_t err_size)
{
    char manifest_path[DETAIL_PATH_MAX];
    FILE *file;
    size_t i;
    int failed = 0;

    if (synth_detail_join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    file = fopen(manifest_path, "wb");
    if (file == NULL) {
        synth_detail_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", manifest_path, errno);
        return -1;
    }
    if (emitf(file, "%s %s (synthetic self-check; not real ISP output)\n", ISP_EVAL_SYNTH_DETAIL_MARKER,
              ISP_EVAL_SYNTH_DETAIL_VERSION) != 0 ||
        emitf(file, "# variant: %s\n", variant_label(spec->variant)) != 0 ||
        emitf(file, "# expected_verdict: %s\n", spec->expected_verdict) != 0 ||
        emitf(file, "\n[manifest]\n") != 0 || emitf(file, "schema = 1\n") != 0 ||
        emitf(file, "provenance = synthetic_selfcheck\n") != 0 ||
        emitf(file, "case_id = %s\n", spec->case_id) != 0 || emitf(file, "\n[case]\n") != 0 ||
        emitf(file, "module = %s\n", spec->module) != 0 || emitf(file, "scene = %s\n", spec->scene) != 0 ||
        emitf(file, "source_id = isp-eval-synth-detail/%s/%s\n", ISP_EVAL_SYNTH_DETAIL_VERSION, spec->case_id) != 0 ||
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
            const detail_roi_spec *roi = &spec->rois[i];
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
        synth_detail_set_error(err, err_size, "failed to write manifest '%s'", manifest_path);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

size_t isp_eval_synth_detail_case_count(void)
{
    return DETAIL_ARRAY_LEN(g_cases);
}

const char *isp_eval_synth_detail_case_id(size_t index)
{
    if (index >= DETAIL_ARRAY_LEN(g_cases)) {
        return NULL;
    }
    return g_cases[index].case_id;
}

const char *isp_eval_synth_detail_version(void)
{
    return ISP_EVAL_SYNTH_DETAIL_VERSION;
}

int isp_eval_synth_detail_generate(const char *out_dir, char *err_buf, size_t err_buf_size)
{
    char err_local[DETAIL_ERR_MAX];
    char root[DETAIL_PATH_MAX];
    struct stat st;
    size_t i;
    size_t count = DETAIL_ARRAY_LEN(g_cases);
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
            synth_detail_set_error(err, err_size, "output path exists and is not a directory: '%s'", root);
            return -1;
        }
    } else if (errno != ENOENT) {
        synth_detail_set_error(err, err_size, "cannot inspect output path '%s' (errno %d)", root, errno);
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
        const detail_case_spec *spec = &g_cases[i];
        char case_path[DETAIL_PATH_MAX];
        char media_path[DETAIL_PATH_MAX];

        if (synth_detail_join_path(case_path, sizeof(case_path), root, spec->case_id, err, err_size) != 0) {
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
        if (synth_detail_join_path(media_path, sizeof(media_path), case_path, "media", err, err_size) != 0) {
            return -1;
        }
        if (ensure_dir_single(media_path, err, err_size) != 0) {
            return -1;
        }
        if (synth_detail_render_media(spec->kind, spec->variant, case_path, err, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}
