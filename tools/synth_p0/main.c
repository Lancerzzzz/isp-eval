#include "output.h"
#include "scenes.h"

#include <string.h>

static void usage(FILE *out)
{
    (void)fprintf(out,
                  "Usage: isp_eval_synth_p0 --out <existing-empty-dir>\n"
                  "          [--module all|false_color_chart|luma_nr_multiframe|chroma_nr_multiframe]\n"
                  "          [--variant all|benefit|cost|identity]\n"
                  "\n"
                  "Writes <dir>/p0/<module>_<variant>/{arm_a.nv12,arm_b.nv12,case.ini}.\n"
                  "Both selectors default to all (nine synthetic_selfcheck inputs, not real ISP evidence).\n"
                  "Generation does not check which evaluators are linked into isp_eval.\n"
                  "In the v0.8.0 two-module build, false_color_chart and luma_nr_multiframe can run six cases.\n"
                  "The three chroma_nr_multiframe cases are preparation only in that build; run needs its library.\n"
                  "The existing single-frame chroma_nr evaluator is separate and remains available in a full build.\n"
                  "Files are created exclusively; no existing output is replaced.\n");
}

static bool write_source(FILE *file, const char *arm, unsigned frames)
{
    return fprintf(file,
                   "\n[%s]\n"
                   "path = %s.nv12\nformat = nv12\nwidth = %u\nheight = %u\nframes = %u\n"
                   "stride_y = %u\nstride_uv = %u\nrange = limited\nmatrix = bt709\n",
                   arm, arm, P0_WIDTH, P0_HEIGHT, frames, P0_WIDTH, P0_WIDTH) >= 0;
}

static bool write_manifest(const char *path, const p0_scene *scene, p0_variant variant, const char *id)
{
    FILE *file = p0_create_file(path);
    bool ok;
    size_t i;

    if (file == NULL) {
        return false;
    }
    ok = fprintf(file,
                 "[manifest]\n"
                 "schema = 1\nprovenance = synthetic_selfcheck\ncase_id = %s\n"
                 "\n[case]\n"
                 "module = %s\nscene = %s\nsource_id = p0-original-v1-%s\n"
                 "source_frames = synthetic matched scene indices 0..%u\n"
                 "exposure_group = fixed_synthetic\narm_a_config = %s\narm_b_config = %s\n"
                 "switch_confirmed = yes\nstart_frame = 0\nframe_count = %u\nwarmup_frames = 0\n"
                 "description = Original synthetic construction; not measured ISP performance.\n",
                 id, scene->module, scene->scene, scene->module, scene->frames - 1u,
                 scene->baseline, scene->candidate[variant], scene->frames) >= 0;
    if (scene->frames > 1u) {
        ok = ok && fputs("static_scene_confirmed = yes\n", file) >= 0;
    }
    ok = ok && write_source(file, "arm_a", scene->frames) && write_source(file, "arm_b", scene->frames);
    for (i = 0; ok && i < scene->roi_count; ++i) {
        const p0_roi *r = &scene->rois[i];

        ok = fprintf(file,
                     "\n[roi.%s]\nx = %u\ny = %u\nwidth = %u\nheight = %u\nrole = %s\n",
                     r->name, r->x, r->y, r->width, r->height, r->primary ? "primary" : "guard") >= 0;
    }
    return fclose(file) == 0 && ok;
}

static bool write_frames(const char *path_a, const char *path_b, p0_scene_id scene, p0_variant variant)
{
    uint8_t frame[P0_FRAME_BYTES];
    p0_noise a_noise;
    p0_noise b_noise;
    FILE *a = p0_create_file(path_a);
    FILE *b;
    bool ok = true;
    unsigned i;

    if (a == NULL) {
        return false;
    }
    b = p0_create_file(path_b);
    if (b == NULL) {
        (void)fclose(a);
        return false;
    }
    p0_noise_reset(&a_noise, scene, false);
    p0_noise_reset(&b_noise, scene, true);
    for (i = 0; ok && i < p0_scenes[scene].frames; ++i) {
        p0_render(frame, scene, variant, false, &a_noise);
        ok = fwrite(frame, 1u, sizeof(frame), a) == sizeof(frame);
        if (ok) {
            if (variant != P0_IDENTITY) {
                p0_render(frame, scene, variant, true, &b_noise);
            }
            ok = fwrite(frame, 1u, sizeof(frame), b) == sizeof(frame);
        }
    }
    if (fclose(a) != 0) {
        ok = false;
    }
    return fclose(b) == 0 && ok;
}

static bool write_case(const char *root, p0_scene_id scene, p0_variant variant)
{
    const p0_scene *spec = &p0_scenes[scene];
    char id[64];
    char dir[P0_PATH_CAP], a[P0_PATH_CAP], b[P0_PATH_CAP], manifest[P0_PATH_CAP];
    int n = snprintf(id, sizeof(id), "%s_%s", spec->module, p0_variant_names[variant]);

    if (n < 0 || (size_t)n >= sizeof(id) || !p0_join(dir, root, id) || !p0_join(a, dir, "arm_a.nv12") ||
        !p0_join(b, dir, "arm_b.nv12") || !p0_join(manifest, dir, "case.ini")) {
        (void)fprintf(stderr, "isp_eval_synth_p0: output path is too long\n");
        return false;
    }
    if (!p0_make_directory(dir) || !write_frames(a, b, scene, variant) ||
        !write_manifest(manifest, spec, variant, id)) {
        (void)fprintf(stderr, "isp_eval_synth_p0: could not create complete case '%s'; use a fresh empty directory\n",
                      id);
        return false;
    }
    return true;
}

static int parse_module(const char *token)
{
    int i;
    for (i = 0; i < P0_SCENE_COUNT; ++i) {
        if (strcmp(token, p0_scenes[i].module) == 0) {
            return i;
        }
    }
    return strcmp(token, "all") == 0 ? -1 : -2;
}

static int parse_variant(const char *token)
{
    int i;
    for (i = 0; i < P0_VARIANT_COUNT; ++i) {
        if (strcmp(token, p0_variant_names[i]) == 0) {
            return i;
        }
    }
    return strcmp(token, "all") == 0 ? -1 : -2;
}

int main(int argc, char **argv)
{
    const char *out = NULL;
    int module = -1;
    int variant = -1;
    bool seen_module = false;
    bool seen_variant = false;
    char root[P0_PATH_CAP];
    unsigned count = 0;
    int i, j;

    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        usage(stdout);
        return 0;
    }
    for (i = 1; i < argc; ++i) {
        const char *arg = argv[i];

        if (i + 1 < argc && strcmp(arg, "--out") == 0 && out == NULL && argv[i + 1][0] != '\0') {
            out = argv[++i];
        } else if (i + 1 < argc && strcmp(arg, "--module") == 0 && !seen_module) {
            module = parse_module(argv[++i]);
            seen_module = true;
        } else if (i + 1 < argc && strcmp(arg, "--variant") == 0 && !seen_variant) {
            variant = parse_variant(argv[++i]);
            seen_variant = true;
        } else {
            (void)fprintf(stderr, "isp_eval_synth_p0: unknown, duplicate or incomplete option '%s'\n", arg);
            usage(stderr);
            return 2;
        }
    }
    if (out == NULL || module == -2 || variant == -2) {
        (void)fprintf(stderr, "isp_eval_synth_p0: missing --out or invalid selector\n");
        usage(stderr);
        return 2;
    }
    /* Atomically reserve one common subdirectory, even for a single selected case. */
    if (!p0_join(root, out, "p0") || !p0_empty_directory(out) || !p0_make_directory(root)) {
        (void)fprintf(stderr, "isp_eval_synth_p0: --out must be an accessible, existing empty directory: '%s'\n", out);
        return 1;
    }
    for (i = 0; i < P0_SCENE_COUNT; ++i) {
        for (j = 0; (module < 0 || i == module) && j < P0_VARIANT_COUNT; ++j) {
            if (variant < 0 || j == variant) {
                if (!write_case(root, (p0_scene_id)i, (p0_variant)j)) {
                    return 1;
                }
                ++count;
            }
        }
    }
    (void)printf("isp_eval_synth_p0: wrote %u case(s) to %s (synthetic_selfcheck, not real ISP output)\n", count, root);
    return 0;
}
