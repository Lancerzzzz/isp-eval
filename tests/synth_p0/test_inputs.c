#include "isp_eval/manifest.h"
#include "isp_eval/p0.h"

#include <stdio.h>
#include <string.h>

enum { W = 96, H = 64, Y_BYTES = W * H, UV_BYTES = W * (H / 2) };

static bool packed_view(const isp_eval_frame_view *view)
{
    return view->format == ISP_EVAL_PIX_NV12 && view->width == W && view->height == H &&
           view->stride[0] == W && view->stride[1] == W &&
           view->range == ISP_EVAL_RANGE_LIMITED && view->matrix == ISP_EVAL_MATRIX_BT709;
}

static uint64_t fingerprint(const isp_eval_frame_view *view)
{
    uint64_t key = UINT64_C(14695981039346656037);
    const size_t bytes[] = {Y_BYTES, UV_BYTES};
    size_t plane;
    size_t i;

    for (plane = 0; plane < 2; ++plane) {
        for (i = 0; i < bytes[plane]; ++i) {
            key = (key ^ view->data[plane][i]) * UINT64_C(1099511628211);
        }
    }
    return key;
}

static bool verify_case(const char *root, isp_eval_module module, const char *variant)
{
    const char *token = isp_eval_module_name(module);
    unsigned frames = isp_eval_p0_is_temporal(module) ? ISP_EVAL_P0_MAX_NR_FRAMES : 1u;
    bool identity = strcmp(variant, "identity") == 0;
    isp_eval_manifest manifest;
    isp_eval_eval_input input = {0};
    isp_eval_p0_layout layout;
    isp_eval_p0_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error err;
    isp_eval_status rc;
    uint64_t hashes[2][ISP_EVAL_P0_MAX_NR_FRAMES];
    char name[ISP_EVAL_NAME_MAX];
    char path[ISP_EVAL_PATH_MAX];
    bool ok = false;
    unsigned i = 0;
    int n = snprintf(name, sizeof(name), "%s_%s", token, variant);

    if (n < 0 || (size_t)n >= sizeof(name)) {
        return false;
    }
    n = snprintf(path, sizeof(path), "%s/%s/case.ini", root, name);
    if (n < 0 || (size_t)n >= sizeof(path)) {
        (void)fprintf(stderr, "%s: manifest path too long\n", name);
        return false;
    }
    isp_eval_error_clear(&err);
    if (isp_eval_manifest_load_file(path, &manifest, &err) != ISP_EVAL_OK ||
        isp_eval_p0_check_file_budget(&manifest, &err) != ISP_EVAL_OK) {
        goto done;
    }
    if (manifest.schema_version != 1 || manifest.module != module || strcmp(manifest.case_id, name) != 0 ||
        manifest.provenance != ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK || !manifest.switch_confirmed ||
        manifest.static_scene_confirmed != isp_eval_p0_is_temporal(module) ||
        manifest.start_frame != 0 || manifest.warmup_frames != 0 || manifest.frame_count != frames ||
        manifest.arm_a.frames != frames || manifest.arm_b.frames != frames) {
        (void)isp_eval_error_set(&err, ISP_EVAL_ERR_MISMATCH, "unexpected case declarations");
        goto done;
    }
    input.manifest = &manifest;
    if (isp_eval_file_source_open(&manifest.arm_a, &input.arm_a, &err) != ISP_EVAL_OK ||
        isp_eval_file_source_open(&manifest.arm_b, &input.arm_b, &err) != ISP_EVAL_OK ||
        isp_eval_p0_open(&input, module, &layout, &reader, &err) != ISP_EVAL_OK) {
        goto done;
    }
    if (layout.count != (frames == 1u ? 4u : 3u)) {
        (void)isp_eval_error_set(&err, ISP_EVAL_ERR_MISMATCH, "unexpected ROI count");
        goto done;
    }
    while ((rc = isp_eval_p0_next(&reader, &pair, &err)) == ISP_EVAL_OK) {
        bool equal;
        unsigned j;

        if (i >= frames || pair.frame_index != i || pair.is_warmup ||
            !packed_view(&pair.a) || !packed_view(&pair.b)) {
            (void)isp_eval_error_set(&err, ISP_EVAL_ERR_MISMATCH, "unexpected layout or pair index");
            goto done;
        }
        equal = memcmp(pair.a.data[0], pair.b.data[0], Y_BYTES) == 0 &&
                memcmp(pair.a.data[1], pair.b.data[1], UV_BYTES) == 0;
        if (equal != identity) {
            (void)isp_eval_error_set(&err, ISP_EVAL_ERR_MISMATCH, "unexpected per-pair A/B equality");
            goto done;
        }
        hashes[0][i] = fingerprint(&pair.a);
        hashes[1][i] = fingerprint(&pair.b);
        for (j = 0; j < i; ++j) {
            if (hashes[0][i] == hashes[0][j] || hashes[1][i] == hashes[1][j]) {
                (void)isp_eval_error_set(&err, ISP_EVAL_ERR_MISMATCH, "repeated frame fingerprint within an arm");
                goto done;
            }
        }
        ++i;
    }
    if (rc == ISP_EVAL_EOF && i != frames) {
        (void)isp_eval_error_set(&err, ISP_EVAL_ERR_MISMATCH, "unexpected pair count");
    }
    ok = rc == ISP_EVAL_EOF && i == frames;
done:
    isp_eval_source_close(input.arm_a);
    isp_eval_source_close(input.arm_b);
    if (!ok) {
        (void)fprintf(stderr, "%s: %s\n", name, err.message);
    }
    return ok;
}

int main(int argc, char **argv)
{
    const isp_eval_module modules[] = {ISP_EVAL_MODULE_FALSE_COLOR_CHART, ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME,
                                       ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME};
    const char *const variants[] = {"benefit", "cost", "identity"};
    size_t i;
    size_t j;

    if (argc != 2) {
        (void)fprintf(stderr, "usage: %s <generated p0 directory>\n", argv[0]);
        return 2;
    }
    for (i = 0; i < sizeof(modules) / sizeof(modules[0]); ++i) {
        for (j = 0; j < sizeof(variants) / sizeof(variants[0]); ++j) {
            if (!verify_case(argv[1], modules[i], variants[j])) {
                return 1;
            }
        }
    }
    return 0;
}
