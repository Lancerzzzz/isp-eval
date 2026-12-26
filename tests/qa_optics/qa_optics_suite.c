#include "qa_optics_suite.h"

#include "qa_optics_expected.h"
#include "qa_optics_features.h"
#include "qa_optics_report.h"
#include "qa_optics_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct qo_case {
    char manifest_path[QO_PATH_MAX];
    char case_dir[QO_PATH_MAX];
    isp_eval_manifest manifest;
    qa_images a;
    qa_images b;
    const qa_optics_case_expect *expect;
    int loaded;
} qo_case;

static double qo_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static int close_to(double actual, double expected, double tol)
{
    return qo_abs(actual - expected) <= tol;
}

static const isp_eval_roi *find_roi(const isp_eval_manifest *m, const char *name)
{
    size_t i;
    for (i = 0; i < m->roi_count; ++i) {
        if (strcmp(m->rois[i].name, name) == 0) return &m->rois[i];
    }
    return NULL;
}

static int in_any_roi(const isp_eval_manifest *m, uint32_t x, uint32_t y)
{
    size_t i;
    for (i = 0; i < m->roi_count; ++i) {
        const isp_eval_roi *r = &m->rois[i];
        if (x >= r->x && x < r->x + r->width && y >= r->y && y < r->y + r->height) return 1;
    }
    return 0;
}

static int raw_line_exists(const char *text, const char *line)
{
    const char *p = text;
    size_t target = strlen(line);
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        if (len > 0u && p[len - 1u] == '\r') --len;
        if (len == target && memcmp(p, line, target) == 0) return 1;
        p = nl != NULL ? nl + 1 : NULL;
    }
    return 0;
}

static int path_basename_equals(const char *path, const char *base)
{
    const char *last = NULL;
    const char *p;
    for (p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') last = p;
    }
    last = last != NULL ? last + 1 : path;
    return strcmp(last, base) == 0;
}

static int parent_dir_basename_equals(const char *manifest_path, const char *expected_name)
{
    char dir[QO_PATH_MAX];
    if (qo_dirname(manifest_path, dir, sizeof(dir)) != 0) return 0;
    return path_basename_equals(dir, expected_name);
}

static int run_cli(qa_ctx *ctx, const char *test, const char *cli_exe, const char *manifest_path,
                   const char *out_dir)
{
    const char *args[7];
    char err[512];
    int rc;
    err[0] = '\0';
    if (qo_remove_tree(out_dir) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot clean CLI output dir '%s'", test, out_dir);
        return -1;
    }
    if (qo_ensure_parent_dir(out_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot prepare CLI output parent: %s", test, err);
        return -1;
    }
    args[0] = "run";
    args[1] = "--manifest";
    args[2] = manifest_path;
    args[3] = "--out";
    args[4] = out_dir;
    args[5] = NULL;
    args[6] = NULL;
    rc = qa_spawn(cli_exe, args, err, sizeof(err));
    if (rc < 0) QA_CHECK(ctx, 0, "%s: CLI spawn failed: %s", test, err);
    return rc;
}

static int validate_manifest_and_rois(qa_ctx *ctx, const char *test, const qa_optics_case_expect *expect,
                                      const isp_eval_manifest *m, const char *raw_text, const char *manifest_path)
{
    size_t expected_roi_count = 0, i, j;
    const qa_optics_roi_expect *expected_rois;
    char raw_path[1024];
    const char *mock_paths[2] = {"arm_a", "arm_b"};
    const isp_eval_source_spec *specs[2] = {&m->arm_a, &m->arm_b};
    char variant_comment[128];
    char verdict_comment[128];
    int ok = 1;

    QA_CHECK(ctx, strcmp(isp_eval_module_name(m->module), expect->module) == 0,
             "%s: manifest module='%s' expected '%s'", test, isp_eval_module_name(m->module), expect->module);
    QA_CHECK(ctx, strcmp(m->case_id, expect->case_id) == 0, "%s: manifest case_id='%s' expected '%s'", test,
             m->case_id, expect->case_id);
    QA_CHECK(ctx, parent_dir_basename_equals(manifest_path, expect->case_id),
             "%s: manifest not under case_id directory '%s'", test, expect->case_id);
    QA_CHECK(ctx, m->provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK,
             "%s: provenance='%s' expected synthetic_selfcheck", test, isp_eval_provenance_name(m->provenance));
    QA_CHECK(ctx, m->switch_confirmed, "%s: switch_confirmed must be yes", test);
    QA_CHECK(ctx, m->start_frame == 0u && m->frame_count == 1u && m->warmup_frames == 0u,
             "%s: expected start_frame=0 frame_count=1 warmup_frames=0 (got %u/%u/%u)", test,
             (unsigned)m->start_frame, (unsigned)m->frame_count, (unsigned)m->warmup_frames);
    QA_CHECK(ctx, m->schema_version == 1u, "%s: schema_version=%u expected 1", test,
             (unsigned)m->schema_version);
    {
        char expected_source_id[256];
        (void)snprintf(expected_source_id, sizeof(expected_source_id), "isp-eval-synth-optics/0.3.0/%s",
                       expect->case_id);
        QA_CHECK(ctx, strcmp(m->source_id, expected_source_id) == 0, "%s: source_id='%s' expected '%s'", test,
                 m->source_id, expected_source_id);
    }
    for (i = 0; i < (size_t)ISP_EVAL_REF_KIND_COUNT; ++i) {
        QA_CHECK(ctx, !m->refs[i].present, "%s: synthetic optics sample must not include ref.%s", test,
                 isp_eval_ref_kind_name((isp_eval_ref_kind)i));
    }
    QA_CHECK(ctx, m->arm_a.format == ISP_EVAL_PIX_NV12 && m->arm_b.format == ISP_EVAL_PIX_NV12,
             "%s: arms must be NV12", test);
    QA_CHECK(ctx, m->arm_a.width == 96u && m->arm_a.height == 64u && m->arm_a.frames == 1u &&
                     m->arm_b.width == 96u && m->arm_b.height == 64u && m->arm_b.frames == 1u,
             "%s: expected 96x64 single frame on both arms", test);
    QA_CHECK(ctx, m->arm_a.stride_y == 96u && m->arm_a.stride_uv == 96u && m->arm_b.stride_y == 96u &&
                     m->arm_b.stride_uv == 96u,
             "%s: expected stride 96/96 on both arms", test);
    QA_CHECK(ctx, m->arm_a.range == ISP_EVAL_RANGE_LIMITED && m->arm_b.range == ISP_EVAL_RANGE_LIMITED &&
                     m->arm_a.matrix == ISP_EVAL_MATRIX_BT709 && m->arm_b.matrix == ISP_EVAL_MATRIX_BT709,
             "%s: expected limited BT.709 on both arms", test);
    for (i = 0; i < 2u; ++i) {
        const isp_eval_source_spec *s = specs[i];
        const char *expected_rel = i == 0u ? "media/off.nv12" : "media/on.nv12";
        uint64_t fsz = 0;
        uint64_t expected_size = (uint64_t)s->stride_y * s->height + (uint64_t)s->stride_uv * (s->height / 2u);
        int rr = qo_raw_manifest_value(raw_text, mock_paths[i], "path", raw_path, sizeof(raw_path));
        QA_CHECK(ctx, rr == 1, "%s: raw [%s] path missing/duplicated", test, mock_paths[i]);
        if (rr == 1) {
            QA_CHECK(ctx, strcmp(raw_path, expected_rel) == 0, "%s: raw [%s] path='%s' expected '%s'", test,
                     mock_paths[i], raw_path, expected_rel);
            QA_CHECK(ctx, !qo_path_is_absolute(raw_path), "%s: raw [%s] path must be relative", test,
                     mock_paths[i]);
        }
        if (qa_file_size(s->path, &fsz) != 0) {
            QA_CHECK(ctx, 0, "%s: media missing: %s", test, s->path);
            ok = 0;
        } else {
            QA_CHECK(ctx, fsz == expected_size && fsz == 9216u, "%s: [%s] media size=%lu expected 9216", test,
                     mock_paths[i], (unsigned long)fsz);
            if (fsz != 9216u) ok = 0;
        }
    }
    expected_rois = qa_optics_module_rois(expect->module, &expected_roi_count);
    QA_CHECK(ctx, m->roi_count == expected_roi_count, "%s: ROI count=%lu expected %lu", test,
             (unsigned long)m->roi_count, (unsigned long)expected_roi_count);
    for (i = 0; i < expected_roi_count && i < m->roi_count; ++i) {
        const qa_optics_roi_expect *er = &expected_rois[i];
        const isp_eval_roi *ar = &m->rois[i];
        QA_CHECK(ctx, strcmp(ar->name, er->name) == 0 && ar->x == er->x && ar->y == er->y &&
                         ar->width == er->width && ar->height == er->height && ar->role == er->role,
                 "%s: ROI[%lu] '%s' mismatch (got %s %u,%u,%u,%u role=%s)", test, (unsigned long)i, er->name,
                 ar->name, (unsigned)ar->x, (unsigned)ar->y, (unsigned)ar->width, (unsigned)ar->height,
                 isp_eval_roi_role_name(ar->role));
    }
    for (i = 0; i < m->roi_count; ++i) {
        const isp_eval_roi *r = &m->rois[i];
        QA_CHECK(ctx, r->width >= 1u && r->height >= 1u && (r->x % 2u) == 0u && (r->y % 2u) == 0u &&
                         (r->width % 2u) == 0u && (r->height % 2u) == 0u,
                 "%s: ROI '%s' not even-aligned/non-empty", test, r->name);
        QA_CHECK(ctx, (uint64_t)r->x + r->width <= m->arm_a.width && (uint64_t)r->y + r->height <= m->arm_a.height,
                 "%s: ROI '%s' out of frame bounds", test, r->name);
        QA_CHECK(ctx, (uint64_t)r->width * r->height >= 192u, "%s: ROI '%s' smaller than 192 pixels", test,
                 r->name);
        for (j = i + 1u; j < m->roi_count; ++j) {
            const isp_eval_roi *q = &m->rois[j];
            int overlap = r->x < q->x + q->width && q->x < r->x + r->width && r->y < q->y + q->height &&
                          q->y < r->y + r->height;
            QA_CHECK(ctx, !overlap, "%s: ROIs '%s' and '%s' overlap", test, r->name, q->name);
        }
    }
    QA_CHECK(ctx, raw_line_exists(raw_text, "# generated by isp_eval_synth_optics 0.3.0 (synthetic self-check; not real ISP output)"),
             "%s: generator marker comment missing", test);
    if (strcmp(expect->behavior_id, "improved") == 0) {
        (void)snprintf(variant_comment, sizeof(variant_comment), "# variant: positive");
    } else if (strcmp(expect->behavior_id, "side_effect") == 0 ||
               strcmp(expect->behavior_id, "crushed") == 0) {
        (void)snprintf(variant_comment, sizeof(variant_comment), "# variant: side_effect_counterexample");
    } else {
        (void)snprintf(variant_comment, sizeof(variant_comment), "# variant: nochange_counterexample");
    }
    (void)snprintf(verdict_comment, sizeof(verdict_comment), "# expected_verdict: %s",
                   expect->expected_verdict);
    QA_CHECK(ctx, raw_line_exists(raw_text, variant_comment), "%s: manifest variant comment mismatch (%s)", test,
             variant_comment);
    QA_CHECK(ctx, raw_line_exists(raw_text, verdict_comment), "%s: manifest expected_verdict comment mismatch (%s)",
             test, verdict_comment);
    QA_CHECK(ctx, strstr(raw_text, "[ref.") == NULL, "%s: manifest must not contain [ref.*] sections", test);
    return ok;
}

static void verify_flat_outside(qa_ctx *ctx, const char *test, const char *module, const isp_eval_manifest *m,
                                const qa_image *a, const qa_image *b)
{
    uint32_t x, y;
    for (y = 0; y < a->height; ++y) {
        for (x = 0; x < a->width; ++x) {
            uint8_t ey;
            if (in_any_roi(m, x, y)) continue;
            if (strcmp(module, "obc") == 0) ey = 16u;
            else if (strcmp(module, "lsc") == 0) ey = 150u;
            else if (strcmp(module, "crosstalk") == 0 || strcmp(module, "false_color") == 0) ey = 128u;
            else ey = x < 32u ? 32u : 224u;
            if (qo_img_y(a, x, y) != ey || qo_img_u(a, x, y) != 128u || qo_img_v(a, x, y) != 128u ||
                qo_img_y(b, x, y) != ey || qo_img_u(b, x, y) != 128u || qo_img_v(b, x, y) != 128u) {
                QA_CHECK(ctx, 0, "%s: outside-ROI steady anchor mismatch at (%u,%u): A=(%u,%u,%u) B=(%u,%u,%u) expected Y=%u UV=128",
                         test, (unsigned)x, (unsigned)y, (unsigned)qo_img_y(a, x, y), (unsigned)qo_img_u(a, x, y),
                         (unsigned)qo_img_v(a, x, y), (unsigned)qo_img_y(b, x, y), (unsigned)qo_img_u(b, x, y),
                         (unsigned)qo_img_v(b, x, y), (unsigned)ey);
                return;
            }
        }
    }
    QA_CHECK(ctx, 1, "%s: outside-ROI steady anchors verified", test);
}

static void verify_pixels_obc(qa_ctx *ctx, const char *test, const qa_optics_case_expect *expect,
                              const qa_image *a, const qa_image *b, const isp_eval_roi *black,
                              const isp_eval_roi *shadows)
{
    double mean_a, mean_b, l1, ml1;
    int sidefx = strcmp(expect->behavior_id, "side_effect") == 0;
    int crushed = strcmp(expect->behavior_id, "crushed") == 0;
    int nochange = strcmp(expect->behavior_id, "nochange") == 0;
    double detail_a, detail_b;
    uint32_t y, x;
    size_t changed = 0, cnt = 0;
    double dsum = 0.0;
    size_t clip_a, clip_b;
    mean_a = qo_roi_y_mean(a, black);
    mean_b = qo_roi_y_mean(b, black);
    QA_CHECK(ctx, close_to(mean_a, 40.0, 0.01), "%s: black A mean Y=%.3f expected 40", test, mean_a);
    QA_CHECK(ctx, close_to(mean_b, nochange ? 40.0 : 18.0, 0.01), "%s: black B mean Y=%.3f expected %.1f",
             test, mean_b, nochange ? 40.0 : 18.0);
    qo_roi_chroma_stats(a, black, NULL, NULL, &l1, &ml1);
    QA_CHECK(ctx, close_to(l1, 0.0, 1e-9) && close_to(ml1, 0.0, 1e-9), "%s: black A chroma not neutral", test);
    qo_roi_chroma_stats(b, black, NULL, NULL, &l1, &ml1);
    QA_CHECK(ctx, close_to(l1, 0.0, 1e-9), "%s: black B chroma not neutral", test);
    QA_CHECK(ctx, qo_roi_y_count(a, shadows, 20u) == 384u && qo_roi_y_count(a, shadows, 24u) == 384u &&
                     qo_roi_y_count(a, shadows, 28u) == 384u && qo_roi_y_count(a, shadows, 32u) == 384u,
             "%s: shadows A levels 20/24/28/32 counts not 384 each", test);
    QA_CHECK(ctx, close_to(qo_roi_y_mean(a, shadows), 26.0, 0.01), "%s: shadows A mean Y expected 26", test);
    detail_a = qo_roi_luma_grad_rms(a, shadows);
    QA_CHECK(ctx, close_to(detail_a, 0.877527, 0.0005), "%s: shadows A detail RMS=%.6f expected 0.877527", test,
             detail_a);
    clip_a = qo_roi_y_count_le(a, shadows, 16u);
    QA_CHECK(ctx, clip_a == 0u, "%s: shadows A has %lu black-clipped pixels expected 0", test,
             (unsigned long)clip_a);
    for (y = shadows->y; y < shadows->y + shadows->height; ++y) {
        for (x = shadows->x; x < shadows->x + shadows->width; ++x) {
            int d = (int)qo_img_y(a, x, y) - (int)qo_img_y(b, x, y);
            dsum += (double)(d < 0 ? -d : d);
            if (d != 0) ++changed;
            ++cnt;
        }
    }
    detail_b = qo_roi_luma_grad_rms(b, shadows);
    clip_b = qo_roi_y_count_le(b, shadows, 16u);
    if (nochange) {
        QA_CHECK(ctx, qo_roi_y_equal(a, b, shadows) && qo_roi_uv_equal(a, b, shadows),
                 "%s: shadows nochange A/B must be byte-identical", test);
        QA_CHECK(ctx, changed == 0u && close_to(dsum / (double)cnt, 0.0, 0.001),
                 "%s: shadows nochange guard diff=%.3f changed=%lu expected 0", test, dsum / (double)cnt,
                 (unsigned long)changed);
        QA_CHECK(ctx, clip_b == 0u && close_to(detail_b, 0.877527, 0.0005) &&
                         close_to(qo_roi_y_mean(b, shadows), 26.0, 0.01),
                 "%s: shadows nochange B stats mismatch", test);
    } else if (sidefx) {
        QA_CHECK(ctx, !qo_roi_y_equal(a, b, shadows), "%s: shadows sidefx A/B did not differ", test);
        QA_CHECK(ctx, qo_roi_y_count(b, shadows, 22u) == 384u && qo_roi_y_count(b, shadows, 24u) == 384u &&
                         qo_roi_y_count(b, shadows, 28u) == 384u && qo_roi_y_count(b, shadows, 32u) == 384u &&
                         qo_roi_y_count(b, shadows, 20u) == 0u,
                 "%s: shadows sidefx B expected 4 levels 22/24/28/32 x384 (darkest band 20->22)", test);
        QA_CHECK(ctx, close_to(qo_roi_y_mean(b, shadows), 26.5, 0.01),
                 "%s: shadows sidefx B mean=%.3f expected 26.5", test, qo_roi_y_mean(b, shadows));
        QA_CHECK(ctx, clip_b == 0u, "%s: shadows sidefx B has %lu clipped pixels expected 0", test,
                 (unsigned long)clip_b);
        QA_CHECK(ctx, changed == 384u && close_to(dsum / (double)cnt, 0.5, 0.001),
                 "%s: shadows sidefx changed=%lu (expected 384) mean|off-on|=%.3f (expected 0.5)", test,
                 (unsigned long)changed, dsum / (double)cnt);
        QA_CHECK(ctx, close_to(detail_b, 0.759961, 0.0005),
                 "%s: shadows sidefx B detail RMS=%.6f expected 0.759961", test, detail_b);
        QA_CHECK(ctx, close_to(detail_a - detail_b, 0.117566, 0.0005) &&
                         close_to((detail_a - detail_b) / detail_a, 0.133975, 0.001),
                 "%s: shadows sidefx detail loss abs=%.6f rel=%.6f expected 0.117566/0.133975", test,
                 detail_a - detail_b, (detail_a - detail_b) / detail_a);
    } else if (crushed) {
        QA_CHECK(ctx, !qo_roi_y_equal(a, b, shadows), "%s: shadows crushed A/B did not differ", test);
        QA_CHECK(ctx, close_to(qo_roi_y_mean(b, shadows), 16.0, 0.01) &&
                         qo_roi_y_count(b, shadows, 16u) == 32u * 48u && qo_roi_y_count_le(b, shadows, 16u) == 1536u,
                 "%s: shadows crushed B expected all 1536 pixels clipped to Y=16 (mean=%.3f)", test,
                 qo_roi_y_mean(b, shadows));
        QA_CHECK(ctx, changed == 1536u && close_to(dsum / (double)cnt, 10.0, 0.01),
                 "%s: shadows crushed changed=%lu (expected 1536) mean|off-on|=%.3f (expected 10.0)", test,
                 (unsigned long)changed, dsum / (double)cnt);
        QA_CHECK(ctx, close_to(detail_b, 0.0, 0.001),
                 "%s: shadows crushed B detail RMS=%.6f expected 0", test, detail_b);
        QA_CHECK(ctx, clip_b == 1536u, "%s: shadows crushed B clip count=%lu expected 1536", test,
                 (unsigned long)clip_b);
    } else {
        QA_CHECK(ctx, qo_roi_y_equal(a, b, shadows) && qo_roi_uv_equal(a, b, shadows),
                 "%s: shadows positive A/B must be byte-identical", test);
        QA_CHECK(ctx, changed == 0u && close_to(dsum / (double)cnt, 0.0, 0.001),
                 "%s: shadows positive changed=%lu expected 0", test, (unsigned long)changed);
        QA_CHECK(ctx, clip_b == 0u && close_to(detail_b, 0.877527, 0.0005) &&
                         close_to(qo_roi_y_mean(b, shadows), 26.0, 0.01),
                 "%s: shadows positive B stats mismatch", test);
    }
}

static void verify_pixels_lsc(qa_ctx *ctx, const char *test, const qa_optics_case_expect *expect,
                              const qa_image *a, const qa_image *b, const isp_eval_manifest *m)
{
    static const char *const corners[4] = {"corner_tl", "corner_tr", "corner_bl", "corner_br"};
    const isp_eval_roi *center = find_roi(m, "center");
    int sidefx = strcmp(expect->behavior_id, "side_effect") == 0;
    int nochange = strcmp(expect->behavior_id, "nochange") == 0;
    double cy_a, cy_b, cu, cv, l1;
    size_t i;
    double max_dev_a = 0.0, max_dev_b = 0.0, max_cast_a = 0.0, max_cast_b = 0.0;
    double max_rgb_a = 0.0, max_rgb_b = 0.0;
    size_t clip_a = 0, clip_b = 0;
    uint8_t mn, mx;
    QA_CHECK(ctx, center != NULL, "%s: center ROI missing", test);
    if (center == NULL) return;
    qo_roi_y_stats(a, center, &cy_a, &mn, &mx);
    qo_roi_y_stats(b, center, &cy_b, &mn, &mx);
    QA_CHECK(ctx, close_to(cy_a, 150.0, 0.01) && close_to(cy_b, 150.0, 0.01),
             "%s: center mean Y A=%.3f B=%.3f expected 150/150", test, cy_a, cy_b);
    qo_roi_chroma_stats(a, center, &cu, &cv, &l1, NULL);
    QA_CHECK(ctx, close_to(cu, 128.0, 0.01) && close_to(cv, 128.0, 0.01),
             "%s: center A UV not neutral", test);
    qo_roi_chroma_stats(b, center, &cu, &cv, &l1, NULL);
    QA_CHECK(ctx, close_to(cu, 128.0, 0.01) && close_to(cv, 128.0, 0.01),
             "%s: center B UV not neutral", test);
    for (i = 0; i < 4u; ++i) {
        const isp_eval_roi *r = find_roi(m, corners[i]);
        double ya, yb, ua, va, ub, vb, dev_a, dev_b, cast_a, cast_b;
        QA_CHECK(ctx, r != NULL, "%s: corner ROI %s missing", test, corners[i]);
        if (r == NULL) continue;
        qo_roi_y_stats(a, r, &ya, &mn, &mx);
        QA_CHECK(ctx, close_to(ya, 110.0, 0.01) && mn == 110u && mx == 110u,
                 "%s: %s A expected flat Y=110 (mean=%.3f min=%u max=%u)", test, corners[i], ya, (unsigned)mn,
                 (unsigned)mx);
        qo_roi_y_stats(b, r, &yb, &mn, &mx);
        QA_CHECK(ctx, close_to(yb, nochange ? 110.0 : 150.0, 0.01) && mn == mx,
                 "%s: %s B expected flat Y=%.1f (mean=%.3f min=%u max=%u)", test, corners[i],
                 nochange ? 110.0 : 150.0, yb, (unsigned)mn, (unsigned)mx);
        qo_roi_chroma_stats(a, r, &ua, &va, &l1, NULL);
        QA_CHECK(ctx, close_to(ua, 128.0, 0.01) && close_to(va, 128.0, 0.01),
                 "%s: %s A UV expected neutral", test, corners[i]);
        qo_roi_chroma_stats(b, r, &ub, &vb, &l1, NULL);
        QA_CHECK(ctx, close_to(ub, sidefx ? 140.0 : 128.0, 0.01) &&
                         close_to(vb, sidefx ? 140.0 : 128.0, 0.01),
                 "%s: %s B UV expected (%.0f,%.0f)", test, corners[i], sidefx ? 140.0 : 128.0,
                 sidefx ? 140.0 : 128.0);
        dev_a = qo_abs(cy_a - ya) / cy_a * 100.0;
        dev_b = qo_abs(cy_b - yb) / cy_b * 100.0;
        if (dev_a > max_dev_a) max_dev_a = dev_a;
        if (dev_b > max_dev_b) max_dev_b = dev_b;
        cast_a = qo_abs(ua - 128.0) > qo_abs(va - 128.0) ? qo_abs(ua - 128.0) : qo_abs(va - 128.0);
        cast_b = qo_abs(ub - 128.0) > qo_abs(vb - 128.0) ? qo_abs(ub - 128.0) : qo_abs(vb - 128.0);
        if (cast_a > max_cast_a) max_cast_a = cast_a;
        if (cast_b > max_cast_b) max_cast_b = cast_b;
    }
    QA_CHECK(ctx, close_to(max_dev_a, 26.6667, 0.01), "%s: LSC A worst raw luma dev=%.4f expected 26.6667", test,
             max_dev_a);
    QA_CHECK(ctx, close_to(max_dev_b, nochange ? 26.6667 : 0.0, 0.01),
             "%s: LSC B worst raw luma dev=%.4f expected %.4f", test, max_dev_b, nochange ? 26.6667 : 0.0);
    QA_CHECK(ctx, close_to(max_cast_a, 0.0, 0.01), "%s: LSC A corner cast expected 0", test);
    QA_CHECK(ctx, close_to(max_cast_b, sidefx ? 12.0 : 0.0, 0.01),
             "%s: LSC B corner cast=%.4f expected %.1f", test, max_cast_b, sidefx ? 12.0 : 0.0);
    qo_full_frame_rgb_stats(a, &max_rgb_a, &clip_a);
    qo_full_frame_rgb_stats(b, &max_rgb_b, &clip_b);
    QA_CHECK(ctx, clip_a == 0u && clip_b == 0u, "%s: LSC frame has clipped pixels (A=%lu B=%lu)", test,
             (unsigned long)clip_a, (unsigned long)clip_b);
    QA_CHECK(ctx, max_rgb_b < 240.0, "%s: LSC B max RGB=%.1f should be <240 (not saturated)", test, max_rgb_b);
    if (sidefx) {
        QA_CHECK(ctx, max_rgb_b > 175.0 && max_rgb_b < 190.0, "%s: LSC sidefx B max RGB=%.1f expected ~181", test,
                 max_rgb_b);
    } else {
        QA_CHECK(ctx, max_rgb_b >= 150.0 && max_rgb_b < 170.0, "%s: LSC B max RGB=%.1f expected ~156", test,
                 max_rgb_b);
    }
    QA_CHECK(ctx, max_rgb_a > 140.0 && max_rgb_a < 170.0, "%s: LSC A max RGB=%.1f expected ~156", test, max_rgb_a);
    (void)qo_roi_chroma_grad_rms;
}

static void verify_pixels_crosstalk(qa_ctx *ctx, const char *test, const qa_optics_case_expect *expect,
                                    const qa_image *a, const qa_image *b, const isp_eval_roi *maze,
                                    const isp_eval_roi *tex)
{
    int sidefx = strcmp(expect->behavior_id, "side_effect") == 0;
    int nochange = strcmp(expect->behavior_id, "nochange") == 0;
    double ga, gb, mad;
    QA_CHECK(ctx, qo_roi_y_count(a, maze, 168u) == 306u && qo_roi_y_count(a, maze, 88u) == 287u &&
                     qo_roi_y_count(a, maze, 128u) == 1711u,
             "%s: maze A expected 306 bright / 287 dark / 1711 background", test);
    if (!nochange) {
        QA_CHECK(ctx, qo_roi_y_count(b, maze, 128u) == 48u * 48u, "%s: maze B expected fully flat Y=128", test);
    } else {
        QA_CHECK(ctx, qo_roi_y_equal(a, b, maze) && qo_roi_uv_equal(a, b, maze),
                 "%s: maze nochange A/B must be identical", test);
    }
    QA_CHECK(ctx, qo_roi_y_count(a, tex, 72u) == 288u && qo_roi_y_count(a, tex, 112u) == 288u &&
                     qo_roi_y_count(a, tex, 144u) == 288u && qo_roi_y_count(a, tex, 184u) == 288u,
             "%s: texture A expected 4 levels 72/112/144/184 x288", test);
    if (sidefx) {
        ga = qo_roi_luma_grad_rms(a, tex);
        gb = qo_roi_luma_grad_rms(b, tex);
        mad = qo_roi_mean_absdiff_luma(a, b, tex);
        QA_CHECK(ctx, !qo_roi_y_equal(a, b, tex) && gb <= 0.65 * ga && gb < ga,
                 "%s: texture sidefx expected blurred guard (grad A=%.3f B=%.3f)", test, ga, gb);
        QA_CHECK(ctx, mad > 10.0, "%s: texture sidefx mean|off-on|=%.3f expected >10", test, mad);
    } else {
        QA_CHECK(ctx, qo_roi_y_equal(a, b, tex) && qo_roi_uv_equal(a, b, tex),
                 "%s: texture guard A/B must be byte-identical", test);
    }
}

static void verify_pixels_false_color(qa_ctx *ctx, const char *test, const qa_optics_case_expect *expect,
                                      const qa_image *a, const qa_image *b, const isp_eval_roi *edges,
                                      const isp_eval_roi *detail)
{
    int sidefx = strcmp(expect->behavior_id, "side_effect") == 0;
    int nochange = strcmp(expect->behavior_id, "nochange") == 0;
    double l1, ml1, yu;
    size_t samples;
    QA_CHECK(ctx, qo_roi_y_count(a, edges, 40u) == 1152u && qo_roi_y_count(a, edges, 192u) == 1152u,
             "%s: neutral_edges A expected Y=40/192 x1152 each", test);
    QA_CHECK(ctx, qo_roi_y_equal(a, b, edges), "%s: neutral_edges A/B luma must be unchanged", test);
    samples = qo_roi_chroma_samples(a, edges);
    QA_CHECK(ctx, samples == 576u, "%s: neutral_edges chroma samples=%lu expected 576", test,
             (unsigned long)samples);
    QA_CHECK(ctx, qo_roi_chroma_non_neutral_samples(a, edges) == samples,
             "%s: neutral_edges A expected all non-neutral fake chroma", test);
    qo_roi_chroma_stats(a, edges, NULL, NULL, &l1, &ml1);
    QA_CHECK(ctx, close_to(l1, 32.0, 0.01) && close_to(ml1, 32.0, 0.01),
             "%s: neutral_edges A fake chroma L1 mean=%.3f max=%.3f expected 32/32", test, l1, ml1);
    if (!nochange) {
        QA_CHECK(ctx, qo_roi_chroma_non_neutral_samples(b, edges) == 0u,
                 "%s: neutral_edges B chroma expected all neutral", test);
    }
    samples = qo_roi_chroma_samples(a, detail);
    QA_CHECK(ctx, qo_roi_chroma_non_neutral_samples(a, detail) == samples,
             "%s: color_detail A expected all non-neutral chroma", test);
    qo_roi_chroma_stats(a, detail, NULL, NULL, &l1, &ml1);
    QA_CHECK(ctx, close_to(l1, 81.0, 0.01) && close_to(ml1, 100.0, 0.01),
             "%s: color_detail A chroma L1 mean=%.3f max=%.3f expected 81/100", test, l1, ml1);
    QA_CHECK(ctx, qo_roi_y_equal(a, b, detail), "%s: color_detail A/B luma must be unchanged", test);
    qo_roi_y_stats(a, detail, &yu, NULL, NULL);
    QA_CHECK(ctx, close_to(yu, 133.5, 0.01), "%s: color_detail A mean Y=%.3f expected 133.5", test, yu);
    if (sidefx) {
        QA_CHECK(ctx, qo_roi_chroma_non_neutral_samples(b, detail) == 0u,
                 "%s: color_detail sidefx B expected full desaturation", test);
    } else {
        QA_CHECK(ctx, qo_roi_uv_equal(a, b, detail) && qo_roi_y_equal(a, b, detail),
                 "%s: color_detail guard A/B must be byte-identical", test);
    }
}

static void verify_pixels_pfc(qa_ctx *ctx, const char *test, const qa_optics_case_expect *expect,
                              const qa_image *a, const qa_image *b, const isp_eval_roi *fringe,
                              const isp_eval_roi *purple)
{
    int sidefx = strcmp(expect->behavior_id, "side_effect") == 0;
    int nochange = strcmp(expect->behavior_id, "nochange") == 0;
    double l1, ml1;
    size_t samples;
    uint32_t x, y;
    size_t fringe_pixels = 0;
    int fringe_uv_ok = 1;
    QA_CHECK(ctx, qo_roi_y_count(a, fringe, 32u) == 1152u && qo_roi_y_count(a, fringe, 224u) == 1152u,
             "%s: fringe A expected Y=32/224 x1152 each", test);
    QA_CHECK(ctx, qo_roi_y_equal(a, b, fringe), "%s: fringe A/B luma boundary must be unchanged", test);
    for (y = fringe->y; y < fringe->y + fringe->height; ++y) {
        for (x = fringe->x; x < fringe->x + fringe->width; ++x) {
            if (x >= 28u && x < 32u) {
                ++fringe_pixels;
                if (qo_img_u(a, x, y) != 150u || qo_img_v(a, x, y) != 164u) fringe_uv_ok = 0;
            } else if (qo_img_u(a, x, y) != 128u || qo_img_v(a, x, y) != 128u) {
                fringe_uv_ok = 0;
            }
        }
    }
    QA_CHECK(ctx, fringe_pixels == 192u && fringe_uv_ok,
             "%s: fringe A expected 4px x48 purple fringe U=150/V=164, rest neutral", test);
    samples = qo_roi_chroma_samples(a, fringe);
    QA_CHECK(ctx, samples == 576u && qo_roi_chroma_non_neutral_samples(a, fringe) == 48u,
             "%s: fringe A expected 48 non-neutral chroma samples", test);
    qo_roi_chroma_stats(a, fringe, NULL, NULL, &l1, &ml1);
    QA_CHECK(ctx, close_to(l1, 4.83333, 0.001) && close_to(ml1, 58.0, 0.01),
             "%s: fringe A chroma L1 mean=%.5f max=%.3f expected 4.83333/58", test, l1, ml1);
    if (!nochange) {
        QA_CHECK(ctx, qo_roi_chroma_non_neutral_samples(b, fringe) == 0u,
                 "%s: fringe B expected neutral chroma (fringe removed)", test);
    }
    QA_CHECK(ctx, qo_roi_y_count(a, purple, 96u) == 576u && qo_roi_y_count(a, purple, 120u) == 576u,
             "%s: purple A expected Y=96/120 x576 each", test);
    samples = qo_roi_chroma_samples(a, purple);
    QA_CHECK(ctx, qo_roi_chroma_non_neutral_samples(a, purple) == samples,
             "%s: purple A expected all non-neutral chroma", test);
    qo_roi_chroma_stats(a, purple, NULL, NULL, &l1, &ml1);
    QA_CHECK(ctx, close_to(l1, 92.0, 0.01) && close_to(ml1, 92.0, 0.01),
             "%s: purple A chroma L1 mean=%.3f max=%.3f expected 92/92", test, l1, ml1);
    QA_CHECK(ctx, qo_roi_y_equal(a, b, purple), "%s: purple A/B luma must be unchanged", test);
    if (sidefx) {
        QA_CHECK(ctx, qo_roi_chroma_non_neutral_samples(b, purple) == 0u,
                 "%s: purple sidefx B expected full purple desaturation", test);
    } else {
        QA_CHECK(ctx, qo_roi_uv_equal(a, b, purple) && qo_roi_y_equal(a, b, purple),
                 "%s: purple guard A/B must be byte-identical", test);
    }
}

static void verify_pixels(qa_ctx *ctx, const char *test, const qa_optics_case_expect *expect,
                          const isp_eval_manifest *m, const qa_image *a, const qa_image *b)
{
    int nochange = strcmp(expect->behavior_id, "nochange") == 0;
    if (nochange) {
        QA_CHECK(ctx, qo_frames_identical(a, b), "%s: nochange A/B pixels must be byte-identical", test);
    } else {
        QA_CHECK(ctx, !qo_frames_identical(a, b), "%s: %s A/B pixels must differ", test, expect->behavior_id);
    }
    verify_flat_outside(ctx, test, expect->module, m, a, b);
    if (strcmp(expect->module, "obc") == 0) {
        verify_pixels_obc(ctx, test, expect, a, b, find_roi(m, "black"), find_roi(m, "shadows"));
    } else if (strcmp(expect->module, "lsc") == 0) {
        verify_pixels_lsc(ctx, test, expect, a, b, m);
    } else if (strcmp(expect->module, "crosstalk") == 0) {
        verify_pixels_crosstalk(ctx, test, expect, a, b, find_roi(m, "maze"), find_roi(m, "texture"));
    } else if (strcmp(expect->module, "false_color") == 0) {
        verify_pixels_false_color(ctx, test, expect, a, b, find_roi(m, "neutral_edges"),
                                  find_roi(m, "color_detail"));
    } else if (strcmp(expect->module, "pfc") == 0) {
        verify_pixels_pfc(ctx, test, expect, a, b, find_roi(m, "fringe"), find_roi(m, "purple"));
    }
}

static void free_cases(qo_case *cases, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i) {
        qa_images_free(&cases[i].a);
        qa_images_free(&cases[i].b);
    }
    free(cases);
}

static void run_negative(qa_ctx *ctx, const char *module, const char *module_test, const char *cli_exe,
                         const qo_case *base, const char *work_dir, const qa_optics_neg_expect *neg)
{
    char test[320];
    char neg_parent[QO_PATH_MAX], neg_dir[QO_PATH_MAX], neg_manifest[QO_PATH_MAX], out_dir[QO_PATH_MAX];
    unsigned char *text = NULL;
    size_t text_size = 0;
    char *edited = NULL;
    char err[512];
    isp_eval_manifest mneg;
    isp_eval_error lerr;
    isp_eval_status lst;
    int rc;
    (void)module;
    (void)module_test;
    (void)snprintf(test, sizeof(test), "%s:neg_%s", module_test, neg->kind_name);
    if (qa_path_join(neg_parent, sizeof(neg_parent), work_dir, "negatives") != 0 ||
        qa_path_join(neg_dir, sizeof(neg_dir), neg_parent, neg->kind_name) != 0 ||
        qa_path_join(neg_manifest, sizeof(neg_manifest), neg_dir, "manifest.ini") != 0 ||
        qa_path_join(out_dir, sizeof(out_dir), neg_dir, "report") != 0) {
        QA_CHECK(ctx, 0, "%s: negative path too long", test);
        return;
    }
    err[0] = '\0';
    if (qa_ensure_dir(neg_parent, err, sizeof(err)) != 0 || qo_fresh_dir(neg_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot create negative dir: %s", test, err);
        return;
    }
    if (qa_copy_dir(base->case_dir, neg_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot copy base case: %s", test, err);
        return;
    }
    if (qa_read_file(neg_manifest, &text, &text_size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read copied manifest: %s", test, err);
        return;
    }
    if (neg->kind == QA_OPTICS_NEG_SWITCH) {
        if (qo_manifest_edit_value((const char *)text, "case", "switch_confirmed", "no", &edited) != 0 ||
            qo_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot edit switch_confirmed: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (neg->kind == QA_OPTICS_NEG_MISSING_PRIMARY) {
        size_t removed = 0;
        if (qo_manifest_remove_sections_by_role((const char *)text, &base->manifest, ISP_EVAL_ROI_PRIMARY,
                                                &edited, &removed) != 0 ||
            removed == 0u || qo_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot remove primary ROI sections: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (neg->kind == QA_OPTICS_NEG_MISSING_GUARD) {
        size_t removed = 0;
        if (qo_manifest_remove_sections_by_role((const char *)text, &base->manifest, ISP_EVAL_ROI_GUARD, &edited,
                                                &removed) != 0 ||
            removed == 0u || qo_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot remove guard ROI sections: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (neg->kind == QA_OPTICS_NEG_MISSING_CORNER_TL) {
        if (qo_manifest_remove_section((const char *)text, "roi.corner_tl", &edited) != 0 ||
            qo_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot remove corner_tl ROI: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (neg->kind == QA_OPTICS_NEG_AB_MISMATCH) {
        if (qo_manifest_toggle_arm_b_matrix((const char *)text, &edited) != 0 ||
            qo_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot toggle arm_b matrix: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (neg->kind == QA_OPTICS_NEG_TRUNCATED_MEDIA || neg->kind == QA_OPTICS_NEG_MISSING_MEDIA) {
        char raw_path[1024], media_path[QO_PATH_MAX];
        if (qo_raw_manifest_value((const char *)text, "arm_b", "path", raw_path, sizeof(raw_path)) != 1 ||
            qa_path_join(media_path, sizeof(media_path), neg_dir, raw_path) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot resolve arm_b relative media path", test);
            free(text);
            return;
        }
        if (neg->kind == QA_OPTICS_NEG_TRUNCATED_MEDIA) {
            unsigned char *media = NULL;
            size_t media_size = 0;
            if (qa_read_file(media_path, &media, &media_size, err, sizeof(err)) != 0 || media_size == 0u ||
                qa_write_file(media_path, media, media_size - 1u, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: cannot truncate media: %s", test, err);
                free(text);
                free(media);
                return;
            }
            free(media);
        } else {
            if (qo_delete_file(media_path, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: cannot delete arm_b media: %s", test, err);
                free(text);
                return;
            }
        }
    } else {
        QA_CHECK(ctx, 0, "%s: unknown negative kind", test);
        free(text);
        return;
    }
    free(text);
    free(edited);
    edited = NULL;

    memset(&mneg, 0, sizeof(mneg));
    isp_eval_error_clear(&lerr);
    lst = isp_eval_manifest_load_file(neg_manifest, &mneg, &lerr);
    if (neg->kind == QA_OPTICS_NEG_TRUNCATED_MEDIA || neg->kind == QA_OPTICS_NEG_MISSING_MEDIA) {
        QA_CHECK(ctx, lst == ISP_EVAL_OK, "%s: corrupted-media manifest itself should load (%s): %s", test,
                 isp_eval_status_name(lst), lerr.message);
        rc = run_cli(ctx, test, cli_exe, neg_manifest, out_dir);
        QA_CHECK(ctx, rc == neg->expect_exit, "%s: CLI exit=%d expected %d", test, rc, neg->expect_exit);
        (void)qa_optics_verify_no_report(ctx, test, out_dir);
        return;
    }
    if (lst != ISP_EVAL_OK) {
        QA_CHECK(ctx, 0, "%s: negative manifest failed to load (%s): %s", test, isp_eval_status_name(lst),
                 lerr.message);
        return;
    }
    if (neg->kind == QA_OPTICS_NEG_SWITCH) {
        QA_CHECK(ctx, !mneg.switch_confirmed, "%s: negative manifest still switch_confirmed=yes", test);
    } else if (neg->kind == QA_OPTICS_NEG_MISSING_PRIMARY) {
        size_t i;
        int primary = 0, guard = 0;
        for (i = 0; i < mneg.roi_count; ++i) {
            if (mneg.rois[i].role == ISP_EVAL_ROI_PRIMARY) ++primary;
            if (mneg.rois[i].role == ISP_EVAL_ROI_GUARD) ++guard;
        }
        QA_CHECK(ctx, primary == 0 && guard >= 1, "%s: missing-primary manifest has primary=%d guard=%d", test,
                 primary, guard);
    } else if (neg->kind == QA_OPTICS_NEG_MISSING_GUARD) {
        size_t i;
        int primary = 0, guard = 0;
        for (i = 0; i < mneg.roi_count; ++i) {
            if (mneg.rois[i].role == ISP_EVAL_ROI_PRIMARY) ++primary;
            if (mneg.rois[i].role == ISP_EVAL_ROI_GUARD) ++guard;
        }
        QA_CHECK(ctx, guard == 0 && primary >= 1, "%s: missing-guard manifest has primary=%d guard=%d", test,
                 primary, guard);
    } else if (neg->kind == QA_OPTICS_NEG_MISSING_CORNER_TL) {
        QA_CHECK(ctx, find_roi(&mneg, "corner_tl") == NULL && mneg.roi_count == 4u,
                 "%s: corner_tl still present or ROI count != 4", test);
    } else if (neg->kind == QA_OPTICS_NEG_AB_MISMATCH) {
        QA_CHECK(ctx, mneg.arm_a.matrix != mneg.arm_b.matrix, "%s: arm_a/arm_b matrix still equal", test);
    }
    rc = run_cli(ctx, test, cli_exe, neg_manifest, out_dir);
    QA_CHECK(ctx, rc == neg->expect_exit, "%s: CLI exit=%d expected %d", test, rc, neg->expect_exit);
    if (rc != neg->expect_exit) return;
    (void)qa_optics_verify_unverified_report(ctx, test, &mneg, &base->a, &base->b, out_dir,
                                             neg->reason_substring, neg->alt_reason_substring,
                                             neg->require_unmeasured, neg->strict_crops,
                                             neg->forbid_crop_errors);
}

int qa_optics_run_module_suite(const char *module, const char *cli_exe, const char *synth_optics_exe,
                               const char *work_dir)
{
    char mode[64];
    qa_ctx ctx;
    char err[512];
    char samples_dir[QO_PATH_MAX];
    static char manifest_paths[QO_MANIFEST_MAX][QO_PATH_MAX];
    size_t manifest_count = 0;
    qo_case *cases = NULL;
    size_t case_count = 0;
    size_t i;
    size_t expected_case_count = 0;
    const qa_optics_neg_expect *negs;
    size_t neg_count = 0;
    int rc;

    (void)snprintf(mode, sizeof(mode), "qa_optics.%s", module);
    qa_ctx_init(&ctx, mode);
    err[0] = '\0';
    if (qo_fresh_dir(work_dir, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot prepare work dir '%s': %s", mode, work_dir, err);
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(samples_dir, sizeof(samples_dir), work_dir, "samples") != 0 ||
        qa_ensure_dir(samples_dir, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot prepare samples dir: %s", mode, err);
        return qa_ctx_finish(&ctx);
    }
    {
        const char *args[3];
        int grc;
        args[0] = "--out";
        args[1] = samples_dir;
        args[2] = NULL;
        (void)printf("qa %s: generating samples with '%s' into '%s'\n", mode, synth_optics_exe, samples_dir);
        grc = qa_spawn(synth_optics_exe, args, err, sizeof(err));
        QA_CHECK(&ctx, grc == 0, "%s: generator isp_eval_synth_optics failed (rc=%d): %s", mode, grc, err);
        if (grc != 0) return qa_ctx_finish(&ctx);
    }
    if (qo_find_manifests(samples_dir, manifest_paths, QO_MANIFEST_MAX, &manifest_count, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot scan generated samples: %s", mode, err);
        return qa_ctx_finish(&ctx);
    }
    QA_CHECK(&ctx, manifest_count == 16u, "%s: generator must produce 16 manifests, found %lu", mode,
             (unsigned long)manifest_count);
    cases = (qo_case *)calloc(8u, sizeof(qo_case));
    if (cases == NULL) {
        QA_CHECK(&ctx, 0, "%s: out of memory", mode);
        return qa_ctx_finish(&ctx);
    }
    for (i = 0; i < manifest_count; ++i) {
        isp_eval_manifest m;
        isp_eval_error lerr;
        isp_eval_status st;
        const qa_optics_case_expect *expect;
        unsigned char *raw_text = NULL;
        size_t raw_size = 0;
        char test[640];
        memset(&m, 0, sizeof(m));
        isp_eval_error_clear(&lerr);
        st = isp_eval_manifest_load_file(manifest_paths[i], &m, &lerr);
        if (st != ISP_EVAL_OK) {
            (void)snprintf(test, sizeof(test), "%s:manifest:%s", mode, manifest_paths[i]);
            QA_CHECK(&ctx, 0, "%s: manifest failed to load (%s): %s", test, isp_eval_status_name(st), lerr.message);
            continue;
        }
        expect = qa_optics_find_case(m.case_id);
        if (expect == NULL) {
            (void)snprintf(test, sizeof(test), "%s:manifest:%s", mode, manifest_paths[i]);
            QA_CHECK(&ctx, 0, "%s: unexpected generated case_id '%s'", test, m.case_id);
            continue;
        }
        if (strcmp(expect->module, module) != 0) continue;
        if (case_count >= 8u) {
            QA_CHECK(&ctx, 0, "%s: too many cases for module", mode);
            break;
        }
        {
            qo_case *c = &cases[case_count];
            memset(c, 0, sizeof(*c));
            c->expect = expect;
            (void)snprintf(c->manifest_path, sizeof(c->manifest_path), "%s", manifest_paths[i]);
            if (qo_dirname(manifest_paths[i], c->case_dir, sizeof(c->case_dir)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot resolve case dir for %s", mode, m.case_id);
                continue;
            }
            c->manifest = m;
            (void)snprintf(test, sizeof(test), "%s:%s", mode, expect->case_id);
            if (qa_read_file(c->manifest_path, &raw_text, &raw_size, err, sizeof(err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot read manifest text: %s", test, err);
                continue;
            }
            c->loaded = validate_manifest_and_rois(&ctx, test, expect, &c->manifest, (const char *)raw_text,
                                                   c->manifest_path);
            free(raw_text);
            if (!c->loaded) continue;
            err[0] = '\0';
            if (qa_source_read_all(&c->manifest.arm_a, NULL, &c->a, err, sizeof(err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot read arm_a pixels: %s", test, err);
                continue;
            }
            err[0] = '\0';
            if (qa_source_read_all(&c->manifest.arm_b, NULL, &c->b, err, sizeof(err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot read arm_b pixels: %s", test, err);
                qa_images_free(&c->a);
                continue;
            }
            QA_CHECK(&ctx, c->a.count == 1u && c->b.count == 1u, "%s: expected single-frame images", test);
            verify_pixels(&ctx, test, expect, &c->manifest, &c->a.frames[0], &c->b.frames[0]);
            ++case_count;
        }
    }
    {
        const qa_optics_case_expect *all_cases = qa_optics_cases(&expected_case_count);
        size_t expected_for_module = 0, k;
        for (k = 0; k < expected_case_count; ++k) {
            if (strcmp(all_cases[k].module, module) == 0) ++expected_for_module;
        }
        QA_CHECK(&ctx, case_count == expected_for_module,
                 "%s: expected %lu generated cases for module '%s', found %lu", mode,
                 (unsigned long)expected_for_module, module, (unsigned long)case_count);
        expected_case_count = expected_for_module;
    }
    if (case_count != expected_case_count) {
        free_cases(cases, case_count);
        return qa_ctx_finish(&ctx);
    }
    {
        size_t all_count = 0;
        const qa_optics_case_expect *all_cases = qa_optics_cases(&all_count);
        size_t bi;
        for (bi = 0; bi < all_count; ++bi) {
            const qa_optics_case_expect *expect = &all_cases[bi];
            size_t ci, found_idx = case_count;
            if (strcmp(expect->module, module) != 0) continue;
            for (ci = 0; ci < case_count; ++ci) {
                if (cases[ci].expect == expect) {
                    found_idx = ci;
                    break;
                }
            }
            QA_CHECK(&ctx, found_idx < case_count, "%s: missing frozen case %s/%s", mode, module,
                     expect->case_id);
            if (found_idx >= case_count) continue;
            {
                qo_case *c = &cases[found_idx];
                char test[320];
                char reports_parent[QO_PATH_MAX], out_dir[QO_PATH_MAX];
                int cli_rc;
                (void)snprintf(test, sizeof(test), "%s:%s", mode, expect->case_id);
                if (qa_path_join(reports_parent, sizeof(reports_parent), work_dir, "reports") != 0 ||
                    qa_path_join(out_dir, sizeof(out_dir), reports_parent, expect->case_id) != 0) {
                    QA_CHECK(&ctx, 0, "%s: report path too long", test);
                    continue;
                }
                cli_rc = run_cli(&ctx, test, cli_exe, c->manifest_path, out_dir);
                QA_CHECK(&ctx, cli_rc == 0, "%s: CLI run exit=%d expected 0", test, cli_rc);
                if (cli_rc != 0) continue;
                (void)qa_optics_verify_standard_report(&ctx, test, &c->manifest, &c->a, &c->b, out_dir, expect);
            }
        }
    }
    {
        const qa_optics_case_expect *pos = qa_optics_find_case_for_module(module, "improved");
        size_t ci, base_idx = case_count;
        for (ci = 0; ci < case_count; ++ci) {
            if (cases[ci].expect == pos) {
                base_idx = ci;
                break;
            }
        }
        if (base_idx < case_count) {
            char module_test[128];
            (void)snprintf(module_test, sizeof(module_test), "%s:%s", mode, pos->case_id);
            negs = qa_optics_negs(module, &neg_count);
            for (i = 0; i < neg_count; ++i) {
                run_negative(&ctx, module, module_test, cli_exe, &cases[base_idx], work_dir, &negs[i]);
            }
        } else {
            QA_CHECK(&ctx, 0, "%s: no positive base case for negatives", mode);
        }
    }
    rc = qa_ctx_finish(&ctx);
    free_cases(cases, case_count);
    return rc;
}
