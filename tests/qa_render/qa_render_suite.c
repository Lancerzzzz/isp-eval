#include "qa_render_suite.h"

#include "qa_render_expected.h"
#include "qa_render_features.h"
#include "qa_render_report.h"
#include "qa_render_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int qr_replace_manifest_value(char **text, const char *section, const char *key, const char *value,
                                     const char *label, qa_ctx *ctx, char *err, size_t err_size)
{
    char *out = NULL;
    if (qr_manifest_edit_value(*text, section, key, value, &out) != 0) {
        QA_CHECK(ctx, 0, "%s: failed to edit manifest [%s] %s", label, section, key);
        if (err && err_size) {
            (void)snprintf(err, err_size, "failed to edit [%s] %s", section, key);
        }
        return -1;
    }
    free(*text);
    *text = out;
    return 0;
}

static int qr_write_and_load_manifest(qa_ctx *ctx, const char *label, const char *manifest_path,
                                      const char *text, isp_eval_manifest *out, char *err, size_t err_size)
{
    isp_eval_error lerr;
    isp_eval_status st;
    if (qr_write_text(manifest_path, text, err, err_size) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot write mutated manifest: %s", label, err);
        return -1;
    }
    isp_eval_error_clear(&lerr);
    st = isp_eval_manifest_load_file(manifest_path, out, &lerr);
    if (st != ISP_EVAL_OK) {
        QA_CHECK(ctx, 0, "%s: mutated manifest failed to load: %s", label, lerr.message);
        if (err && err_size) {
            (void)snprintf(err, err_size, "mutated manifest failed to load: %s", lerr.message);
        }
        return -1;
    }
    return 0;
}

static int qr_prepare_negative(qa_ctx *ctx, const char *label, const qr_sample *base,
                               const qr_neg_expect *neg, const char *neg_dir, isp_eval_manifest *mm_out,
                               char *err, size_t err_size)
{
    const qr_module_expect *mod = base->mod;
    char manifest_path[QR_PATH_MAX];
    char *text = NULL;
    size_t text_size = 0;
    int kind = -1;
    const char *kind_name = NULL;
    char section[64];

    err[0] = '\0';
    if (qa_path_join(manifest_path, sizeof(manifest_path), neg_dir, "manifest.ini") != 0) {
        QA_CHECK(ctx, 0, "%s: negative manifest path too long", label);
        return -1;
    }
    if (qr_read_text_file(manifest_path, &text, &text_size, err, err_size) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read copied manifest: %s", label, err);
        return -1;
    }
    (void)text_size;
    if (neg->ref_index >= 0) {
        if (neg->ref_index >= mod->ref_count) {
            QA_CHECK(ctx, 0, "%s: bad negative ref_index %d", label, neg->ref_index);
            free(text);
            return -1;
        }
        kind = (int)mod->refs[neg->ref_index];
        kind_name = isp_eval_ref_kind_name((isp_eval_ref_kind)kind);
        (void)snprintf(section, sizeof(section), "ref.%s", kind_name);
    }

    switch (neg->action) {
    case QR_NEG_MISSING_REF: {
        char *out = NULL;
        if (qr_manifest_remove_section(text, section, &out) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot remove section [%s]", label, section);
            free(text);
            return -1;
        }
        free(text);
        text = out;
        break;
    }
    case QR_NEG_REF_SIZE_MISMATCH: {
        const isp_eval_ref_spec *ref = &base->m.refs[kind];
        uint32_t new_w = ref->source.width * 2u;
        uint32_t new_h = ref->source.height * 2u;
        char wstr[32], hstr[32];
        char rel[QR_PATH_MAX];
        char path[QR_PATH_MAX];
        unsigned char *rgb;
        uint64_t total;
        uint32_t x, y;
        if (new_w == 0u || new_h == 0u || new_w > 4096u || new_h > 4096u) {
            QA_CHECK(ctx, 0, "%s: ref mismatch dims invalid", label);
            free(text);
            return -1;
        }
        if (qr_raw_manifest_value(text, section, "path", rel, sizeof(rel)) != 1 ||
            !qr_relative_path_is_safe(rel)) {
            QA_CHECK(ctx, 0, "%s: cannot resolve raw ref path in [%s]", label, section);
            free(text);
            return -1;
        }
        if (qa_path_join(path, sizeof(path), neg_dir, rel) != 0) {
            QA_CHECK(ctx, 0, "%s: ref path too long", label);
            free(text);
            return -1;
        }
        total = (uint64_t)new_w * (uint64_t)new_h * 3u;
        rgb = (unsigned char *)malloc((size_t)total);
        if (rgb == NULL) {
            QA_CHECK(ctx, 0, "%s: out of memory for mismatch PPM", label);
            free(text);
            return -1;
        }
        for (y = 0; y < new_h; ++y) {
            for (x = 0; x < new_w; ++x) {
                unsigned char *p = rgb + ((size_t)y * new_w + x) * 3u;
                p[0] = (unsigned char)((x * 7u + y * 3u) & 0xFFu);
                p[1] = (unsigned char)((x * 2u + y * 11u + 40u) & 0xFFu);
                p[2] = (unsigned char)((x * 5u + y * 13u + 90u) & 0xFFu);
            }
        }
        if (qr_write_ppm(path, new_w, new_h, rgb, err, err_size) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write mismatch PPM: %s", label, err);
            free(rgb);
            free(text);
            return -1;
        }
        free(rgb);
        (void)snprintf(wstr, sizeof(wstr), "%u", (unsigned)new_w);
        (void)snprintf(hstr, sizeof(hstr), "%u", (unsigned)new_h);
        if (qr_replace_manifest_value(&text, section, "width", wstr, label, ctx, err, err_size) != 0 ||
            qr_replace_manifest_value(&text, section, "height", hstr, label, ctx, err, err_size) != 0) {
            free(text);
            return -1;
        }
        break;
    }
    case QR_NEG_SWITCH_UNCONFIRMED:
        if (qr_replace_manifest_value(&text, "case", "switch_confirmed", "no", label, ctx, err, err_size) != 0) {
            free(text);
            return -1;
        }
        break;
    case QR_NEG_MISSING_GUARD: {
        char *out = NULL;
        char roi_section[96];
        (void)snprintf(roi_section, sizeof(roi_section), "roi.%s", mod->guard_roi);
        if (qr_manifest_remove_section(text, roi_section, &out) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot remove guard section [%s]", label, roi_section);
            free(text);
            return -1;
        }
        free(text);
        text = out;
        break;
    }
    case QR_NEG_WRONG_FRAME: {
        char fstr[32];
        (void)snprintf(fstr, sizeof(fstr), "%u", (unsigned)base->m.arm_a.frames);
        if (qr_replace_manifest_value(&text, "case", "start_frame", fstr, label, ctx, err, err_size) != 0 ||
            qr_replace_manifest_value(&text, "case", "warmup_frames", "0", label, ctx, err, err_size) != 0) {
            free(text);
            return -1;
        }
        break;
    }
    case QR_NEG_INVALID_REF: {
        char *out = NULL;
        if (qr_manifest_replace_with_invalid_ref(text, kind_name, &out) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot replace [%s] with invalid ref block", label, section);
            free(text);
            return -1;
        }
        free(text);
        text = out;
        break;
    }
    case QR_NEG_GRID_DIMENSION_MISMATCH: {
        const isp_eval_ref_spec *ref = &base->m.refs[ISP_EVAL_REF_COLOR_CHART];
        char roi_section[96];
        char wstr[32], hstr[32];
        uint64_t min_w = (uint64_t)ref->chart_cols * (2u * (uint64_t)ref->chart_inset + 1u);
        uint64_t min_h = (uint64_t)ref->chart_rows * (2u * (uint64_t)ref->chart_inset + 1u);
        uint32_t bad_w = min_w > 1u ? (uint32_t)(min_w - 1u) : 1u;
        uint32_t bad_h = min_h > 1u ? (uint32_t)(min_h - 1u) : 1u;
        if (ref->chart_cols == 0u || ref->chart_rows == 0u || bad_w == 0u || bad_h == 0u) {
            QA_CHECK(ctx, 0, "%s: cannot construct invalid chart grid dimensions", label);
            free(text);
            return -1;
        }
        (void)snprintf(roi_section, sizeof(roi_section), "roi.%s", mod->primary_roi);
        (void)snprintf(wstr, sizeof(wstr), "%u", (unsigned)bad_w);
        (void)snprintf(hstr, sizeof(hstr), "%u", (unsigned)bad_h);
        if (qr_replace_manifest_value(&text, roi_section, "width", wstr, label, ctx, err, err_size) != 0 ||
            qr_replace_manifest_value(&text, roi_section, "height", hstr, label, ctx, err, err_size) != 0) {
            free(text);
            return -1;
        }
        break;
    }
    case QR_NEG_TRUNCATED_MEDIA:
    case QR_NEG_TRUNCATED_REF:
    case QR_NEG_DEGENERATE_REF:
    case QR_NEG_REFS_IDENTICAL:
    case QR_NEG_REF_EQUALS_INPUT:
        break;
    default:
        QA_CHECK(ctx, 0, "%s: unsupported negative action %d", label, (int)neg->action);
        free(text);
        return -1;
    }

    if (qr_write_and_load_manifest(ctx, label, manifest_path, text, mm_out, err, err_size) != 0) {
        free(text);
        return -1;
    }
    free(text);

    switch (neg->action) {
    case QR_NEG_TRUNCATED_MEDIA:
        if (qr_truncate_one_byte(mm_out->arm_b.path, err, err_size) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot truncate arm_b media: %s", label, err);
            return -1;
        }
        break;
    case QR_NEG_TRUNCATED_REF:
        if (qr_truncate_one_byte(mm_out->refs[kind].source.path, err, err_size) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot truncate ref.%s media: %s", label, kind_name, err);
            return -1;
        }
        break;
    case QR_NEG_DEGENERATE_REF: {
        uint32_t w = mm_out->refs[kind].source.width;
        uint32_t h = mm_out->refs[kind].source.height;
        uint64_t total = (uint64_t)w * (uint64_t)h * 3u;
        unsigned char *rgb = (unsigned char *)malloc((size_t)total);
        if (rgb == NULL) {
            QA_CHECK(ctx, 0, "%s: out of memory for degenerate PPM", label);
            return -1;
        }
        memset(rgb, 128, (size_t)total);
        if (qr_write_ppm(mm_out->refs[kind].source.path, w, h, rgb, err, err_size) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write degenerate PPM: %s", label, err);
            free(rgb);
            return -1;
        }
        free(rgb);
        break;
    }
    case QR_NEG_REFS_IDENTICAL: {
        unsigned char *data = NULL;
        size_t size = 0;
        if (mod->ref_count < 2) {
            QA_CHECK(ctx, 0, "%s: refs_identical requires >=2 refs", label);
            return -1;
        }
        if (qa_read_file(mm_out->refs[mod->refs[0]].source.path, &data, &size, err, err_size) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot read source ref for identical copy: %s", label, err);
            return -1;
        }
        if (qa_write_file(mm_out->refs[mod->refs[1]].source.path, data, size, err, err_size) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot overwrite second ref: %s", label, err);
            free(data);
            return -1;
        }
        free(data);
        break;
    }
    case QR_NEG_REF_EQUALS_INPUT: {
        int r;
        for (r = 0; r < mod->ref_count; ++r) {
            isp_eval_ref_kind rk = mod->refs[r];
            uint32_t src_frame = mm_out->start_frame;
            unsigned char *rgb = NULL;
            uint32_t w = mm_out->refs[rk].source.width;
            uint32_t h = mm_out->refs[rk].source.height;
            if (strcmp(mod->module, "adaptive_gamma") == 0 && rk == ISP_EVAL_REF_BRIGHT) {
                src_frame = mm_out->start_frame + mm_out->frame_count - 1u;
            }
            if (src_frame >= base->a.count) {
                QA_CHECK(ctx, 0, "%s: input frame %u unavailable for ref_equals_input", label,
                         (unsigned)src_frame);
                return -1;
            }
            if (base->a.frames[src_frame].width != w || base->a.frames[src_frame].height != h) {
                QA_CHECK(ctx, 0, "%s: input/target dims mismatch for ref_equals_input", label);
                return -1;
            }
            if (qr_image_to_rgb_buffer(&base->a.frames[src_frame], &rgb) != 0) {
                QA_CHECK(ctx, 0, "%s: out of memory converting arm_a to PPM", label);
                return -1;
            }
            if (qr_write_ppm(mm_out->refs[rk].source.path, w, h, rgb, err, err_size) != 0) {
                QA_CHECK(ctx, 0, "%s: cannot write input-equal ref: %s", label, err);
                free(rgb);
                return -1;
            }
            free(rgb);
        }
        break;
    }
    default:
        break;
    }
    return 0;
}

static void qr_execute_positive(qa_ctx *ctx, const char *label, const char *cli_exe,
                                const char *manifest_path, const char *out_dir, const char *module,
                                const char *case_id, qr_sample *keep_sample, qr_sample *tmp_sample,
                                int keep)
{
    char err[512];
    qr_sample *s = keep ? keep_sample : tmp_sample;
    int rc;
    err[0] = '\0';
    if (qr_sample_load(s, manifest_path, module, case_id, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: sample/CLI input load failed: %s", label, err);
        return;
    }
    qr_verify_sample_static(ctx, label, s);
    qr_verify_phenomena(ctx, label, s);
    rc = qr_run_cli(ctx, label, cli_exe, s->manifest_path, out_dir);
    QA_CHECK(ctx, rc == 0, "%s: CLI exit=%d expected 0", label, rc);
    if (rc == 0) {
        qr_verify_standard_report(ctx, label, &s->m, &s->a, &s->b, s->expect, out_dir);
    }
    if (!keep) {
        qr_sample_free(s);
    }
}

int qr_run_module_suite(const char *module, const char *cli_exe, const char *synth_render_exe,
                        const char *work_dir)
{
    qa_ctx ctx;
    char test_name[128];
    char err[512];
    char *paths = NULL;
    char *case_paths = NULL;
    int found[QR_CASE_COUNT];
    const qr_module_expect *mod;
    const qr_case_expect *pos_case;
    char samples_dir[QR_PATH_MAX];
    char base_manifest[QR_PATH_MAX];
    char base_dir[QR_PATH_MAX];
    char reports_dir[QR_PATH_MAX];
    char neg_root[QR_PATH_MAX];
    qr_sample base_sample;
    qr_sample tmp_sample;
    size_t manifest_count = 0;
    size_t i;
    size_t neg_count = 0;
    const qr_neg_expect *negs;

    (void)snprintf(test_name, sizeof(test_name), "qa_render.%s", module);
    qa_ctx_init(&ctx, test_name);
    memset(&base_sample, 0, sizeof(base_sample));
    memset(&tmp_sample, 0, sizeof(tmp_sample));
    mod = qr_find_module(module);
    pos_case = qr_case_for_module_behavior(module, QR_BEHAVIOR_IMPROVED);
    if (mod == NULL || pos_case == NULL) {
        QA_CHECK(&ctx, 0, "%s: unknown module", test_name);
        return qa_ctx_finish(&ctx);
    }
    if (qr_fresh_dir(work_dir, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot create work dir: %s", test_name, err);
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(samples_dir, sizeof(samples_dir), work_dir, "samples") != 0 ||
        qa_path_join(reports_dir, sizeof(reports_dir), work_dir, "reports") != 0 ||
        qa_path_join(neg_root, sizeof(neg_root), work_dir, "neg") != 0) {
        QA_CHECK(&ctx, 0, "%s: work subdirectory path too long", test_name);
        return qa_ctx_finish(&ctx);
    }
    if (qa_ensure_dir(reports_dir, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot create reports dir: %s", test_name, err);
        return qa_ctx_finish(&ctx);
    }

    {
        char gen_err[256];
        gen_err[0] = '\0';
        if (qa_run_generator(synth_render_exe, samples_dir, gen_err, sizeof(gen_err)) != 0) {
            QA_CHECK(&ctx, 0, "%s: isp_eval_synth_render --out failed: %s", test_name, gen_err);
            return qa_ctx_finish(&ctx);
        }
    }
    QA_CHECK(&ctx, qa_dir_exists(samples_dir), "%s: generator did not create samples dir", test_name);

    paths = (char *)malloc((size_t)QR_MANIFEST_MAX * QR_PATH_MAX);
    case_paths = (char *)malloc((size_t)QR_CASE_COUNT * QR_PATH_MAX);
    if (paths == NULL || case_paths == NULL) {
        QA_CHECK(&ctx, 0, "%s: out of memory for manifest inventory", test_name);
        free(paths);
        free(case_paths);
        return qa_ctx_finish(&ctx);
    }
    memset(found, 0, sizeof(found));
    err[0] = '\0';
    if (qr_find_manifests(samples_dir, (char (*)[QR_PATH_MAX])paths, (size_t)QR_MANIFEST_MAX, &manifest_count,
                          err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot scan generator output: %s", test_name, err);
    }
    QA_CHECK(&ctx, manifest_count == (size_t)QR_CASE_COUNT,
             "%s: generator produced %lu manifests, expected frozen %d cases", test_name,
             (unsigned long)manifest_count, QR_CASE_COUNT);
    for (i = 0; i < manifest_count; ++i) {
        const char *mpath = paths + i * (size_t)QR_PATH_MAX;
        isp_eval_manifest lm;
        isp_eval_error lerr;
        isp_eval_status st;
        const qr_case_expect *ce;
        size_t idx;
        memset(&lm, 0, sizeof(lm));
        isp_eval_error_clear(&lerr);
        st = isp_eval_manifest_load_file(mpath, &lm, &lerr);
        QA_CHECK(&ctx, st == ISP_EVAL_OK, "%s: generated manifest '%s' failed to load: %s", test_name, mpath,
                 lerr.message);
        if (st != ISP_EVAL_OK) {
            continue;
        }
        ce = qr_find_case(lm.case_id);
        QA_CHECK(&ctx, ce != NULL, "%s: generated manifest has unknown case_id '%s'", test_name, lm.case_id);
        if (ce == NULL) {
            continue;
        }
        QA_CHECK(&ctx, strcmp(isp_eval_module_name(lm.module), ce->module) == 0,
                 "%s: case '%s' manifest module '%s' expected '%s'", test_name, lm.case_id,
                 isp_eval_module_name(lm.module), ce->module);
        QA_CHECK(&ctx, lm.provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK,
                 "%s: case '%s' provenance must be synthetic_selfcheck", test_name, lm.case_id);
        for (idx = 0; idx < (size_t)QR_CASE_COUNT; ++idx) {
            const qr_case_expect *all = qr_cases(NULL);
            if (strcmp(all[idx].case_id, lm.case_id) == 0) {
                break;
            }
        }
        if (idx >= (size_t)QR_CASE_COUNT) {
            continue;
        }
        QA_CHECK(&ctx, !found[idx], "%s: duplicate generated case_id '%s'", test_name, lm.case_id);
        if (!found[idx]) {
            found[idx] = 1;
            memcpy(case_paths + idx * (size_t)QR_PATH_MAX, mpath, strlen(mpath) + 1u);
        }
    }
    for (i = 0; i < (size_t)QR_CASE_COUNT; ++i) {
        if (!found[i]) {
            const qr_case_expect *all = qr_cases(NULL);
            QA_CHECK(&ctx, 0, "%s: generator output missing frozen case '%s'", test_name, all[i].case_id);
        }
    }
    {
        size_t k;
        int present = 0;
        for (k = 0; k < (size_t)QR_CASE_COUNT; ++k) {
            present += found[k] ? 1 : 0;
        }
        (void)printf("  inventory: %lu generated manifests, %d/%d frozen cases present (27 new v0.4 scenarios)\n",
                     (unsigned long)manifest_count, present, QR_CASE_COUNT);
    }

    {
        size_t pidx;
        for (pidx = 0; pidx < (size_t)QR_CASE_COUNT; ++pidx) {
            if (strcmp(qr_cases(NULL)[pidx].case_id, pos_case->case_id) == 0) {
                break;
            }
        }
        if (pidx >= (size_t)QR_CASE_COUNT || !found[pidx]) {
            QA_CHECK(&ctx, 0, "%s: positive case '%s' not generated", test_name, pos_case->case_id);
            free(paths);
            free(case_paths);
            return qa_ctx_finish(&ctx);
        }
        memcpy(base_manifest, case_paths + pidx * (size_t)QR_PATH_MAX, QR_PATH_MAX);
    }
    if (qr_dirname(base_manifest, base_dir, sizeof(base_dir)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot resolve base case dir", test_name);
        free(paths);
        free(case_paths);
        return qa_ctx_finish(&ctx);
    }

    /* 3 normal cases for this module (A==B nochange, improved, improved_with_cost). */
    {
        static const qr_behavior order[3] = {QR_BEHAVIOR_IMPROVED, QR_BEHAVIOR_SIDE_EFFECT,
                                             QR_BEHAVIOR_NOCHANGE};
        size_t oi;
        for (oi = 0; oi < 3u; ++oi) {
            const qr_case_expect *ce = qr_case_for_module_behavior(module, order[oi]);
            size_t idx;
            char label[192];
            char out_dir[QR_PATH_MAX];
            int keep = 0;
            for (idx = 0; idx < (size_t)QR_CASE_COUNT; ++idx) {
                if (strcmp(qr_cases(NULL)[idx].case_id, ce->case_id) == 0) {
                    break;
                }
            }
            if (idx >= (size_t)QR_CASE_COUNT || !found[idx]) {
                QA_CHECK(&ctx, 0, "%s: required case '%s' missing from generator output", test_name,
                         ce->case_id);
                continue;
            }
            (void)snprintf(label, sizeof(label), "%s/%s", module, ce->case_id);
            if (qa_path_join(out_dir, sizeof(out_dir), reports_dir, ce->case_id) != 0) {
                QA_CHECK(&ctx, 0, "%s: report path too long", label);
                continue;
            }
            /* Keep the positive case sample alive to reuse its arms for negatives. */
            keep = order[oi] == QR_BEHAVIOR_IMPROVED ? 1 : 0;
            (void)printf("  normal %s (expected %s/%s/%s)\n", label, ce->expected_verdict,
                         ce->expected_side_effect, ce->expected_verdict_reason);
            qr_execute_positive(&ctx, label, cli_exe, case_paths + idx * (size_t)QR_PATH_MAX, out_dir, module,
                                ce->case_id, &base_sample, &tmp_sample, keep);
        }
    }

    /* Negative cases for this module: must never be accepted as improved. */
    negs = qr_negs_for_module(module, &neg_count);
    if (base_sample.mod == NULL || base_sample.a.count == 0u || base_sample.m.arm_a.width == 0u) {
        QA_CHECK(&ctx, 0, "%s: base positive sample unavailable; cannot construct %lu negatives", test_name,
                 (unsigned long)neg_count);
        free(paths);
        free(case_paths);
        return qa_ctx_finish(&ctx);
    }
    for (i = 0; i < neg_count; ++i) {
        const qr_neg_expect *ng = &negs[i];
        char neg_dir[QR_PATH_MAX];
        char neg_manifest[QR_PATH_MAX];
        char neg_out[QR_PATH_MAX];
        char label[192];
        char nerr[512];
        isp_eval_manifest mm;
        int cli_rc;
        if (qa_path_join(neg_dir, sizeof(neg_dir), neg_root, ng->kind_name) != 0 ||
            qa_path_join(neg_manifest, sizeof(neg_manifest), neg_dir, "manifest.ini") != 0 ||
            qa_path_join(neg_out, sizeof(neg_out), neg_dir, "report") != 0) {
            QA_CHECK(&ctx, 0, "%s: negative path too long", test_name);
            continue;
        }
        (void)snprintf(label, sizeof(label), "%s/neg_%s", module, ng->kind_name);
        nerr[0] = '\0';
        if (qr_fresh_dir(neg_dir, nerr, sizeof(nerr)) != 0 || qa_copy_dir(base_dir, neg_dir, nerr, sizeof(nerr)) != 0) {
            QA_CHECK(&ctx, 0, "%s: cannot copy base sample to negative dir: %s", label, nerr);
            continue;
        }
        memset(&mm, 0, sizeof(mm));
        if (qr_prepare_negative(&ctx, label, &base_sample, ng, neg_dir, &mm, nerr, sizeof(nerr)) != 0) {
            continue;
        }
        cli_rc = qr_run_cli(&ctx, label, cli_exe, neg_manifest, neg_out);
        QA_CHECK(&ctx, cli_rc == ng->expected_exit, "%s: CLI exit=%d expected %d", label, cli_rc,
                 ng->expected_exit);
        if (ng->expected_exit == 3) {
            if (cli_rc >= 0) {
                (void)qr_verify_no_report(&ctx, label, neg_out);
            }
        } else if (cli_rc == 0) {
            (void)qr_verify_unverified_report(&ctx, label, &mm, &base_sample.a, &base_sample.b, ng, module,
                                              neg_out);
        }
    }

    qr_sample_free(&base_sample);
    free(paths);
    free(case_paths);
    return qa_ctx_finish(&ctx);
}
