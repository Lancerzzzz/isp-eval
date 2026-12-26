#include "qa_detail_suite.h"

#include "qa_detail_expected.h"
#include "qa_detail_features.h"
#include "qa_detail_report.h"
#include "qa_detail_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define QD_MAX_CASES 8u

typedef struct qd_case {
    char manifest_path[QD_PATH_MAX];
    char case_dir[QD_PATH_MAX];
    isp_eval_manifest manifest;
    qa_images a;
    qa_images b;
    qd_features features;
    int features_ok;
    int behavior;
    int class_ok;
    char class_diag[1024];
    int valid;
} qd_case;

static int qd_run_cli(qa_ctx *ctx, const char *test, const char *cli_exe, const char *manifest_path,
                      const char *out_dir)
{
    const char *args[7];
    char err[512];
    int rc;
    err[0] = '\0';
    if (qd_remove_tree(out_dir) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot clean CLI output dir '%s'", test, out_dir);
        return -1;
    }
    if (qd_ensure_parent_dir(out_dir, err, sizeof(err)) != 0) {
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
    if (rc < 0) {
        QA_CHECK(ctx, 0, "%s: CLI spawn failed: %s", test, err);
    }
    return rc;
}

static int qd_validate_sample_manifest(qa_ctx *ctx, const char *test, const char *raw_text,
                                       const isp_eval_manifest *m)
{
    size_t i;
    size_t primary_count = 0;
    size_t guard_count = 0;
    const char *section_names[2] = {"arm_a", "arm_b"};
    const isp_eval_source_spec *sources[2] = {&m->arm_a, &m->arm_b};
    int ok = 1;

    QA_CHECK(ctx, m->module != ISP_EVAL_MODULE_UNKNOWN, "%s: manifest module unknown", test);
    QA_CHECK(ctx, m->provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK,
             "%s: sample provenance='%s' expected synthetic_selfcheck", test,
             isp_eval_provenance_name(m->provenance));
    QA_CHECK(ctx, m->switch_confirmed, "%s: sample switch_confirmed must be yes", test);
    QA_CHECK(ctx, m->start_frame == 0u && m->frame_count == 1u && m->warmup_frames == 0u,
             "%s: detail samples require start_frame=0 frame_count=1 warmup_frames=0 (got %u/%u/%u)", test,
             (unsigned)m->start_frame, (unsigned)m->frame_count, (unsigned)m->warmup_frames);
    QA_CHECK(ctx, m->arm_a.format == ISP_EVAL_PIX_NV12 && m->arm_b.format == ISP_EVAL_PIX_NV12,
             "%s: detail samples require NV12 arm_a and arm_b", test);
    QA_CHECK(ctx, m->arm_a.width == m->arm_b.width && m->arm_a.height == m->arm_b.height &&
                     m->arm_a.frames == m->arm_b.frames && m->arm_a.range == m->arm_b.range &&
                     m->arm_a.matrix == m->arm_b.matrix,
             "%s: arm_a/arm_b metadata must match", test);
    QA_CHECK(ctx, m->arm_a.width >= 2u && m->arm_a.height >= 2u && (m->arm_a.width % 2u) == 0u &&
                     (m->arm_a.height % 2u) == 0u,
             "%s: NV12 dimensions must be even and >=2 (got %ux%u)", test, (unsigned)m->arm_a.width,
             (unsigned)m->arm_a.height);
    QA_CHECK(ctx, m->arm_a.frames == 1u, "%s: detail samples require frames=1 (got %u)", test,
             (unsigned)m->arm_a.frames);

    for (i = 0; i < 2u; ++i) {
        const isp_eval_source_spec *s = sources[i];
        char raw_path[1024];
        int rr;
        uint64_t expected_size;
        uint64_t actual_size = 0;
        rr = qd_raw_manifest_value(raw_text, section_names[i], "path", raw_path, sizeof(raw_path));
        QA_CHECK(ctx, rr == 1, "%s: raw manifest [%s] path missing/duplicated", test, section_names[i]);
        if (rr == 1) {
            QA_CHECK(ctx, raw_path[0] != '\0' && !qd_path_is_absolute(raw_path),
                     "%s: raw manifest [%s] path='%s' must be relative", test, section_names[i], raw_path);
            QA_CHECK(ctx, strchr(raw_path, ':') == NULL, "%s: raw [%s] path='%s' contains ':'", test,
                     section_names[i], raw_path);
        }
        QA_CHECK(ctx, s->stride_y >= s->width && s->stride_uv >= s->width && (s->stride_uv % 2u) == 0u,
                 "%s: [%s] invalid NV12 stride/width", test, section_names[i]);
        expected_size = (uint64_t)s->stride_y * s->height + (uint64_t)s->stride_uv * (s->height / 2u);
        expected_size *= (uint64_t)s->frames;
        if (qa_file_size(s->path, &actual_size) != 0) {
            QA_CHECK(ctx, 0, "%s: [%s] media file missing: %s", test, section_names[i], s->path);
            ok = 0;
        } else {
            QA_CHECK(ctx, actual_size == expected_size, "%s: [%s] file size=%lu expected %lu", test,
                     section_names[i], (unsigned long)actual_size, (unsigned long)expected_size);
            if (actual_size != expected_size) {
                ok = 0;
            }
        }
    }

    QA_CHECK(ctx, m->roi_count >= 2u && m->roi_count <= ISP_EVAL_MAX_ROIS,
             "%s: expected 2..16 ROIs (primary + guard), got %lu", test, (unsigned long)m->roi_count);
    for (i = 0; i < m->roi_count; ++i) {
        const isp_eval_roi *roi = &m->rois[i];
        if (roi->role == ISP_EVAL_ROI_PRIMARY) {
            ++primary_count;
        } else if (roi->role == ISP_EVAL_ROI_GUARD) {
            ++guard_count;
        }
        QA_CHECK(ctx, roi->width >= 1u && roi->height >= 1u, "%s: ROI '%s' has empty size", test, roi->name);
        QA_CHECK(ctx, (uint64_t)roi->x + (uint64_t)roi->width <= (uint64_t)m->arm_a.width &&
                         (uint64_t)roi->y + (uint64_t)roi->height <= (uint64_t)m->arm_a.height,
                 "%s: ROI '%s' out of frame bounds", test, roi->name);
    }
    QA_CHECK(ctx, primary_count >= 1u, "%s: sample must have >=1 primary ROI", test);
    QA_CHECK(ctx, guard_count >= 1u, "%s: sample must have >=1 guard ROI", test);
    return ok;
}

static void free_cases(qd_case *cases, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i) {
        qa_images_free(&cases[i].a);
        qa_images_free(&cases[i].b);
    }
    free(cases);
}

static size_t find_case_by_behavior(const qd_case *cases, size_t count, int behavior)
{
    size_t i;
    for (i = 0; i < count; ++i) {
        if (cases[i].class_ok && cases[i].behavior == behavior) {
            return i;
        }
    }
    return count;
}

static void run_negative(qa_ctx *ctx, const char *base_test, const char *module, const char *cli_exe,
                         const qd_case *base, const char *work_dir, qd_neg_kind kind,
                         const qd_neg_expect *neg_expect)
{
    char test[256];
    char neg_parent[QD_PATH_MAX];
    char neg_dir[QD_PATH_MAX];
    char neg_manifest[QD_PATH_MAX];
    char out_dir[QD_PATH_MAX];
    unsigned char *text = NULL;
    size_t text_size = 0;
    char *edited = NULL;
    char err[512];
    isp_eval_manifest mneg;
    isp_eval_error lerr;
    isp_eval_status lst;
    int rc;

    (void)base_test;
    (void)module;
    (void)snprintf(test, sizeof(test), "%s:neg_%s", base_test, neg_expect->kind_name);
    if (qa_path_join(neg_parent, sizeof(neg_parent), work_dir, "negatives") != 0 ||
        qa_path_join(neg_dir, sizeof(neg_dir), neg_parent, neg_expect->kind_name) != 0 ||
        qa_path_join(neg_manifest, sizeof(neg_manifest), neg_dir, "manifest.ini") != 0 ||
        qa_path_join(out_dir, sizeof(out_dir), neg_dir, "report") != 0) {
        QA_CHECK(ctx, 0, "%s: negative path too long", test);
        return;
    }
    err[0] = '\0';
    if (qd_ensure_parent_dir(neg_dir, err, sizeof(err)) != 0 || qd_fresh_dir(neg_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot create negative dir: %s", test, err);
        return;
    }
    if (qa_copy_dir(base->case_dir, neg_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot copy base case: %s", test, err);
        return;
    }
    /* qa_copy_dir creates neg_dir and copies manifest.ini + relative media. */
    if (qa_read_file(neg_manifest, &text, &text_size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read copied manifest: %s", test, err);
        return;
    }

    if (kind == QD_NEG_SWITCH) {
        if (qd_manifest_edit_value((const char *)text, "case", "switch_confirmed", "no", &edited) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot flip switch_confirmed", test);
            free(text);
            return;
        }
        if (qd_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write negative manifest: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (kind == QD_NEG_MISSING_GUARD) {
        size_t removed = 0;
        if (qd_manifest_remove_guard_sections((const char *)text, &base->manifest, &edited, &removed) != 0 ||
            removed == 0u) {
            QA_CHECK(ctx, 0, "%s: cannot remove guard ROI sections", test);
            free(text);
            free(edited);
            return;
        }
        if (qd_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write negative manifest: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (kind == QD_NEG_AB_MISMATCH) {
        if (qd_manifest_toggle_arm_b_matrix((const char *)text, &edited) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot toggle arm_b matrix", test);
            free(text);
            return;
        }
        if (qd_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write negative manifest: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (kind == QD_NEG_GUARD_OOB) {
        size_t gi;
        const char *guard_name = NULL;
        char section[96];
        char width_value[32];
        for (gi = 0; gi < base->manifest.roi_count; ++gi) {
            if (base->manifest.rois[gi].role == ISP_EVAL_ROI_GUARD) {
                guard_name = base->manifest.rois[gi].name;
                break;
            }
        }
        if (guard_name == NULL) {
            QA_CHECK(ctx, 0, "%s: base case has no guard ROI for out-of-bounds negative", test);
            free(text);
            return;
        }
        (void)snprintf(section, sizeof(section), "roi.%s", guard_name);
        (void)snprintf(width_value, sizeof(width_value), "%u", (unsigned)(base->manifest.arm_a.width + 4u));
        if (qd_manifest_edit_value((const char *)text, section, "width", width_value, &edited) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot set guard ROI width out of bounds", test);
            free(text);
            return;
        }
        if (qd_write_text(neg_manifest, edited, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write negative manifest: %s", test, err);
            free(text);
            free(edited);
            return;
        }
    } else if (kind == QD_NEG_TRUNCATED) {
        char raw_path[1024];
        char media_path[QD_PATH_MAX];
        unsigned char *media = NULL;
        size_t media_size = 0;
        if (qd_raw_manifest_value((const char *)text, "arm_b", "path", raw_path, sizeof(raw_path)) != 1) {
            QA_CHECK(ctx, 0, "%s: cannot read arm_b relative path", test);
            free(text);
            return;
        }
        if (qa_path_join(media_path, sizeof(media_path), neg_dir, raw_path) != 0 ||
            qa_read_file(media_path, &media, &media_size, err, sizeof(err)) != 0 || media_size == 0u) {
            QA_CHECK(ctx, 0, "%s: cannot read copied arm_b media for truncation: %s", test, err);
            free(text);
            free(media);
            return;
        }
        if (qa_write_file(media_path, media, media_size - 1u, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write truncated media: %s", test, err);
            free(text);
            free(media);
            return;
        }
        free(media);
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
    if (kind == QD_NEG_TRUNCATED) {
        QA_CHECK(ctx, lst == ISP_EVAL_OK, "%s: truncated manifest itself should still load (%s): %s", test,
                 isp_eval_status_name(lst), lerr.message);
        rc = qd_run_cli(ctx, test, cli_exe, neg_manifest, out_dir);
        QA_CHECK(ctx, rc == neg_expect->expect_exit, "%s: CLI exit=%d expected %d", test, rc,
                 neg_expect->expect_exit);
        (void)qd_verify_no_report(ctx, test, out_dir);
        return;
    }
    if (lst != ISP_EVAL_OK) {
        QA_CHECK(ctx, 0, "%s: negative manifest failed to load (%s): %s", test, isp_eval_status_name(lst),
                 lerr.message);
        return;
    }
    if (kind == QD_NEG_SWITCH) {
        QA_CHECK(ctx, !mneg.switch_confirmed, "%s: negative manifest still switch_confirmed=yes", test);
    } else if (kind == QD_NEG_MISSING_GUARD) {
        size_t i;
        int guard_left = 0;
        int primary_left = 0;
        for (i = 0; i < mneg.roi_count; ++i) {
            if (mneg.rois[i].role == ISP_EVAL_ROI_GUARD) {
                ++guard_left;
            } else if (mneg.rois[i].role == ISP_EVAL_ROI_PRIMARY) {
                ++primary_left;
            }
        }
        QA_CHECK(ctx, guard_left == 0 && primary_left >= 1, "%s: missing-guard manifest still has guard=%d primary=%d",
                 test, guard_left, primary_left);
    } else if (kind == QD_NEG_AB_MISMATCH) {
        QA_CHECK(ctx, mneg.arm_a.matrix != mneg.arm_b.matrix, "%s: arm_a/arm_b matrix still equal", test);
    } else if (kind == QD_NEG_GUARD_OOB) {
        size_t gi;
        int found_oob = 0;
        for (gi = 0; gi < mneg.roi_count; ++gi) {
            const isp_eval_roi *roi = &mneg.rois[gi];
            if (roi->role == ISP_EVAL_ROI_GUARD &&
                ((uint64_t)roi->x + roi->width > mneg.arm_a.width ||
                 (uint64_t)roi->y + roi->height > mneg.arm_a.height)) {
                found_oob = 1;
            }
        }
        QA_CHECK(ctx, found_oob, "%s: guard ROI is not out of bounds after edit", test);
    }

    rc = qd_run_cli(ctx, test, cli_exe, neg_manifest, out_dir);
    QA_CHECK(ctx, rc == neg_expect->expect_exit, "%s: CLI exit=%d expected %d", test, rc,
             neg_expect->expect_exit);
    if (rc != neg_expect->expect_exit) {
        return;
    }
    if (kind == QD_NEG_SWITCH) {
        (void)qd_verify_unverified_report(ctx, test, &mneg, &base->a, &base->b, out_dir,
                                          "switch_not_confirmed", NULL, 1, 1, 1);
    } else if (kind == QD_NEG_MISSING_GUARD) {
        (void)qd_verify_unverified_report(ctx, test, &mneg, &base->a, &base->b, out_dir,
                                          "side_effect_not_measured", "missing_roi:guard", 1, 1, 1);
    } else if (kind == QD_NEG_AB_MISMATCH) {
        (void)qd_verify_unverified_report(ctx, test, &mneg, &base->a, &base->b, out_dir, "ab_mismatch", NULL, 0,
                                          0, 0);
    } else if (kind == QD_NEG_GUARD_OOB) {
        (void)qd_verify_unverified_report(ctx, test, &mneg, &base->a, &base->b, out_dir, "invalid_roi", NULL, 0,
                                          0, 0);
    }
}

int qd_run_module_suite(const char *module, const char *cli_exe, const char *synth_detail_exe,
                        const char *work_dir)
{
    char mode[64];
    qa_ctx ctx;
    char err[512];
    char samples_dir[QD_PATH_MAX];
    char **manifest_paths = NULL;
    size_t manifest_count = 0;
    qd_case *cases = NULL;
    size_t case_count = 0;
    size_t i;
    size_t behavior_index[QD_BEHAVIOR_COUNT];
    size_t behavior_counts[QD_BEHAVIOR_COUNT];
    size_t base_index;
    const qd_neg_expect *negs;
    size_t neg_count = 0;
    int rc = 0;

    (void)snprintf(mode, sizeof(mode), "qa_detail.%s", module);
    qa_ctx_init(&ctx, mode);
    err[0] = '\0';

    if (qd_fresh_dir(work_dir, err, sizeof(err)) != 0) {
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
        (void)printf("qa %s: generating samples with '%s' into '%s'\n", mode, synth_detail_exe, samples_dir);
        grc = qa_spawn(synth_detail_exe, args, err, sizeof(err));
        QA_CHECK(&ctx, grc == 0, "%s: generator isp_eval_synth_detail failed (rc=%d): %s", mode, grc, err);
        if (grc != 0) {
            return qa_ctx_finish(&ctx);
        }
    }

    manifest_paths = (char **)calloc(QD_MANIFEST_MAX, sizeof(char *));
    if (manifest_paths == NULL) {
        QA_CHECK(&ctx, 0, "%s: out of memory", mode);
        return qa_ctx_finish(&ctx);
    }
    {
        static char flat_paths[QD_MANIFEST_MAX][QD_PATH_MAX];
        size_t sc = 0;
        err[0] = '\0';
        if (qd_find_manifests(samples_dir, flat_paths, QD_MANIFEST_MAX, &sc, err, sizeof(err)) != 0) {
            QA_CHECK(&ctx, 0, "%s: cannot scan generated samples: %s", mode, err);
            free(manifest_paths);
            return qa_ctx_finish(&ctx);
        }
        QA_CHECK(&ctx, sc > 0u, "%s: generator produced no manifest.ini under '%s'", mode, samples_dir);
        manifest_count = sc;
        for (i = 0; i < sc; ++i) {
            manifest_paths[i] = flat_paths[i];
        }
    }

    cases = (qd_case *)calloc(QD_MAX_CASES, sizeof(qd_case));
    if (cases == NULL) {
        QA_CHECK(&ctx, 0, "%s: out of memory", mode);
        free(manifest_paths);
        return qa_ctx_finish(&ctx);
    }

    for (i = 0; i < manifest_count; ++i) {
        isp_eval_manifest m;
        isp_eval_error lerr;
        isp_eval_status st;
        char raw_err[256];
        unsigned char *raw_text = NULL;
        size_t raw_size = 0;
        char test_label[256];

        memset(&m, 0, sizeof(m));
        isp_eval_error_clear(&lerr);
        st = isp_eval_manifest_load_file(manifest_paths[i], &m, &lerr);
        (void)snprintf(test_label, sizeof(test_label), "%s:%s", mode, manifest_paths[i]);
        if (st != ISP_EVAL_OK) {
            QA_CHECK(&ctx, 0, "%s: generated manifest failed to load (%s): %s", test_label,
                     isp_eval_status_name(st), lerr.message);
            continue;
        }
        if (strcmp(isp_eval_module_name(m.module), module) != 0) {
            continue;
        }
        if (case_count >= QD_MAX_CASES) {
            QA_CHECK(&ctx, 0, "%s: too many generated cases for module %s", mode, module);
            break;
        }
        {
            qd_case *c = &cases[case_count];
            memset(c, 0, sizeof(*c));
            (void)snprintf(c->manifest_path, sizeof(c->manifest_path), "%s", manifest_paths[i]);
            if (qd_dirname(manifest_paths[i], c->case_dir, sizeof(c->case_dir)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot resolve case dir", test_label);
                continue;
            }
            c->manifest = m;
            raw_err[0] = '\0';
            if (qa_read_file(c->manifest_path, &raw_text, &raw_size, raw_err, sizeof(raw_err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot read manifest text: %s", test_label, raw_err);
                continue;
            }
            c->valid = qd_validate_sample_manifest(&ctx, test_label, (const char *)raw_text, &c->manifest);
            free(raw_text);
            if (!c->valid) {
                continue;
            }
            raw_err[0] = '\0';
            if (qa_source_read_all(&c->manifest.arm_a, NULL, &c->a, raw_err, sizeof(raw_err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot read arm_a pixels: %s", test_label, raw_err);
                continue;
            }
            if (qa_source_read_all(&c->manifest.arm_b, NULL, &c->b, raw_err, sizeof(raw_err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot read arm_b pixels: %s", test_label, raw_err);
                qa_images_free(&c->a);
                continue;
            }
            QA_CHECK(&ctx, c->a.count == 1u && c->b.count == 1u, "%s: expected single-frame A/B images", test_label);
            qd_compute_features(&c->a.frames[0], &c->b.frames[0], &c->manifest, &c->features);
            c->features_ok = 1;
            ++case_count;
        }
    }

    QA_CHECK(&ctx, case_count == 3u, "%s: expected exactly 3 generated cases (target improved/nochange/cost), "
             "found %lu for module '%s'", mode, (unsigned long)case_count, module);
    if (case_count != 3u) {
        free_cases(cases, case_count);
        free(manifest_paths);
        return qa_ctx_finish(&ctx);
    }

    memset(behavior_counts, 0, sizeof(behavior_counts));
    for (i = 0; i < case_count; ++i) {
        qd_case *c = &cases[i];
        if (!c->features_ok) {
            c->class_ok = 0;
            (void)snprintf(c->class_diag, sizeof(c->class_diag), "input images unavailable");
            continue;
        }
        c->behavior = -1;
        c->class_diag[0] = '\0';
        if (qd_classify_input(module, &c->features, &c->behavior, c->class_diag, sizeof(c->class_diag)) != 0) {
            c->class_ok = 0;
        } else {
            c->class_ok = 1;
            if (c->behavior >= 0 && c->behavior < (int)QD_BEHAVIOR_COUNT) {
                ++behavior_counts[(size_t)c->behavior];
            }
        }
        (void)printf("qa %s: input-classified case '%s' -> %s (%s)\n", mode, c->manifest.case_id,
                     c->class_ok ? qd_behavior_id((qd_behavior)c->behavior) : "AMBIGUOUS", c->class_diag);
    }
    for (i = 0; i < (size_t)QD_BEHAVIOR_COUNT; ++i) {
        QA_CHECK(&ctx, behavior_counts[i] == 1u,
                 "%s: expected exactly one case input-classified as %s, got %lu", mode,
                 qd_behavior_id((qd_behavior)i), (unsigned long)behavior_counts[i]);
        behavior_index[i] = find_case_by_behavior(cases, case_count, (int)i);
    }
    if (behavior_counts[0] != 1u || behavior_counts[1] != 1u || behavior_counts[2] != 1u) {
        for (i = 0; i < case_count; ++i) {
            (void)printf("qa %s: DIAG case %s (%s): %s\n", mode, cases[i].manifest.case_id,
                         cases[i].manifest_path, cases[i].class_diag);
        }
        free_cases(cases, case_count);
        free(manifest_paths);
        return qa_ctx_finish(&ctx);
    }

    for (i = 0; i < (size_t)QD_BEHAVIOR_COUNT; ++i) {
        qd_behavior behavior = (qd_behavior)i;
        size_t idx = behavior_index[i];
        qd_case *c = &cases[idx];
        const qd_case_expect *expect = qd_find_case_expect(module, behavior);
        char test[320];
        char reports_parent[QD_PATH_MAX];
        char out_dir[QD_PATH_MAX];
        size_t guard_count = 0;
        size_t ri;
        int cli_rc;

        (void)snprintf(test, sizeof(test), "%s:%s:%s", mode, c->manifest.case_id, qd_behavior_id(behavior));
        QA_CHECK(&ctx, expect != NULL, "%s: no frozen expectation for module/behavior", test);
        if (expect == NULL) {
            continue;
        }
        for (ri = 0; ri < c->manifest.roi_count; ++ri) {
            if (c->manifest.rois[ri].role == ISP_EVAL_ROI_GUARD) {
                ++guard_count;
            }
        }
        QA_CHECK(&ctx, guard_count >= 1u, "%s: no guard ROI to verify protection region", test);
        if (behavior == QD_BEHAVIOR_COST) {
            QA_CHECK(&ctx, c->features.g_worst_luma_mae >= 3.0 || c->features.g_worst_chroma_mae >= 3.0 ||
                             c->features.g_worst_luma_grad_loss >= 0.20 ||
                             c->features.g_worst_chroma_grad_loss >= 0.20 ||
                             c->features.g_worst_bright_loss >= 0.30 ||
                             c->features.g_worst_bright_gain >= 0.30 ||
                             (c->features.g_worst_luma_noise_increase >= 0.20 &&
                              c->features.g_worst_luma_noise_delta >= 0.5),
                     "%s: cost guard region lacks obvious independent input degradation", test);
        } else {
            QA_CHECK(&ctx, c->features.g_worst_luma_mae <= 2.0 && c->features.g_worst_chroma_mae <= 2.0 &&
                             c->features.g_worst_luma_grad_loss <= 0.10 &&
                             c->features.g_worst_chroma_grad_loss <= 0.10,
                     "%s: guard region changed despite expected clean/protected behavior", test);
        }
        if (qa_path_join(reports_parent, sizeof(reports_parent), work_dir, "reports") != 0 ||
            qa_path_join(out_dir, sizeof(out_dir), reports_parent, c->manifest.case_id) != 0) {
            QA_CHECK(&ctx, 0, "%s: report path too long", test);
            continue;
        }
        cli_rc = qd_run_cli(&ctx, test, cli_exe, c->manifest_path, out_dir);
        QA_CHECK(&ctx, cli_rc == 0, "%s: CLI run exit=%d expected 0", test, cli_rc);
        if (cli_rc != 0) {
            continue;
        }
        (void)qd_verify_standard_report(&ctx, test, &c->manifest, &c->a, &c->b, out_dir, expect);
    }

    base_index = behavior_index[QD_BEHAVIOR_IMPROVED];
    if (base_index < case_count) {
        char base_test[256];
        (void)snprintf(base_test, sizeof(base_test), "%s:%s", mode, cases[base_index].manifest.case_id);
        negs = qd_neg_expects(&neg_count);
        for (i = 0; i < neg_count; ++i) {
            run_negative(&ctx, base_test, module, cli_exe, &cases[base_index], work_dir, negs[i].kind, &negs[i]);
        }
    } else {
        QA_CHECK(&ctx, 0, "%s: no target_improved base case for negatives", mode);
    }

    rc = qa_ctx_finish(&ctx);
    free_cases(cases, case_count);
    free(manifest_paths);
    return rc;
}
