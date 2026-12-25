#include "qa_filechain.h"
#include "qa_expected.h"
#include "qa_util.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define QA_EXPECTED_GENERATED_FILES 63u
#define QA_EXPECTED_GENERATED_BYTES 704255u

static int path_is_absolute(const char *p)
{
    if (p == NULL || p[0] == '\0') {
        return 0;
    }
    if (p[0] == '/' || p[0] == '\\') {
        return 1;
    }
    return ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':';
}

static int count_files_recursive(const char *path, size_t *files, uint64_t *bytes, char *err, size_t err_size)
{
    DIR *dir = opendir(path);
    struct dirent *entry;
    if (dir == NULL) {
        if (err && err_size) (void)snprintf(err, err_size, "cannot list '%s'", path);
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char full[2048];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qa_path_join(full, sizeof(full), path, entry->d_name) != 0) {
            closedir(dir);
            if (err && err_size) (void)snprintf(err, err_size, "path too long under '%s'", path);
            return -1;
        }
        if (stat(full, &st) != 0) {
            closedir(dir);
            if (err && err_size) (void)snprintf(err, err_size, "cannot stat '%s'", full);
            return -1;
        }
        if (S_ISDIR(st.st_mode)) {
            if (count_files_recursive(full, files, bytes, err, err_size) != 0) {
                closedir(dir);
                return -1;
            }
        } else if (S_ISREG(st.st_mode)) {
            ++(*files);
            *bytes += (uint64_t)st.st_size;
        }
    }
    closedir(dir);
    return 0;
}

static uint64_t expected_media_size(const qa_case_expect *c)
{
    if (c->format == ISP_EVAL_PIX_NV12) {
        uint64_t frame_bytes = (uint64_t)c->stride_y * c->height + (uint64_t)c->stride_uv * (c->height / 2u);
        return frame_bytes * c->source_frames;
    }
    {
        char header[64];
        int hlen = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)c->width, (unsigned)c->height);
        return (uint64_t)hlen + (uint64_t)c->width * c->height * 3u;
    }
}

static void expected_ref_path(const qa_ref_expect *ref, char *out, size_t out_size)
{
    const char *name = ref->kind == ISP_EVAL_REF_COLOR_CHART ? "media/chart_ref.ppm" : "media/full_color.ppm";
    (void)snprintf(out, out_size, "%s", name);
}

static int expected_ref_for_kind(const qa_case_expect *c, isp_eval_ref_kind kind, const qa_ref_expect **out)
{
    size_t i;
    for (i = 0; i < c->ref_count; ++i) {
        if (c->refs[i].kind == kind) {
            *out = &c->refs[i];
            return 1;
        }
    }
    *out = NULL;
    return 0;
}

static void verify_generated_tree(qa_ctx *ctx, const char *work_dir)
{
    char samples[1024];
    DIR *top;
    struct dirent *entry;
    size_t top_dirs = 0;
    size_t files = 0;
    uint64_t bytes = 0;
    char err[512];

    if (qa_path_join(samples, sizeof(samples), work_dir, "synth_out") != 0) {
        QA_CHECK(ctx, 0, "work dir path too long: %s", work_dir);
        return;
    }
    top = opendir(samples);
    QA_CHECK(ctx, top != NULL, "generated directory '%s' missing", samples);
    if (top == NULL) {
        return;
    }
    while ((entry = readdir(top)) != NULL) {
        char full[2048];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qa_path_join(full, sizeof(full), samples, entry->d_name) != 0 || stat(full, &st) != 0) {
            QA_CHECK(ctx, 0, "cannot inspect generated entry '%s'", entry->d_name);
            continue;
        }
        QA_CHECK(ctx, S_ISDIR(st.st_mode), "unexpected non-directory entry '%s' in synth_out", entry->d_name);
        if (S_ISDIR(st.st_mode)) {
            ++top_dirs;
            QA_CHECK(ctx, qa_find_case(entry->d_name) != NULL, "unexpected generated case directory '%s'", entry->d_name);
        }
    }
    closedir(top);
    QA_CHECK(ctx, top_dirs == QA_CASE_COUNT, "generated top-level case dirs=%lu, expected %u",
             (unsigned long)top_dirs, (unsigned)QA_CASE_COUNT);

    err[0] = '\0';
    if (count_files_recursive(samples, &files, &bytes, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "recursive file count failed: %s", err);
        return;
    }
    QA_CHECK(ctx, files == QA_EXPECTED_GENERATED_FILES,
             "generated file count=%lu, W9 docs freeze %u", (unsigned long)files,
             (unsigned)QA_EXPECTED_GENERATED_FILES);
    QA_CHECK(ctx, bytes == QA_EXPECTED_GENERATED_BYTES,
             "generated total bytes=%llu, W9 docs freeze %u", (unsigned long long)bytes,
             (unsigned)QA_EXPECTED_GENERATED_BYTES);

    {
        size_t ci;
        size_t total = 0;
        const qa_case_expect *cases = qa_cases(&total);
        for (ci = 0; ci < total; ++ci) {
            const qa_case_expect *c = &cases[ci];
            char case_dir[1024], manifest_path[1200], media_dir[1200], p[1400];
            size_t case_files = 0;
            uint64_t case_bytes = 0;
            unsigned char *text = NULL;
            size_t text_size = 0;
            char line0[256], line1[128], line2[128];
            const char *start;
            size_t expected_case_files = c->format == ISP_EVAL_PIX_NV12 ? 3u : 4u;
            uint64_t expected_media = expected_media_size(c);

            if (qa_path_join(case_dir, sizeof(case_dir), samples, c->case_id) != 0 ||
                qa_path_join(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini") != 0 ||
                qa_path_join(media_dir, sizeof(media_dir), case_dir, "media") != 0) {
                QA_CHECK(ctx, 0, "%s: generated path too long", c->case_id);
                continue;
            }
            err[0] = '\0';
            if (count_files_recursive(case_dir, &case_files, &case_bytes, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: cannot count generated files: %s", c->case_id, err);
            }
            QA_CHECK(ctx, case_files == expected_case_files, "%s: generated files=%lu, expected %lu", c->case_id,
                     (unsigned long)case_files, (unsigned long)expected_case_files);

            {
                const char *arm_names[2] = {
                    c->format == ISP_EVAL_PIX_NV12 ? "media/off.nv12" : "media/off.ppm",
                    c->format == ISP_EVAL_PIX_NV12 ? "media/on.nv12" : "media/on.ppm",
                };
                int ai;
                for (ai = 0; ai < 2; ++ai) {
                    uint64_t sz = 0;
                    if (qa_path_join(p, sizeof(p), case_dir, arm_names[ai]) != 0 ||
                        qa_file_size(p, &sz) != 0) {
                        QA_CHECK(ctx, 0, "%s: missing generated media %s", c->case_id, arm_names[ai]);
                    } else {
                        QA_CHECK(ctx, sz == expected_media, "%s: %s size=%llu, expected %llu", c->case_id,
                                 arm_names[ai], (unsigned long long)sz, (unsigned long long)expected_media);
                    }
                }
            }
            {
                size_t ri;
                for (ri = 0; ri < c->ref_count; ++ri) {
                    char ref_rel[64];
                    uint64_t sz = 0;
                    expected_ref_path(&c->refs[ri], ref_rel, sizeof(ref_rel));
                    if (qa_path_join(p, sizeof(p), case_dir, ref_rel) != 0 || qa_file_size(p, &sz) != 0) {
                        QA_CHECK(ctx, 0, "%s: missing generated reference %s", c->case_id, ref_rel);
                    } else {
                        QA_CHECK(ctx, sz == expected_media, "%s: %s size=%llu, expected %llu", c->case_id, ref_rel,
                                 (unsigned long long)sz, (unsigned long long)expected_media);
                    }
                }
            }
            if (qa_read_file(manifest_path, &text, &text_size, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: cannot read generated manifest: %s", c->case_id, err);
                continue;
            }
            {
                const char *cur = (const char *)text;
                const char *end = (const char *)text + text_size;
                const char *nl;
                size_t len;
                nl = strchr(cur, '\n');
                if (nl == NULL || cur >= end) {
                    QA_CHECK(ctx, 0, "%s: generated manifest has no newline", c->case_id);
                    free(text);
                    continue;
                }
                len = (size_t)(nl - cur);
                if (len >= sizeof(line0)) len = sizeof(line0) - 1u;
                memcpy(line0, cur, len);
                line0[len] = '\0';
                cur = nl + 1;
                nl = strchr(cur, '\n');
                if (nl == NULL || cur >= end) {
                    QA_CHECK(ctx, 0, "%s: generated manifest missing variant comment", c->case_id);
                    free(text);
                    continue;
                }
                len = (size_t)(nl - cur);
                if (len >= sizeof(line1)) len = sizeof(line1) - 1u;
                memcpy(line1, cur, len);
                line1[len] = '\0';
                cur = nl + 1;
                nl = strchr(cur, '\n');
                start = cur;
                len = nl != NULL ? (size_t)(nl - start) : strlen(start);
                if (len >= sizeof(line2)) len = sizeof(line2) - 1u;
                memcpy(line2, start, len);
                line2[len] = '\0';
            }
            QA_CHECK(ctx, qa_str_starts_with(line0, "# generated by isp_eval_synth "),
                     "%s: missing generator marker line (got '%s')", c->case_id, line0);
            QA_CHECK(ctx, qa_str_contains(line0, "(synthetic self-check; not real ISP output)"),
                     "%s: generator marker lacks synthetic/not-real disclaimer (got '%s')", c->case_id, line0);
            {
                char expected_line[128];
                (void)snprintf(expected_line, sizeof(expected_line), "# variant: %s", c->variant_comment);
                QA_CHECK(ctx, strcmp(line1, expected_line) == 0, "%s: variant comment '%s' != '%s'", c->case_id,
                         line1, expected_line);
                (void)snprintf(expected_line, sizeof(expected_line), "# expected_verdict: %s", c->expected_verdict);
                QA_CHECK(ctx, strcmp(line2, expected_line) == 0, "%s: expected_verdict comment '%s' != '%s'",
                         c->case_id, line2, expected_line);
            }
            QA_CHECK(ctx, qa_str_contains((const char *)text, "provenance = synthetic_selfcheck"),
                     "%s: manifest missing provenance = synthetic_selfcheck", c->case_id);
            QA_CHECK(ctx, !qa_str_contains((const char *)text, "provenance = real_device"),
                     "%s: manifest must not claim real_device", c->case_id);
            QA_CHECK(ctx, qa_str_contains((const char *)text, "switch_confirmed = yes"),
                     "%s: manifest switch_confirmed is not yes", c->case_id);
            {
                const char *arm = c->format == ISP_EVAL_PIX_NV12 ? "path = media/off.nv12" : "path = media/off.ppm";
                const char *arm2 = c->format == ISP_EVAL_PIX_NV12 ? "path = media/on.nv12" : "path = media/on.ppm";
                QA_CHECK(ctx, qa_str_contains((const char *)text, arm),
                         "%s: manifest arm_a path not relative to manifest dir", c->case_id);
                QA_CHECK(ctx, qa_str_contains((const char *)text, arm2),
                         "%s: manifest arm_b path not relative to manifest dir", c->case_id);
            }
            free(text);
        }
    }
}

int qa_generate_samples(const char *synth_exe, const char *samples_dir, char *err, size_t err_size)
{
    if (qa_ensure_dir(samples_dir, err, err_size) != 0) {
        return -1;
    }
    return qa_run_generator(synth_exe, samples_dir, err, err_size);
}

/* ---------------------------- manifest checks ---------------------------- */

static void verify_manifest_fields(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                                   const char *where)
{
    isp_eval_error err;
    size_t i;

    QA_CHECK(ctx, m->schema_version == 1u, "%s[%s]: schema_version=%u", where, c->case_id,
             (unsigned)m->schema_version);
    QA_CHECK(ctx, m->provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK,
             "%s[%s]: provenance=%s, expected synthetic_selfcheck", where, c->case_id,
             isp_eval_provenance_name(m->provenance));
    QA_CHECK(ctx, m->module == c->module, "%s[%s]: module=%s, expected %s", where, c->case_id,
             isp_eval_module_name(m->module), c->module_token);
    QA_CHECK(ctx, strcmp(m->case_id, c->case_id) == 0, "%s[%s]: case_id='%s'", where, c->case_id, m->case_id);
    QA_CHECK(ctx, m->switch_confirmed, "%s[%s]: switch_confirmed is false", where, c->case_id);
    QA_CHECK(ctx, qa_str_starts_with(m->source_id, "isp-eval-synth/") &&
                     qa_str_contains(m->source_id, c->case_id),
             "%s[%s]: source_id='%s' lacks generator/case marker", where, c->case_id, m->source_id);
    QA_CHECK(ctx, m->scene[0] != '\0' && m->source_frames[0] != '\0' && m->exposure_group[0] != '\0',
             "%s[%s]: empty scene/source_frames/exposure_group", where, c->case_id);
    QA_CHECK(ctx, qa_str_contains(m->arm_a_config, "synthetic:") && qa_str_contains(m->arm_b_config, "synthetic:"),
             "%s[%s]: arm configs not marked synthetic ('%s' / '%s')", where, c->case_id, m->arm_a_config,
             m->arm_b_config);
    QA_CHECK(ctx, m->start_frame == c->start_frame, "%s[%s]: start_frame=%u expected %u", where, c->case_id,
             (unsigned)m->start_frame, (unsigned)c->start_frame);
    QA_CHECK(ctx, m->frame_count == c->frame_count, "%s[%s]: frame_count=%u expected %u", where, c->case_id,
             (unsigned)m->frame_count, (unsigned)c->frame_count);
    QA_CHECK(ctx, m->warmup_frames == c->warmup_frames, "%s[%s]: warmup_frames=%u expected %u", where, c->case_id,
             (unsigned)m->warmup_frames, (unsigned)c->warmup_frames);

    {
        const isp_eval_source_spec *arms[2] = {&m->arm_a, &m->arm_b};
        const char *arm_names[2] = {"arm_a", "arm_b"};
        int ai;
        for (ai = 0; ai < 2; ++ai) {
            const isp_eval_source_spec *s = arms[ai];
            QA_CHECK(ctx, s->format == c->format, "%s[%s]: %s.format=%s expected %s", where, c->case_id,
                     arm_names[ai], isp_eval_pixel_format_name(s->format), c->format_token);
            QA_CHECK(ctx, s->width == c->width && s->height == c->height, "%s[%s]: %s dims=%ux%u expected %ux%u",
                     where, c->case_id, arm_names[ai], (unsigned)s->width, (unsigned)s->height,
                     (unsigned)c->width, (unsigned)c->height);
            QA_CHECK(ctx, s->frames == c->source_frames, "%s[%s]: %s.frames=%u expected %u", where, c->case_id,
                     arm_names[ai], (unsigned)s->frames, (unsigned)c->source_frames);
            QA_CHECK(ctx, s->stride_y == c->stride_y && s->stride_uv == c->stride_uv,
                     "%s[%s]: %s strides=%u/%u expected %u/%u", where, c->case_id, arm_names[ai],
                     (unsigned)s->stride_y, (unsigned)s->stride_uv, (unsigned)c->stride_y,
                     (unsigned)c->stride_uv);
            QA_CHECK(ctx, s->range == c->range && s->matrix == c->matrix,
                     "%s[%s]: %s range/matrix=%s/%s expected %s/%s", where, c->case_id, arm_names[ai],
                     isp_eval_range_name(s->range), isp_eval_matrix_name(s->matrix),
                     isp_eval_range_name(c->range), isp_eval_matrix_name(c->matrix));
            QA_CHECK(ctx, path_is_absolute(s->path), "%s[%s]: %s.path is not absolute ('%s')", where, c->case_id,
                     arm_names[ai], s->path);
            QA_CHECK(ctx, qa_file_exists(s->path), "%s[%s]: %s.path missing ('%s')", where, c->case_id,
                     arm_names[ai], s->path);
            {
                const char *suffix = ai == 0 ? (c->format == ISP_EVAL_PIX_NV12 ? "media/off.nv12" : "media/off.ppm")
                                             : (c->format == ISP_EVAL_PIX_NV12 ? "media/on.nv12" : "media/on.ppm");
                QA_CHECK(ctx, qa_str_ends_with(s->path, suffix), "%s[%s]: %s.path '%s' does not end with '%s'",
                         where, c->case_id, arm_names[ai], s->path, suffix);
            }
        }
    }

    QA_CHECK(ctx, m->roi_count == c->roi_count, "%s[%s]: roi_count=%lu expected %lu", where, c->case_id,
             (unsigned long)m->roi_count, (unsigned long)c->roi_count);
    {
        size_t exp_primary = 0, exp_guard = 0;
        for (i = 0; i < c->roi_count; ++i) {
            const qa_roi_expect *er = &c->rois[i];
            const isp_eval_roi *mr = isp_eval_manifest_find_roi(m, er->name);
            QA_CHECK(ctx, mr != NULL, "%s[%s]: missing expected ROI '%s'", where, c->case_id, er->name);
            if (mr != NULL) {
                QA_CHECK(ctx, mr->x == er->x && mr->y == er->y && mr->width == er->width &&
                                 mr->height == er->height && mr->role == er->role,
                         "%s[%s]: ROI '%s'=%u,%u,%u,%u role=%s; expected %u,%u,%u,%u role=%s", where, c->case_id,
                         er->name, (unsigned)mr->x, (unsigned)mr->y, (unsigned)mr->width, (unsigned)mr->height,
                         isp_eval_roi_role_name(mr->role), (unsigned)er->x, (unsigned)er->y,
                         (unsigned)er->width, (unsigned)er->height, isp_eval_roi_role_name(er->role));
                isp_eval_error_clear(&err);
                {
                    isp_eval_status st = isp_eval_roi_validate(mr, c->width, c->height, &err);
                    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[%s]: ROI '%s' validate failed: %s", where, c->case_id,
                             er->name, err.message);
                }
            }
            if (er->role == ISP_EVAL_ROI_PRIMARY) {
                ++exp_primary;
            } else {
                ++exp_guard;
            }
        }
        QA_CHECK(ctx, isp_eval_manifest_count_rois(m, ISP_EVAL_ROI_PRIMARY) == exp_primary,
                 "%s[%s]: primary ROI count=%lu expected %lu", where, c->case_id,
                 (unsigned long)isp_eval_manifest_count_rois(m, ISP_EVAL_ROI_PRIMARY), (unsigned long)exp_primary);
        QA_CHECK(ctx, isp_eval_manifest_count_rois(m, ISP_EVAL_ROI_GUARD) == exp_guard,
                 "%s[%s]: guard ROI count=%lu expected %lu", where, c->case_id,
                 (unsigned long)isp_eval_manifest_count_rois(m, ISP_EVAL_ROI_GUARD), (unsigned long)exp_guard);
    }

    for (i = 0; i < (size_t)ISP_EVAL_REF_KIND_COUNT; ++i) {
        const qa_ref_expect *er = NULL;
        const isp_eval_ref_spec *mr = &m->refs[i];
        int expected_present = expected_ref_for_kind(c, (isp_eval_ref_kind)i, &er);
        if (!expected_present) {
            QA_CHECK(ctx, !mr->present && !mr->valid, "%s[%s]: unexpected reference '%s' present", where,
                     c->case_id, isp_eval_ref_kind_name((isp_eval_ref_kind)i));
            continue;
        }
        QA_CHECK(ctx, mr->present && mr->valid, "%s[%s]: reference '%s' not present+valid", where, c->case_id,
                 isp_eval_ref_kind_name((isp_eval_ref_kind)i));
        if (!mr->present || !mr->valid) {
            continue;
        }
        QA_CHECK(ctx, mr->invalid_reason[0] == '\0', "%s[%s]: valid ref '%s' has invalid_reason", where,
                 c->case_id, isp_eval_ref_kind_name((isp_eval_ref_kind)i));
        QA_CHECK(ctx, mr->source.format == er->format && mr->source.width == er->width &&
                         mr->source.height == er->height && mr->source.frames == 1u &&
                         mr->source.stride_y == er->width * 3u && mr->source.stride_uv == 0u &&
                         mr->source.range == ISP_EVAL_RANGE_FULL && mr->source.matrix == ISP_EVAL_MATRIX_RGB,
                 "%s[%s]: ref '%s' source spec mismatch", where, c->case_id,
                 isp_eval_ref_kind_name((isp_eval_ref_kind)i));
        QA_CHECK(ctx, path_is_absolute(mr->source.path) && qa_file_exists(mr->source.path),
                 "%s[%s]: ref '%s' path absolute/missing check failed ('%s')", where, c->case_id,
                 isp_eval_ref_kind_name((isp_eval_ref_kind)i), mr->source.path);
        {
            char ref_rel[64];
            expected_ref_path(er, ref_rel, sizeof(ref_rel));
            QA_CHECK(ctx, qa_str_ends_with(mr->source.path, ref_rel), "%s[%s]: ref path '%s' does not end '%s'",
                     where, c->case_id, mr->source.path, ref_rel);
        }
        if (er->kind == ISP_EVAL_REF_COLOR_CHART) {
            QA_CHECK(ctx, mr->chart_cols == er->chart_cols && mr->chart_rows == er->chart_rows &&
                             mr->chart_inset == er->chart_inset,
                     "%s[%s]: color_chart grid %ux%u inset %u, expected %ux%u inset %u", where, c->case_id,
                     (unsigned)mr->chart_cols, (unsigned)mr->chart_rows, (unsigned)mr->chart_inset,
                     (unsigned)er->chart_cols, (unsigned)er->chart_rows, (unsigned)er->chart_inset);
        } else if (er->kind == ISP_EVAL_REF_FULL_COLOR) {
            QA_CHECK(ctx, mr->chart_cols == 0u && mr->chart_rows == 0u && mr->chart_inset == 0u,
                     "%s[%s]: full_color ref should not carry chart fields", where, c->case_id);
        }
    }
}

/* ------------------------- pair reader verification ---------------------- */

static int compare_view_to_image(const isp_eval_frame_view *view, const qa_image *img)
{
    uint32_t y;
    if (view->format != img->format || view->width != img->width || view->height != img->height) {
        return 0;
    }
    if (view->format == ISP_EVAL_PIX_NV12) {
        size_t y_bytes = (size_t)img->width * img->height;
        for (y = 0; y < view->height; ++y) {
            if (memcmp(view->data[0] + (size_t)y * view->stride[0], img->data + (size_t)y * img->width,
                       view->width) != 0) {
                return 0;
            }
        }
        for (y = 0; y < view->height / 2u; ++y) {
            if (memcmp(view->data[1] + (size_t)y * view->stride[1], img->data + y_bytes + (size_t)y * img->width,
                       view->width) != 0) {
                return 0;
            }
        }
        return 1;
    }
    for (y = 0; y < view->height; ++y) {
        if (memcmp(view->data[0] + (size_t)y * view->stride[0],
                   img->data + (size_t)y * img->width * 3u, (size_t)view->width * 3u) != 0) {
            return 0;
        }
    }
    return 1;
}

static void verify_pair_reader(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                               const qa_images *a, const qa_images *b)
{
    isp_eval_source *sa = NULL, *sb = NULL;
    isp_eval_error err;
    isp_eval_eval_input input;
    isp_eval_pair_reader reader;
    uint32_t total = m->warmup_frames + m->frame_count;
    uint32_t i;
    isp_eval_status st;

    memset(&input, 0, sizeof(input));
    input.manifest = m;
    isp_eval_error_clear(&err);
    st = isp_eval_file_source_open(&m->arm_a, &sa, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[pair]: open arm_a failed: %s", c->case_id, err.message);
    isp_eval_error_clear(&err);
    st = isp_eval_file_source_open(&m->arm_b, &sb, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[pair]: open arm_b failed: %s", c->case_id, err.message);
    if (sa == NULL || sb == NULL) {
        isp_eval_source_close(sa);
        isp_eval_source_close(sb);
        return;
    }
    input.arm_a = sa;
    input.arm_b = sb;
    isp_eval_error_clear(&err);
    st = isp_eval_pair_reader_open(&input, &reader, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[pair]: pair_reader_open failed (%s): %s", c->case_id,
             isp_eval_status_name(st), err.message);
    if (st == ISP_EVAL_OK) {
        for (i = 0; i < total; ++i) {
            isp_eval_pair_frame pair;
            uint32_t expected_index = m->start_frame - m->warmup_frames + i;
            int expected_warmup = i < m->warmup_frames;
            isp_eval_error_clear(&err);
            st = isp_eval_pair_reader_next(&reader, &pair, &err);
            QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[pair]: next #%u failed (%s): %s", c->case_id, (unsigned)i,
                     isp_eval_status_name(st), err.message);
            if (st != ISP_EVAL_OK) {
                break;
            }
            QA_CHECK(ctx, pair.frame_index == expected_index, "%s[pair]: pair #%u frame_index=%u expected %u",
                     c->case_id, (unsigned)i, (unsigned)pair.frame_index, (unsigned)expected_index);
            QA_CHECK(ctx, pair.is_warmup == expected_warmup, "%s[pair]: pair #%u is_warmup=%d expected %d",
                     c->case_id, (unsigned)i, (int)pair.is_warmup, expected_warmup);
            QA_CHECK(ctx, compare_view_to_image(&pair.a, &a->frames[expected_index]) &&
                             compare_view_to_image(&pair.b, &b->frames[expected_index]),
                     "%s[pair]: pair #%u pixels differ from source frame %u", c->case_id, (unsigned)i,
                     (unsigned)expected_index);
        }
        isp_eval_error_clear(&err);
        st = isp_eval_pair_reader_next(&reader, &(isp_eval_pair_frame){0}, &err);
        QA_CHECK(ctx, st == ISP_EVAL_EOF, "%s[pair]: expected EOF after %u pairs, got %s", c->case_id,
                 (unsigned)total, isp_eval_status_name(st));
    }
    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
}

/* ---------------------------- ROI/stat helpers --------------------------- */

typedef struct qa_y_stats {
    double mean;
    double stddev;
    uint32_t min;
    uint32_t max;
} qa_y_stats;

static void roi_y_stats(const qa_image *img, const qa_roi_expect *roi, qa_y_stats *out)
{
    double sum = 0.0, sum2 = 0.0;
    uint32_t minv = 255u, maxv = 0u;
    uint32_t x, y;
    uint32_t count = roi->width * roi->height;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            uint32_t v = qa_img_y(img, x, y);
            sum += (double)v;
            sum2 += (double)v * (double)v;
            if (v < minv) minv = v;
            if (v > maxv) maxv = v;
        }
    }
    out->mean = sum / (double)count;
    out->stddev = sqrt(sum2 / (double)count - out->mean * out->mean);
    if (out->stddev < 0.0) {
        out->stddev = 0.0;
    }
    out->min = minv;
    out->max = maxv;
}

static size_t roi_count_y_value(const qa_image *img, const qa_roi_expect *roi, uint32_t value)
{
    size_t count = 0;
    uint32_t x, y;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            if (qa_img_y(img, x, y) == value) {
                ++count;
            }
        }
    }
    return count;
}

static double roi_temporal_std_mean(const qa_images *imgs, size_t first, size_t last_exclusive,
                                    const qa_roi_expect *roi)
{
    double total_std = 0.0;
    uint32_t x, y;
    size_t t;
    uint32_t n = (uint32_t)(last_exclusive - first);
    uint32_t count = roi->width * roi->height;
    if (n == 0) {
        return 0.0;
    }
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            double sum = 0.0, sum2 = 0.0;
            for (t = first; t < last_exclusive; ++t) {
                double v = (double)qa_img_y(&imgs->frames[t], x, y);
                sum += v;
                sum2 += v * v;
            }
            {
                double mean = sum / (double)n;
                double var = sum2 / (double)n - mean * mean;
                if (var < 0.0) {
                    var = 0.0;
                }
                total_std += sqrt(var);
            }
        }
    }
    return total_std / (double)count;
}

static double roi_mean_y_over_frames(const qa_images *imgs, size_t first, size_t last_exclusive,
                                     const qa_roi_expect *roi)
{
    double sum = 0.0;
    size_t t;
    uint32_t x, y;
    size_t count = (size_t)roi->width * roi->height * (last_exclusive - first);
    for (t = first; t < last_exclusive; ++t) {
        for (y = roi->y; y < roi->y + roi->height; ++y) {
            for (x = roi->x; x < roi->x + roi->width; ++x) {
                sum += (double)qa_img_y(&imgs->frames[t], x, y);
            }
        }
    }
    return count > 0 ? sum / (double)count : 0.0;
}

static double roi_mean_y_column(const qa_image *img, uint32_t x, uint32_t y0, uint32_t y1)
{
    double sum = 0.0;
    uint32_t y;
    if (y1 <= y0) {
        return 0.0;
    }
    for (y = y0; y < y1; ++y) {
        sum += (double)qa_img_y(img, x, y);
    }
    return sum / (double)(y1 - y0);
}

/* --------------------------- scenario verification ----------------------- */

static void verify_ab_relation(qa_ctx *ctx, const qa_case_expect *c, const qa_images *a, const qa_images *b)
{
    size_t i;
    int all_identical = 1;
    int any_different = 0;
    for (i = 0; i < a->count && i < b->count; ++i) {
        if (a->frames[i].data_size != b->frames[i].data_size ||
            memcmp(a->frames[i].data, b->frames[i].data, a->frames[i].data_size) != 0) {
            all_identical = 0;
            any_different = 1;
        }
    }
    if (c->variant == QA_VARIANT_NOCHANGE) {
        QA_CHECK(ctx, all_identical, "%s: nochange case must have byte-identical A/B valid pixels", c->case_id);
    } else {
        QA_CHECK(ctx, any_different, "%s: positive/counterexample case must have A/B pixel differences",
                 c->case_id);
    }
}

static void verify_3dnr(qa_ctx *ctx, const qa_case_expect *c, const qa_images *a, const qa_images *b)
{
    static const uint32_t bar_rel_x[6] = {0u, 6u, 12u, 18u, 12u, 6u};
    const qa_roi_expect *wall = &c->rois[0];
    const qa_roi_expect *moving = &c->rois[1];
    int variant_sidefx = c->variant == QA_VARIANT_SIDE_EFFECT;
    size_t t;
    uint32_t i;

    QA_CHECK(ctx, a->count == 6 && b->count == 6, "%s: expected 6 NV12 frames, got %lu/%lu", c->case_id,
             (unsigned long)a->count, (unsigned long)b->count);
    if (a->count < 6 || b->count < 6) {
        return;
    }
    for (t = 0; t < 6; ++t) {
        const qa_image *fa = &a->frames[t];
        const qa_image *fb = &b->frames[t];
        uint32_t rel;
        uint32_t expected_pos = bar_rel_x[t];
        for (rel = 0; rel < moving->width; ++rel) {
            double col_a = roi_mean_y_column(fa, moving->x + rel, 6u, 42u);
            double col_b = roi_mean_y_column(fb, moving->x + rel, 6u, 42u);
            int expected_bar = rel >= expected_pos && rel < expected_pos + 6u;
            QA_CHECK(ctx, (col_a > 140.0) == expected_bar, "%s: frame %lu A bar detection col %u mean=%.2f expected=%d",
                     c->case_id, (unsigned long)t, (unsigned)rel, col_a, expected_bar);
            QA_CHECK(ctx, (col_b > 140.0) == expected_bar, "%s: frame %lu B bar detection col %u mean=%.2f expected=%d",
                     c->case_id, (unsigned long)t, (unsigned)rel, col_b, expected_bar);
        }
        /* Bright bar current-level check on expected bar columns. */
        {
            double sum_a = 0.0, sum_b = 0.0;
            uint32_t count = 0;
            uint32_t x, y;
            for (y = 6u; y < 42u; ++y) {
                for (x = moving->x + expected_pos; x < moving->x + expected_pos + 6u; ++x) {
                    sum_a += (double)qa_img_y(fa, x, y);
                    sum_b += (double)qa_img_y(fb, x, y);
                    ++count;
                }
            }
            QA_CHECK(ctx, sum_a / count > 180.0 && sum_a / count < 215.0, "%s: frame %lu A bar mean=%.2f",
                     c->case_id, (unsigned long)t, sum_a / count);
            QA_CHECK(ctx, sum_b / count > 180.0 && sum_b / count < 215.0, "%s: frame %lu B bar mean=%.2f",
                     c->case_id, (unsigned long)t, sum_b / count);
        }
        if (t >= 1) {
            uint32_t prev_pos = bar_rel_x[t - 1];
            uint32_t cur_pos = expected_pos;
            double sum_prev_a = 0.0, sum_prev_b = 0.0;
            uint32_t count = 0;
            uint32_t x, y;
            for (y = 6u; y < 42u; ++y) {
                for (x = 0; x < 6u; ++x) {
                    uint32_t rel = prev_pos + x;
                    uint32_t absx = moving->x + rel;
                    if (rel >= cur_pos && rel < cur_pos + 6u) {
                        continue;
                    }
                    sum_prev_a += (double)qa_img_y(fa, absx, y);
                    sum_prev_b += (double)qa_img_y(fb, absx, y);
                    ++count;
                }
            }
            if (count > 0) {
                double mean_prev_a = sum_prev_a / count;
                double mean_prev_b = sum_prev_b / count;
                if (variant_sidefx) {
                    QA_CHECK(ctx, mean_prev_b > 110.0,
                             "%s: ghost case frame %lu previous-position B mean=%.2f should show ghost trail (>110)",
                             c->case_id, (unsigned long)t, mean_prev_b);
                } else {
                    QA_CHECK(ctx, mean_prev_b < 70.0,
                             "%s: frame %lu previous-position B mean=%.2f should stay near background (<70)",
                             c->case_id, (unsigned long)t, mean_prev_b);
                    QA_CHECK(ctx, mean_prev_a < 70.0 && mean_prev_a > 45.0,
                             "%s: frame %lu previous-position A mean=%.2f unexpected", c->case_id,
                             (unsigned long)t, mean_prev_a);
                }
            }
        }
        (void)i;
    }
    {
        double wall_std_a = roi_temporal_std_mean(a, 1, 5, wall);
        double wall_std_b = roi_temporal_std_mean(b, 1, 5, wall);
        double wall_mean_a = roi_mean_y_over_frames(a, 1, 5, wall);
        double wall_mean_b = roi_mean_y_over_frames(b, 1, 5, wall);
        double move_std_a = roi_temporal_std_mean(a, 1, 5, moving);
        QA_CHECK(ctx, wall_std_a > 3.0 && wall_std_a < 10.0, "%s: wall temporal_std A=%.3f expected ~6.45",
                 c->case_id, wall_std_a);
        if (c->variant == QA_VARIANT_NOCHANGE) {
            QA_CHECK(ctx, wall_std_b > 3.0, "%s: nochange wall temporal_std B=%.3f expected same as A", c->case_id,
                     wall_std_b);
        } else {
            QA_CHECK(ctx, wall_std_b < 0.2, "%s: wall temporal_std B=%.3f expected denoised near 0", c->case_id,
                     wall_std_b);
        }
        QA_CHECK(ctx, fabs(wall_mean_a - wall_mean_b) < 2.0, "%s: wall mean luma shift A=%.2f B=%.2f",
                 c->case_id, wall_mean_a, wall_mean_b);
        QA_CHECK(ctx, move_std_a > 5.0, "%s: moving guard temporal_std A=%.2f expected motion", c->case_id,
                 move_std_a);
    }
}

static void verify_hdrwdr(qa_ctx *ctx, const qa_case_expect *c, const qa_images *a, const qa_images *b)
{
    const qa_roi_expect *bright = &c->rois[0];
    const qa_roi_expect *dark = &c->rois[1];
    const qa_roi_expect *halo = &c->rois[2];
    int is_hdr = c->kind == QA_KIND_HDR;
    qa_y_stats a_bright, a_dark, a_halo, b_bright, b_dark, b_halo;

    QA_CHECK(ctx, a->count == 1 && b->count == 1, "%s: expected single frame, got %lu/%lu", c->case_id,
             (unsigned long)a->count, (unsigned long)b->count);
    if (a->count < 1 || b->count < 1) {
        return;
    }
    roi_y_stats(&a->frames[0], bright, &a_bright);
    roi_y_stats(&a->frames[0], dark, &a_dark);
    roi_y_stats(&a->frames[0], halo, &a_halo);
    roi_y_stats(&b->frames[0], bright, &b_bright);
    roi_y_stats(&b->frames[0], dark, &b_dark);
    roi_y_stats(&b->frames[0], halo, &b_halo);

    QA_CHECK(ctx, a_bright.mean > 234.5 && a_bright.stddev < 0.01 && a_bright.min == 235u,
             "%s: A bright should be flat clipped 235 (mean=%.2f std=%.3f min=%u)", c->case_id, a_bright.mean,
             a_bright.stddev, (unsigned)a_bright.min);
    QA_CHECK(ctx, a_dark.mean > 19.5 && a_dark.mean < 20.5 && a_dark.stddev < 0.01,
             "%s: A dark should be flat crushed 20 (mean=%.2f std=%.3f)", c->case_id, a_dark.mean,
             a_dark.stddev);
    QA_CHECK(ctx, a_halo.mean > 85.0 && a_halo.mean < 100.0 && a_halo.max <= 100u,
             "%s: A halo should be smooth gradient (~94, max<=100), got mean=%.2f max=%u", c->case_id,
             a_halo.mean, (unsigned)a_halo.max);

    if (c->variant == QA_VARIANT_NOCHANGE) {
        return;
    }
    QA_CHECK(ctx, b_bright.mean > 150.0 && b_bright.mean < 210.0 && b_bright.stddev > 10.0 &&
                     b_bright.max < 235u,
             "%s: B bright texture missing (mean=%.2f std=%.2f max=%u)", c->case_id, b_bright.mean,
             b_bright.stddev, (unsigned)b_bright.max);
    QA_CHECK(ctx, roi_count_y_value(&b->frames[0], bright, 235u) == 0u,
             "%s: B bright has clipped 235 pixels", c->case_id);
    QA_CHECK(ctx, b_dark.mean > 55.0 && b_dark.mean < 70.0,
             "%s: B dark mean=%.2f expected ~63", c->case_id, b_dark.mean);
    if (c->variant == QA_VARIANT_SIDE_EFFECT) {
        QA_CHECK(ctx, b_dark.stddev > (is_hdr ? 12.0 : 10.0),
                 "%s: counterexample dark noise too weak (std=%.2f)", c->case_id, b_dark.stddev);
        QA_CHECK(ctx, b_halo.max >= 230u && b_halo.mean > 150.0,
                 "%s: counterexample halo overshoot missing (mean=%.2f max=%u)", c->case_id, b_halo.mean,
                 (unsigned)b_halo.max);
    } else {
        QA_CHECK(ctx, b_dark.stddev > 5.0 && b_dark.stddev < 12.0,
                 "%s: positive dark texture std=%.2f expected smooth ~8", c->case_id, b_dark.stddev);
        QA_CHECK(ctx, b_dark.min >= 40u && b_dark.max <= 90u,
                 "%s: positive dark texture range %u..%u unexpected", c->case_id, (unsigned)b_dark.min,
                 (unsigned)b_dark.max);
        QA_CHECK(ctx, b_halo.max <= 100u && b_halo.mean > 88.0 && b_halo.mean < 100.0,
                 "%s: positive halo should stay clean (mean=%.2f max=%u)", c->case_id, b_halo.mean,
                 (unsigned)b_halo.max);
    }
}

static unsigned qa_round_u8(double v)
{
    if (v <= 0.0) {
        return 0u;
    }
    if (v >= 255.0) {
        return 255u;
    }
    return (unsigned)(v + 0.5);
}

/* Frozen contract §1.3 NV12 limited BT.709 -> RGB8 conversion (QA copy). */
static void qa_nv12_limited_bt709_rgb(uint8_t y8, uint8_t u8, uint8_t v8, unsigned rgb[3])
{
    const double kr = 0.2126;
    const double kb = 0.0722;
    const double kg = 1.0 - 0.2126 - 0.0722;
    double yp = ((double)y8 - 16.0) * (255.0 / 219.0);
    double cb = ((double)u8 - 128.0) * (255.0 / 224.0);
    double cr = ((double)v8 - 128.0) * (255.0 / 224.0);
    rgb[0] = qa_round_u8(yp + 2.0 * (1.0 - kr) * cr);
    rgb[1] = qa_round_u8(yp - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr);
    rgb[2] = qa_round_u8(yp + 2.0 * (1.0 - kb) * cb);
}

typedef struct qa_alsc_roi_stats {
    double mean_y;
    double mean_u;
    double mean_v;
    double mean_luma;
    double clip_fraction;
    unsigned max_y;
    unsigned max_rgb;
} qa_alsc_roi_stats;

static void qa_alsc_roi_compute(const qa_image *img, const qa_roi_expect *roi, qa_alsc_roi_stats *out)
{
    double sum_y = 0.0, sum_u = 0.0, sum_v = 0.0, sum_luma = 0.0;
    size_t count = 0, clipped = 0;
    unsigned max_y = 0u, max_rgb = 0u;
    uint32_t x, y;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            unsigned y8 = qa_img_y(img, x, y);
            unsigned u8 = qa_img_u(img, x, y);
            unsigned v8 = qa_img_v(img, x, y);
            unsigned rgb[3];
            unsigned mx;
            qa_nv12_limited_bt709_rgb((uint8_t)y8, (uint8_t)u8, (uint8_t)v8, rgb);
            mx = rgb[0];
            if (rgb[1] > mx) mx = rgb[1];
            if (rgb[2] > mx) mx = rgb[2];
            if (mx >= 250u) {
                ++clipped;
            }
            if (y8 > max_y) max_y = y8;
            if (mx > max_rgb) max_rgb = mx;
            sum_y += (double)y8;
            sum_u += (double)u8;
            sum_v += (double)v8;
            sum_luma += 0.2126 * (double)rgb[0] + 0.7152 * (double)rgb[1] + 0.0722 * (double)rgb[2];
            ++count;
        }
    }
    out->mean_y = sum_y / (double)count;
    out->mean_u = sum_u / (double)count;
    out->mean_v = sum_v / (double)count;
    out->mean_luma = sum_luma / (double)count;
    out->clip_fraction = (double)clipped / (double)count;
    out->max_y = max_y;
    out->max_rgb = max_rgb;
}

static void qa_alsc_frame_compute(const qa_image *img, double *clip_fraction, unsigned *max_rgb,
                                  unsigned *max_y)
{
    size_t count = 0, clipped = 0;
    unsigned mr = 0u, my = 0u;
    uint32_t x, y;
    for (y = 0; y < img->height; ++y) {
        for (x = 0; x < img->width; ++x) {
            unsigned y8 = qa_img_y(img, x, y);
            unsigned rgb[3];
            unsigned mx;
            qa_nv12_limited_bt709_rgb((uint8_t)y8, qa_img_u(img, x, y), qa_img_v(img, x, y), rgb);
            mx = rgb[0];
            if (rgb[1] > mx) mx = rgb[1];
            if (rgb[2] > mx) mx = rgb[2];
            if (mx >= 250u) ++clipped;
            if (mx > mr) mr = mx;
            if (y8 > my) my = y8;
            ++count;
        }
    }
    *clip_fraction = (double)clipped / (double)count;
    *max_rgb = mr;
    *max_y = my;
}

static double qa_alsc_deviation_pct(double center_luma, const qa_alsc_roi_stats stats[5])
{
    double worst = 0.0;
    size_t i;
    for (i = 1; i < 5; ++i) {
        double dev = fabs(center_luma - stats[i].mean_luma) / center_luma * 100.0;
        if (dev > worst) worst = dev;
    }
    return worst;
}

static double qa_alsc_overcomp_pct(double center_luma, const qa_alsc_roi_stats stats[5])
{
    double worst = 0.0;
    size_t i;
    for (i = 1; i < 5; ++i) {
        double over = (stats[i].mean_luma - center_luma) / center_luma * 100.0;
        if (over > worst) worst = over;
    }
    return worst;
}

static void verify_alsc(qa_ctx *ctx, const qa_case_expect *c, const qa_images *a, const qa_images *b)
{
    enum { QA_ALSC_ROIS = 5 };
    qa_alsc_roi_stats as[QA_ALSC_ROIS], bs[QA_ALSC_ROIS];
    double a_clip, b_clip, a_dev, b_dev, a_over, b_over;
    unsigned a_max_rgb, b_max_rgb, a_max_y, b_max_y;
    size_t i;

    QA_CHECK(ctx, a->count == 1 && b->count == 1, "%s: expected single frame", c->case_id);
    if (a->count < 1 || b->count < 1) {
        return;
    }
    for (i = 0; i < QA_ALSC_ROIS; ++i) {
        qa_alsc_roi_compute(&a->frames[0], &c->rois[i], &as[i]);
        qa_alsc_roi_compute(&b->frames[0], &c->rois[i], &bs[i]);
    }
    qa_alsc_frame_compute(&a->frames[0], &a_clip, &a_max_rgb, &a_max_y);
    qa_alsc_frame_compute(&b->frames[0], &b_clip, &b_max_rgb, &b_max_y);

    /* Common arm_a baseline (ROI order: 0 center, 1 TL, 2 TR, 3 BL, 4 BR). */
    QA_CHECK(ctx, as[0].mean_y > 146.0 && as[0].mean_y < 152.0, "%s: A center Y=%.2f expected ~149", c->case_id,
             as[0].mean_y);
    for (i = 1; i < QA_ALSC_ROIS; ++i) {
        QA_CHECK(ctx, as[i].mean_y > 80.0 && as[i].mean_y < 110.0 && as[0].mean_y - as[i].mean_y > 30.0,
                 "%s: A corner %s Y=%.2f expected dark ~94", c->case_id, c->rois[i].name, as[i].mean_y);
        QA_CHECK(ctx, as[i].mean_luma < as[0].mean_luma - 30.0,
                 "%s: A corner %s luma=%.2f should be darker than center=%.2f", c->case_id, c->rois[i].name,
                 as[i].mean_luma, as[0].mean_luma);
    }
    QA_CHECK(ctx, as[1].mean_u < 122.0 && as[1].mean_v < 123.0, "%s: A TL chroma=%.1f/%.1f expected cast",
             c->case_id, as[1].mean_u, as[1].mean_v);
    QA_CHECK(ctx, as[2].mean_u > 134.0 && as[2].mean_v < 124.0, "%s: A TR chroma=%.1f/%.1f expected cast",
             c->case_id, as[2].mean_u, as[2].mean_v);
    QA_CHECK(ctx, as[3].mean_u < 122.0 && as[3].mean_v > 132.0, "%s: A BL chroma=%.1f/%.1f expected cast",
             c->case_id, as[3].mean_u, as[3].mean_v);
    QA_CHECK(ctx, as[4].mean_u > 134.0 && as[4].mean_v > 132.0, "%s: A BR chroma=%.1f/%.1f expected cast",
             c->case_id, as[4].mean_u, as[4].mean_v);
    QA_CHECK(ctx, a_clip == 0.0 && a_max_rgb < 250u && a_max_y < 235u, "%s: A baseline unexpectedly saturated (clip=%.4f maxRGB=%u maxY=%u)",
             c->case_id, a_clip, a_max_rgb, a_max_y);
    a_dev = qa_alsc_deviation_pct(as[0].mean_luma, as);
    a_over = qa_alsc_overcomp_pct(as[0].mean_luma, as);
    QA_CHECK(ctx, a_dev > 35.0 && a_dev < 48.0,
             "%s: A worst corner luma deviation=%.3f%% expected ~41.2%%", c->case_id, a_dev);
    QA_CHECK(ctx, a_over < 0.5, "%s: A should be dark vignette not overcompensation (over=%.2f%%)", c->case_id,
             a_over);

    if (c->variant == QA_VARIANT_NOCHANGE) {
        return;
    }
    if (c->variant == QA_VARIANT_POSITIVE) {
        for (i = 0; i < QA_ALSC_ROIS; ++i) {
            qa_y_stats sb;
            roi_y_stats(&b->frames[0], &c->rois[i], &sb);
            QA_CHECK(ctx, bs[i].mean_y > 148.0 && bs[i].mean_y < 152.0 && sb.stddev < 0.5,
                     "%s: B positive %s Y=%.2f std=%.2f expected flat 150", c->case_id, c->rois[i].name,
                     bs[i].mean_y, sb.stddev);
            QA_CHECK(ctx, bs[i].mean_u > 126.5 && bs[i].mean_u < 129.5 && bs[i].mean_v > 126.5 &&
                             bs[i].mean_v < 129.5,
                     "%s: B positive %s chroma=%.2f/%.2f expected neutral 128", c->case_id, c->rois[i].name,
                     bs[i].mean_u, bs[i].mean_v);
        }
        b_dev = qa_alsc_deviation_pct(bs[0].mean_luma, bs);
        QA_CHECK(ctx, b_dev < 2.0 && b_clip == 0.0, "%s: B positive deviation=%.2f%% clip=%.4f expected ~0/0",
                 c->case_id, b_dev, b_clip);
    } else if (c->variant == QA_VARIANT_SIDE_EFFECT) {
        /* New W9 unsaturated overcorrection: reverse luma deviation, neutral chroma. */
        QA_CHECK(ctx, b_clip == 0.0 && b_max_rgb < 250u && b_max_y < 235u,
                 "%s: B overcorr must be unsaturated (frame clip=%.4f maxRGB=%u maxY=%u)", c->case_id, b_clip,
                 b_max_rgb, b_max_y);
        QA_CHECK(ctx, bs[0].mean_y > 148.0 && bs[0].mean_y < 160.0,
                 "%s: B overcorr center Y=%.2f expected ~151", c->case_id, bs[0].mean_y);
        for (i = 1; i < QA_ALSC_ROIS; ++i) {
            QA_CHECK(ctx, bs[i].mean_y > 200.0 && bs[i].mean_y < 235.0,
                     "%s: B overcorr corner %s Y=%.2f expected over-bright ~213 and <235", c->case_id,
                     c->rois[i].name, bs[i].mean_y);
            QA_CHECK(ctx, bs[i].clip_fraction == 0.0 && bs[i].mean_luma < 245.0,
                     "%s: B overcorr corner %s clip=%.4f meanLuma=%.2f", c->case_id, c->rois[i].name,
                     bs[i].clip_fraction, bs[i].mean_luma);
            QA_CHECK(ctx, bs[i].mean_luma > bs[0].mean_luma + 40.0,
                     "%s: B overcorr corner %s luma=%.2f should exceed center luma=%.2f", c->case_id,
                     c->rois[i].name, bs[i].mean_luma, bs[0].mean_luma);
        }
        for (i = 0; i < QA_ALSC_ROIS; ++i) {
            QA_CHECK(ctx, bs[i].mean_u > 126.5 && bs[i].mean_u < 129.5 && bs[i].mean_v > 126.5 &&
                             bs[i].mean_v < 129.5,
                     "%s: B overcorr %s chroma=%.2f/%.2f expected neutral 128", c->case_id, c->rois[i].name,
                     bs[i].mean_u, bs[i].mean_v);
        }
        b_dev = qa_alsc_deviation_pct(bs[0].mean_luma, bs);
        b_over = qa_alsc_overcomp_pct(bs[0].mean_luma, bs);
        QA_CHECK(ctx, b_dev > 42.0 && b_dev < 50.0,
                 "%s: B overcorr worst corner deviation=%.3f%% expected ~46.2%%", c->case_id, b_dev);
        QA_CHECK(ctx, b_dev > a_dev + 1.0,
                 "%s: B overcorr deviation=%.3f%% must exceed A=%.3f%% by >1.0pp", c->case_id, b_dev, a_dev);
        QA_CHECK(ctx, b_over > 3.0 && b_over > a_over + 1.0,
                 "%s: B overcompensation=%.3f%% must hit cost threshold (>3%% and >A+1pp, A=%.3f%%)",
                 c->case_id, b_over, a_over);
    } else {
        /* Original saturated overcorrection retained as unverified negative guard. */
        QA_CHECK(ctx, bs[0].mean_y > 147.0 && bs[0].mean_y < 156.0,
                 "%s: saturated guard B center Y=%.2f expected ~150", c->case_id, bs[0].mean_y);
        QA_CHECK(ctx, b_clip > 0.05 && b_max_rgb == 255u && b_max_y == 235u,
                 "%s: saturated guard must be truly saturated (frame clip=%.4f maxRGB=%u maxY=%u)", c->case_id,
                 b_clip, b_max_rgb, b_max_y);
        for (i = 1; i < QA_ALSC_ROIS; ++i) {
            double y235_frac =
                (double)roi_count_y_value(&b->frames[0], &c->rois[i], 235u) /
                ((double)c->rois[i].width * (double)c->rois[i].height);
            QA_CHECK(ctx, bs[i].mean_y > 215.0 && bs[i].mean_y <= 235.0,
                     "%s: saturated guard corner %s Y=%.2f expected ~224", c->case_id, c->rois[i].name,
                     bs[i].mean_y);
            QA_CHECK(ctx, bs[i].max_y == 235u && bs[i].max_rgb == 255u && bs[i].clip_fraction >= 0.05,
                     "%s: saturated guard corner %s clip=%.4f maxRGB=%u maxY=%u must reach saturation", c->case_id,
                     c->rois[i].name, bs[i].clip_fraction, bs[i].max_rgb, bs[i].max_y);
            QA_CHECK(ctx, y235_frac > 0.10, "%s: saturated guard corner %s Y=235 fraction=%.3f expected >0.10",
                     c->case_id, c->rois[i].name, y235_frac);
            QA_CHECK(ctx, bs[i].mean_luma > 225.0 && bs[i].mean_luma < 245.0,
                     "%s: saturated guard corner %s meanLuma=%.2f expected high", c->case_id, c->rois[i].name,
                     bs[i].mean_luma);
        }
        QA_CHECK(ctx, bs[1].mean_u > 133.0 && bs[1].mean_v > 132.0,
                 "%s: saturated guard TL chroma=%.1f/%.1f expected reverse cast", c->case_id, bs[1].mean_u,
                 bs[1].mean_v);
        QA_CHECK(ctx, bs[2].mean_u < 123.0 && bs[2].mean_v > 132.0,
                 "%s: saturated guard TR chroma=%.1f/%.1f expected reverse cast", c->case_id, bs[2].mean_u,
                 bs[2].mean_v);
        QA_CHECK(ctx, bs[3].mean_u > 133.0 && bs[3].mean_v < 123.0,
                 "%s: saturated guard BL chroma=%.1f/%.1f expected reverse cast", c->case_id, bs[3].mean_u,
                 bs[3].mean_v);
        QA_CHECK(ctx, bs[4].mean_u < 123.0 && bs[4].mean_v < 123.0,
                 "%s: saturated guard BR chroma=%.1f/%.1f expected reverse cast", c->case_id, bs[4].mean_u,
                 bs[4].mean_v);
    }
}

static const unsigned char g_chart_rgb[4][6][3] = {
    {{115, 82, 68}, {194, 150, 130}, {98, 122, 157}, {87, 108, 67}, {133, 128, 177}, {103, 189, 170}},
    {{214, 126, 44}, {80, 91, 166}, {193, 90, 99}, {94, 60, 108}, {157, 188, 64}, {224, 163, 46}},
    {{56, 61, 150}, {70, 148, 73}, {175, 54, 60}, {231, 199, 31}, {187, 86, 149}, {8, 133, 161}},
    {{242, 242, 242}, {200, 200, 200}, {160, 160, 160}, {122, 122, 122}, {85, 85, 85}, {42, 42, 42}},
};

static void ccm_patch_mean(const qa_image *img, uint32_t row, uint32_t col, double out_rgb[3])
{
    uint32_t x0 = col * (img->width / 6u);
    uint32_t x1 = (col + 1u) * (img->width / 6u);
    uint32_t y0 = row * (img->height / 4u);
    uint32_t y1 = (row + 1u) * (img->height / 4u);
    uint32_t x, y;
    double sum[3] = {0.0, 0.0, 0.0};
    uint32_t count = 0;
    for (y = y0 + 2u; y < y1 - 2u; ++y) {
        for (x = x0 + 2u; x < x1 - 2u; ++x) {
            const unsigned char *p = qa_img_rgb(img, x, y);
            sum[0] += p[0];
            sum[1] += p[1];
            sum[2] += p[2];
            ++count;
        }
    }
    out_rgb[0] = sum[0] / count;
    out_rgb[1] = sum[1] / count;
    out_rgb[2] = sum[2] / count;
}

static void verify_ccm(qa_ctx *ctx, const qa_case_expect *c, const qa_images *a, const qa_images *b,
                       const qa_images *ref)
{
    double err_a = 0.0, err_b = 0.0;
    double neutral_range_a = 0.0, neutral_range_b = 0.0;
    size_t clip_b_white = 0;
    size_t clip_b_positive = 0;
    uint32_t row, col;

    QA_CHECK(ctx, a->count == 1 && b->count == 1 && ref != NULL && ref->count == 1,
             "%s: expected single A/B/reference frame", c->case_id);
    if (a->count < 1 || b->count < 1 || ref == NULL || ref->count < 1) {
        return;
    }
    /* Verify the generated chart reference equals the frozen known colours. */
    for (row = 0; row < 4; ++row) {
        for (col = 0; col < 6; ++col) {
            double mean[3];
            ccm_patch_mean(&ref->frames[0], row, col, mean);
            QA_CHECK(ctx, fabs(mean[0] - g_chart_rgb[row][col][0]) < 0.01 &&
                             fabs(mean[1] - g_chart_rgb[row][col][1]) < 0.01 &&
                             fabs(mean[2] - g_chart_rgb[row][col][2]) < 0.01,
                     "%s: chart_ref patch r%u c%u mean=%.2f/%.2f/%.2f expected %u/%u/%u", c->case_id,
                     (unsigned)row, (unsigned)col, mean[0], mean[1], mean[2], (unsigned)g_chart_rgb[row][col][0],
                     (unsigned)g_chart_rgb[row][col][1], (unsigned)g_chart_rgb[row][col][2]);
        }
    }
    for (row = 0; row < 4; ++row) {
        for (col = 0; col < 6; ++col) {
            double ma[3], mb[3];
            int ch;
            double range_b;
            ccm_patch_mean(&a->frames[0], row, col, ma);
            ccm_patch_mean(&b->frames[0], row, col, mb);
            for (ch = 0; ch < 3; ++ch) {
                err_a += fabs(ma[ch] - (double)g_chart_rgb[row][col][ch]);
                err_b += fabs(mb[ch] - (double)g_chart_rgb[row][col][ch]);
            }
            if (row == 3) {
                double range_a;
                double min_a = ma[0], max_a = ma[0], min_b = mb[0], max_b = mb[0];
                for (ch = 1; ch < 3; ++ch) {
                    if (ma[ch] < min_a) min_a = ma[ch];
                    if (ma[ch] > max_a) max_a = ma[ch];
                    if (mb[ch] < min_b) min_b = mb[ch];
                    if (mb[ch] > max_b) max_b = mb[ch];
                }
                range_a = max_a - min_a;
                range_b = max_b - min_b;
                neutral_range_a += range_a;
                neutral_range_b += range_b;
            }
        }
    }
    err_a /= 72.0;
    err_b /= 72.0;
    neutral_range_a /= 6.0;
    neutral_range_b /= 6.0;

    {
        uint32_t x, y;
        for (y = 0; y < 64u; ++y) {
            for (x = 0; x < 96u; ++x) {
                const unsigned char *p = qa_img_rgb(&b->frames[0], x, y);
                if (p[0] == 255u || p[1] == 255u || p[2] == 255u || p[0] == 0u || p[1] == 0u || p[2] == 0u) {
                    ++clip_b_positive;
                }
                if (y >= 48u && y < 64u && x < 16u && p[1] == 255u) {
                    ++clip_b_white;
                }
            }
        }
    }
    QA_CHECK(ctx, err_a > 8.0 && err_a < 15.0, "%s: A chart mean abs error=%.3f expected ~11.33", c->case_id,
             err_a);
    QA_CHECK(ctx, neutral_range_a > 10.0, "%s: A neutral row mean range=%.2f expected ~16", c->case_id,
             neutral_range_a);
    if (c->variant == QA_VARIANT_NOCHANGE) {
        return;
    }
    if (c->variant == QA_VARIANT_POSITIVE) {
        QA_CHECK(ctx, err_b < 3.0, "%s: B positive chart mean abs error=%.3f expected ~1.10", c->case_id, err_b);
        QA_CHECK(ctx, neutral_range_b < 1.5, "%s: B positive neutral range=%.2f expected 0", c->case_id,
                 neutral_range_b);
        QA_CHECK(ctx, clip_b_positive == 0, "%s: B positive should not clip any RGB sample (found %lu)", c->case_id,
                 (unsigned long)clip_b_positive);
    } else {
        QA_CHECK(ctx, err_b > 2.0 && err_b < 6.0 && err_b < err_a - 4.0,
                 "%s: B neutral_cast chart error=%.3f should improve over A=%.3f", c->case_id, err_b, err_a);
        QA_CHECK(ctx, neutral_range_b >= 15.0, "%s: B neutral_cast neutral range=%.2f expected ~21-24", c->case_id,
                 neutral_range_b);
        QA_CHECK(ctx, clip_b_white > 0, "%s: B neutral_cast white patch should clip G to 255", c->case_id);
    }
}

static double qa_demosaic_line_gradient(const qa_image *img, const qa_roi_expect *lines)
{
    double total = 0.0;
    size_t transitions = (size_t)(lines->width - 1u) * lines->height;
    uint32_t x, y;
    int ch;
    for (y = lines->y; y < lines->y + lines->height; ++y) {
        for (x = lines->x; x + 1u < lines->x + lines->width; ++x) {
            const unsigned char *p0 = qa_img_rgb(img, x, y);
            const unsigned char *p1 = qa_img_rgb(img, x + 1u, y);
            for (ch = 0; ch < 3; ++ch) {
                total += fabs((double)p1[ch] - (double)p0[ch]);
            }
        }
    }
    return total / ((double)transitions * 3.0);
}

static void verify_demosaic(qa_ctx *ctx, const qa_case_expect *c, const qa_images *a, const qa_images *b,
                            const qa_images *ref)
{
    const qa_roi_expect *edges = &c->rois[0];
    const qa_roi_expect *lines = &c->rois[1];
    uint32_t x, y;
    size_t ref_mismatch = 0;
    size_t edge_strong_a = 0, edge_strong_b = 0;
    double chroma_a = 0.0, chroma_b = 0.0;
    double grad_a, grad_b, grad_ref;
    size_t edge_pixels = (size_t)edges->width * edges->height;
    size_t a_ref_inside_edges = 0, a_ref_outside_edges = 0;
    size_t b_ref_total = 0, b_ref_inside_lines = 0, b_ref_outside_lines = 0;

    QA_CHECK(ctx, a->count == 1 && b->count == 1 && ref != NULL && ref->count == 1,
             "%s: expected single A/B/reference frame", c->case_id);
    if (a->count < 1 || b->count < 1 || ref == NULL || ref->count < 1) {
        return;
    }
    /* Validate analytic full_color reference. */
    for (y = 8u; y < 48u; ++y) {
        for (x = 8u; x < 56u; ++x) {
            int bright = (int)(x * 39u) < (int)(20u * 39u + (y - 8u) * 22u);
            unsigned v = bright ? 200u : 56u;
            const unsigned char *p = qa_img_rgb(&ref->frames[0], x, y);
            if (p[0] != v || p[1] != v || p[2] != v) {
                ++ref_mismatch;
            }
        }
        for (x = 60u; x < 88u; ++x) {
            unsigned v = (((x - 60u) / 2u) & 1u) ? 45u : 225u;
            const unsigned char *p = qa_img_rgb(&ref->frames[0], x, y);
            if (p[0] != v || p[1] != v || p[2] != v) {
                ++ref_mismatch;
            }
        }
    }
    {
        static const unsigned char bars[6][3] = {
            {200, 120, 90}, {70, 110, 180}, {80, 160, 90},
            {200, 70, 70},  {220, 200, 60}, {235, 235, 235},
        };
        uint32_t seg;
        for (seg = 0; seg < 6u; ++seg) {
            const unsigned char *p = qa_img_rgb(&ref->frames[0], seg * 16u + 8u, 60u);
            if (p[0] != bars[seg][0] || p[1] != bars[seg][1] || p[2] != bars[seg][2]) {
                ++ref_mismatch;
            }
        }
    }
    QA_CHECK(ctx, ref_mismatch == 0, "%s: analytic full_color reference mismatch count=%lu", c->case_id,
             (unsigned long)ref_mismatch);

    /* Full-frame relation to full_color reference (W9 sample purity). */
    for (y = 0; y < 64u; ++y) {
        for (x = 0; x < 96u; ++x) {
            const unsigned char *pa = qa_img_rgb(&a->frames[0], x, y);
            const unsigned char *pb = qa_img_rgb(&b->frames[0], x, y);
            const unsigned char *pr = qa_img_rgb(&ref->frames[0], x, y);
            int diff_a = pa[0] != pr[0] || pa[1] != pr[1] || pa[2] != pr[2];
            int diff_b = pb[0] != pr[0] || pb[1] != pr[1] || pb[2] != pr[2];
            int in_edges = x >= edges->x && x < edges->x + edges->width && y >= edges->y &&
                           y < edges->y + edges->height;
            int in_lines = x >= lines->x && x < lines->x + lines->width && y >= lines->y &&
                           y < lines->y + lines->height;
            if (diff_a) {
                if (in_edges) ++a_ref_inside_edges;
                else ++a_ref_outside_edges;
            }
            if (diff_b) {
                ++b_ref_total;
                if (in_lines) ++b_ref_inside_lines;
                else ++b_ref_outside_lines;
            }
        }
    }
    QA_CHECK(ctx, a_ref_inside_edges > 0 && a_ref_outside_edges == 0,
             "%s: A must differ from full_color only inside edges ROI (inside=%lu outside=%lu)", c->case_id,
             (unsigned long)a_ref_inside_edges, (unsigned long)a_ref_outside_edges);

    /* Edge false-colour metrics. */
    for (y = edges->y; y < edges->y + edges->height; ++y) {
        for (x = edges->x; x < edges->x + edges->width; ++x) {
            const unsigned char *pa = qa_img_rgb(&a->frames[0], x, y);
            const unsigned char *pb = qa_img_rgb(&b->frames[0], x, y);
            int dr_a = (int)pa[0] - (int)pa[1];
            int dg_a = (int)pa[1] - (int)pa[2];
            int dr_b = (int)pb[0] - (int)pb[1];
            int dg_b = (int)pb[1] - (int)pb[2];
            int abs_a = (dr_a < 0 ? -dr_a : dr_a) + (dg_a < 0 ? -dg_a : dg_a);
            int abs_b = (dr_b < 0 ? -dr_b : dr_b) + (dg_b < 0 ? -dg_b : dg_b);
            chroma_a += (double)abs_a;
            chroma_b += (double)abs_b;
            if (abs_a >= 20) ++edge_strong_a;
            if (abs_b >= 20) ++edge_strong_b;
        }
    }
    chroma_a /= (double)edge_pixels;
    chroma_b /= (double)edge_pixels;

    grad_a = qa_demosaic_line_gradient(&a->frames[0], lines);
    grad_b = qa_demosaic_line_gradient(&b->frames[0], lines);
    grad_ref = qa_demosaic_line_gradient(&ref->frames[0], lines);

    QA_CHECK(ctx, chroma_a > 3.0 && chroma_a < 10.0, "%s: A edges chroma error=%.3f expected ~5.17", c->case_id,
             chroma_a);
    QA_CHECK(ctx, edge_strong_a >= 100, "%s: A edges strong false-colour pixels=%lu expected >=100", c->case_id,
             (unsigned long)edge_strong_a);
    QA_CHECK(ctx, grad_a > 75.0 && grad_a < 95.0 && fabs(grad_a - grad_ref) < 1e-9,
             "%s: A fine_lines gradient=%.2f expected ~86.67 and equal to ref=%.2f", c->case_id, grad_a,
             grad_ref);
    if (c->variant == QA_VARIANT_NOCHANGE) {
        return;
    }
    QA_CHECK(ctx, chroma_b < 0.25 && edge_strong_b == 0,
             "%s: B edges should remove false colour (chroma=%.3f strong=%lu)", c->case_id, chroma_b,
             (unsigned long)edge_strong_b);
    if (c->variant == QA_VARIANT_SIDE_EFFECT) {
        QA_CHECK(ctx, b_ref_outside_lines == 0 && b_ref_inside_lines > 0,
                 "%s: blur B must differ from full_color only inside fine_lines ROI (inside=%lu outside=%lu)",
                 c->case_id, (unsigned long)b_ref_inside_lines, (unsigned long)b_ref_outside_lines);
        QA_CHECK(ctx, grad_b < 0.3 * grad_ref && grad_b > 3.0,
                 "%s: B blur fine_lines gradient=%.2f expected ~10 vs ref=%.2f", c->case_id, grad_b, grad_ref);
    } else {
        /* Positive W9 sample must be lossless and bit-identical to full_color reference. */
        QA_CHECK(ctx, b_ref_total == 0,
                 "%s: positive B must equal full_color reference on every pixel (diff count=%lu)", c->case_id,
                 (unsigned long)b_ref_total);
        QA_CHECK(ctx, fabs(grad_b - grad_ref) < 1e-9 && fabs(grad_b - grad_a) < 1e-9,
                 "%s: positive fine_lines gradient=%.2f must equal ref/A=%.2f/%.2f (lossless)", c->case_id,
                 grad_b, grad_ref, grad_a);
    }
}

/* --------------------------- per-case full check ------------------------- */

static void verify_case_from_cwds(qa_ctx *ctx, const qa_case_expect *c, const char *work_dir,
                                  const char *samples_dir, int *loaded_first, isp_eval_manifest *m_first)
{
    char cwd0[1024], cwd1[1024], cwd1_a[1024], cwd1_b[1024], cwd2[1024], cwd2_a[1024], cwd3[1024];
    char rel0[1024], rel1[1024], rel2[1024];
    char orig[1024];
    char err[512];
    const char *cwds[4];
    const char *rels[4];
    int idx;

    if (qa_path_join(cwd0, sizeof(cwd0), work_dir, "") != 0 ||
        qa_path_join(cwd1, sizeof(cwd1), work_dir, "cwd_b") != 0 ||
        qa_path_join(cwd1_a, sizeof(cwd1_a), cwd1, "nested") != 0 ||
        qa_path_join(cwd1_b, sizeof(cwd1_b), cwd1_a, "deep") != 0 ||
        qa_path_join(cwd2, sizeof(cwd2), work_dir, "cwd_c") != 0 ||
        qa_path_join(cwd2_a, sizeof(cwd2_a), cwd2, "other") != 0 ||
        qa_path_join(cwd3, sizeof(cwd3), samples_dir, c->case_id) != 0) {
        QA_CHECK(ctx, 0, "%s: cwd path construction failed", c->case_id);
        return;
    }
    err[0] = '\0';
    if (qa_ensure_dir(cwd1_b, err, sizeof(err)) != 0 || qa_ensure_dir(cwd2_a, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot create cwd directories: %s", c->case_id, err);
        return;
    }
    if (qa_getcwd(orig, sizeof(orig)) != 0) {
        orig[0] = '\0';
    }
    (void)snprintf(rel0, sizeof(rel0), "synth_out/%s/manifest.ini", c->case_id);
    (void)snprintf(rel1, sizeof(rel1), "../../../synth_out/%s/manifest.ini", c->case_id);
    (void)snprintf(rel2, sizeof(rel2), "../../synth_out/%s/manifest.ini", c->case_id);
    cwds[0] = cwd0;
    cwds[1] = cwd1_b;
    cwds[2] = cwd2_a;
    cwds[3] = cwd3;
    rels[0] = rel0;
    rels[1] = rel1;
    rels[2] = rel2;
    rels[3] = "manifest.ini";

    for (idx = 0; idx < 4; ++idx) {
        isp_eval_manifest m;
        isp_eval_error lerr;
        isp_eval_status st;
        isp_eval_source *sa = NULL, *sb = NULL;
        isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT];
        int k;
        memset(&m, 0, sizeof(m));
        memset(refs, 0, sizeof(refs));
        err[0] = '\0';
        if (qa_chdir(cwds[idx], err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: chdir failed for cwd#%d: %s", c->case_id, idx, err);
            continue;
        }
        isp_eval_error_clear(&lerr);
        st = isp_eval_manifest_load_file(rels[idx], &m, &lerr);
        QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: manifest load from cwd#%d ('%s') failed (%s): %s", c->case_id, idx,
                 rels[idx], isp_eval_status_name(st), lerr.message);
        if (st != ISP_EVAL_OK) {
            continue;
        }
        QA_CHECK(ctx, m.provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK && m.module == c->module &&
                         strcmp(m.case_id, c->case_id) == 0 && m.switch_confirmed,
                 "%s: manifest from cwd#%d key fields mismatch", c->case_id, idx);
        QA_CHECK(ctx, path_is_absolute(m.arm_a.path) && path_is_absolute(m.arm_b.path),
                 "%s: manifest from cwd#%d paths not absolute", c->case_id, idx);
        if (idx == 0) {
            verify_manifest_fields(ctx, c, &m, "file_interface");
            *m_first = m;
            *loaded_first = 1;
        } else {
            QA_CHECK(ctx, strcmp(m.arm_a.path, m_first->arm_a.path) == 0 &&
                             strcmp(m.arm_b.path, m_first->arm_b.path) == 0,
                     "%s: manifest from cwd#%d resolved paths differ", c->case_id, idx);
        }
        isp_eval_error_clear(&lerr);
        st = isp_eval_file_source_open(&m.arm_a, &sa, &lerr);
        QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: cwd#%d open arm_a failed: %s", c->case_id, idx, lerr.message);
        isp_eval_error_clear(&lerr);
        st = isp_eval_file_source_open(&m.arm_b, &sb, &lerr);
        QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: cwd#%d open arm_b failed: %s", c->case_id, idx, lerr.message);
        if (sa != NULL && sb != NULL) {
            isp_eval_frame_view fv;
            isp_eval_source_info info;
            isp_eval_error_clear(&lerr);
            st = isp_eval_source_get_info(sa, &info, &lerr);
            QA_CHECK(ctx, st == ISP_EVAL_OK && info.format == c->format && info.width == c->width &&
                             info.height == c->height && info.frame_count == c->source_frames,
                     "%s: cwd#%d arm_a info mismatch: %s", c->case_id, idx, lerr.message);
            isp_eval_error_clear(&lerr);
            st = isp_eval_source_next(sa, &fv, &lerr);
            QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: cwd#%d arm_a first frame read failed: %s", c->case_id, idx,
                     lerr.message);
            if (st == ISP_EVAL_OK) {
                isp_eval_error_clear(&lerr);
                QA_CHECK(ctx, isp_eval_frame_validate(&fv, &lerr) == ISP_EVAL_OK,
                         "%s: cwd#%d arm_a frame invalid: %s", c->case_id, idx, lerr.message);
            }
            isp_eval_error_clear(&lerr);
            st = isp_eval_source_next(sb, &fv, &lerr);
            QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: cwd#%d arm_b first frame read failed: %s", c->case_id, idx,
                     lerr.message);
        }
        for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
            if (m.refs[k].present && m.refs[k].valid) {
                isp_eval_frame_view fv;
                isp_eval_error_clear(&lerr);
                st = isp_eval_file_source_open(&m.refs[k].source, &refs[k], &lerr);
                QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: cwd#%d open ref[%d] failed: %s", c->case_id, idx, k,
                         lerr.message);
                if (refs[k] != NULL) {
                    isp_eval_error_clear(&lerr);
                    st = isp_eval_source_reset(refs[k], &lerr);
                    if (st == ISP_EVAL_OK) {
                        isp_eval_error_clear(&lerr);
                        st = isp_eval_source_next(refs[k], &fv, &lerr);
                    }
                    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: cwd#%d read ref[%d] failed: %s", c->case_id, idx, k,
                             lerr.message);
                }
            }
        }
        for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
            if (refs[k] != NULL) {
                isp_eval_source_close(refs[k]);
            }
        }
        isp_eval_source_close(sa);
        isp_eval_source_close(sb);
    }
    if (orig[0] != '\0') {
        err[0] = '\0';
        (void)qa_chdir(orig, err, sizeof(err));
    }
}

static void verify_case_full(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m)
{
    qa_images images_a, images_b;
    qa_images ref_images[ISP_EVAL_REF_KIND_COUNT];
    char err[512];
    int k;
    int ok = 1;

    memset(&images_a, 0, sizeof(images_a));
    memset(&images_b, 0, sizeof(images_b));
    memset(ref_images, 0, sizeof(ref_images));
    err[0] = '\0';
    if (qa_source_read_all(&m->arm_a, NULL, &images_a, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: arm_a full read failed: %s", c->case_id, err);
        ok = 0;
    }
    err[0] = '\0';
    if (qa_source_read_all(&m->arm_b, NULL, &images_b, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: arm_b full read failed: %s", c->case_id, err);
        ok = 0;
    }
    for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
        if (m->refs[k].present && m->refs[k].valid) {
            err[0] = '\0';
            if (qa_source_read_all(&m->refs[k].source, NULL, &ref_images[k], err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: ref[%d] full read failed: %s", c->case_id, k, err);
                ok = 0;
            }
        }
    }
    if (ok) {
        QA_CHECK(ctx, images_a.count == c->source_frames && images_b.count == c->source_frames,
                 "%s: source frames read=%lu/%lu expected %u", c->case_id, (unsigned long)images_a.count,
                 (unsigned long)images_b.count, (unsigned)c->source_frames);
        verify_pair_reader(ctx, c, m, &images_a, &images_b);
        verify_ab_relation(ctx, c, &images_a, &images_b);
        switch (c->kind) {
        case QA_KIND_3DNR:
            verify_3dnr(ctx, c, &images_a, &images_b);
            break;
        case QA_KIND_HDR:
        case QA_KIND_WDR:
            verify_hdrwdr(ctx, c, &images_a, &images_b);
            break;
        case QA_KIND_ALSC:
            verify_alsc(ctx, c, &images_a, &images_b);
            break;
        case QA_KIND_CCM:
            verify_ccm(ctx, c, &images_a, &images_b,
                       &ref_images[ISP_EVAL_REF_COLOR_CHART]);
            break;
        case QA_KIND_DEMOSAIC:
            verify_demosaic(ctx, c, &images_a, &images_b, &ref_images[ISP_EVAL_REF_FULL_COLOR]);
            break;
        }
    }
    qa_images_free(&images_a);
    qa_images_free(&images_b);
    for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
        qa_images_free(&ref_images[k]);
    }
}

int qa_run_file_interface(const char *synth_exe, const char *work_dir)
{
    qa_ctx ctx;
    char synth_abs[1200];
    char work_abs[1200];
    char samples[1024];
    char err[512];
    const qa_case_expect *cases;
    size_t total = 0, i;
    int before;

    qa_ctx_init(&ctx, "file_interface");
    if (qa_make_absolute(synth_exe, synth_abs, sizeof(synth_abs)) != 0 ||
        qa_make_absolute(work_dir, work_abs, sizeof(work_abs)) != 0) {
        QA_CHECK(&ctx, 0, "cannot resolve synth/work paths to absolute paths");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(samples, sizeof(samples), work_abs, "synth_out") != 0) {
        QA_CHECK(&ctx, 0, "work dir path too long: %s", work_dir);
        return qa_ctx_finish(&ctx);
    }
    err[0] = '\0';
    if (qa_generate_samples(synth_abs, samples, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "synth generator failed: %s", err);
        return qa_ctx_finish(&ctx);
    }
    verify_generated_tree(&ctx, work_abs);

    cases = qa_cases(&total);
    for (i = 0; i < total; ++i) {
        const qa_case_expect *c = &cases[i];
        isp_eval_manifest m;
        int loaded = 0;
        memset(&m, 0, sizeof(m));
        before = ctx.failures;
        verify_case_from_cwds(&ctx, c, work_abs, samples, &loaded, &m);
        if (loaded) {
            verify_case_full(&ctx, c, &m);
        } else {
            QA_CHECK(&ctx, 0, "%s: no manifest loaded from any cwd", c->case_id);
        }
        (void)printf("%s %s (failures so far: %d)\n", ctx.failures == before ? "OK" : "FAIL", c->case_id,
                     ctx.failures);
    }
    return qa_ctx_finish(&ctx);
}
