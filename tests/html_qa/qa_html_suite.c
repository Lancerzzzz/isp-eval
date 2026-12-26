#include "qa_html_suite.h"

#include "qa_html_check.h"
#include "qa_html_expected.h"
#include "qa_html_report.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_proc_counter = 0;

static void qa_forbid_add(char storage[16][QA_HTML_PATH_MAX], size_t *count, const char *path)
{
    size_t i;
    size_t n;

    if (path == NULL || path[0] == '\0' || *count >= 16u) {
        return;
    }
    for (i = 0u; i < *count; ++i) {
        if (strcmp(storage[i], path) == 0) {
            return;
        }
    }
    n = strlen(path);
    if (n >= QA_HTML_PATH_MAX) {
        return;
    }
    memcpy(storage[*count], path, n + 1u);
    ++*count;
    if (strchr(path, '/') != NULL || strchr(path, '\\') != NULL) {
        char alt[QA_HTML_PATH_MAX];
        size_t j;
        for (j = 0u; j < n; ++j) {
            alt[j] = path[j] == '\\' ? '/' : (path[j] == '/' ? '\\' : path[j]);
        }
        alt[n] = '\0';
        if (strcmp(alt, path) != 0 && *count < 16u) {
            int duplicate = 0;
            for (i = 0u; i < *count; ++i) {
                if (strcmp(storage[i], alt) == 0) {
                    duplicate = 1;
                    break;
                }
            }
            if (!duplicate) {
                memcpy(storage[*count], alt, n + 1u);
                ++*count;
            }
        }
    }
}

static size_t qa_build_forbidden(char storage[16][QA_HTML_PATH_MAX], const char *const *paths,
                                 size_t path_count, const char *extra1, const char *extra2, const char **out)
{
    size_t count = 0u;
    size_t i;

    for (i = 0u; i < path_count; ++i) {
        if (paths[i] != NULL) {
            qa_forbid_add(storage, &count, paths[i]);
        }
    }
    if (extra1 != NULL) {
        qa_forbid_add(storage, &count, extra1);
    }
    if (extra2 != NULL) {
        qa_forbid_add(storage, &count, extra2);
    }
    for (i = 0u; i < count; ++i) {
        out[i] = storage[i];
    }
    return count;
}

static int qa_run_tool(qa_ctx *ctx, const char *work, const char *const *argv, size_t argc,
                       qa_proc_result *res)
{
    char tag[32];
    int rc;

    ++g_proc_counter;
    (void)snprintf(tag, sizeof(tag), "p%04d", g_proc_counter);
    rc = qa_run_process(ctx, argv, argc, work, tag, res);
    if (rc != 0) {
        QA_CHECK(ctx, 0, "failed to build process command for %s", argv != NULL && argc > 0u ? argv[0] : "?");
        return -1;
    }
    return 0;
}

static int qa_prepare_work(qa_ctx *ctx, const qa_paths *paths)
{
    QA_CHECK(ctx, paths->work[0] != '\0', "work directory argument is empty");
    if (paths->work[0] == '\0') {
        return -1;
    }
    if (qa_remove_tree(paths->work) != 0) {
        QA_CHECK(ctx, 0, "cannot clean work directory %s", paths->work);
        return -1;
    }
    if (qa_mkdir_p(paths->work) != 0) {
        QA_CHECK(ctx, 0, "cannot create work directory %s", paths->work);
        return -1;
    }
    return 0;
}

static int qa_probe_runtime(qa_ctx *ctx, const qa_paths *paths, const char *work)
{
    char out[QA_HTML_PATH_MAX];
    char missing[QA_HTML_PATH_MAX];
    const char *argv[6];
    qa_proc_result res;

    if (qa_path_join(out, sizeof(out), work, "__runtime_probe__.html") != 0 ||
        qa_path_join(missing, sizeof(missing), work, "__runtime_probe_missing__") != 0) {
        QA_CHECK(ctx, 0, "work path too long");
        return -1;
    }
    (void)remove(out);
    argv[0] = paths->cli;
    argv[1] = "report";
    argv[2] = "--input";
    argv[3] = missing;
    argv[4] = "--out";
    argv[5] = out;
    if (qa_run_tool(ctx, work, argv, 6u, &res) != 0) {
        return -1;
    }
    QA_CHECK(ctx, res.exit_code == 3, "runtime probe exit expected 3 got %d (stderr=%.160s)", res.exit_code,
             res.err != NULL ? res.err : "");
    if (res.err != NULL && strstr(res.err, "HTML report generation is not available in this build") != NULL) {
        QA_CHECK(ctx, 0, "parser/image targets present but CLI still reports missing HTML report library: %.160s",
                 res.err);
    }
    QA_CHECK(ctx, !qa_path_is_file(out), "runtime probe unexpectedly wrote HTML");
    (void)remove(out);
    qa_proc_result_free(&res);
    return 0;
}

static int qa_require_runtime(qa_ctx *ctx, const char *mode, const qa_paths *paths, const char *work)
{
    if (!paths->runtime_present || !paths->parser_present || !paths->image_present || !paths->report_present) {
        (void)printf("UNRUN/SKIPPED: html_qa.%s: missing HTML report parser/image library "
                     "(parser_target=%d image_target=%d report_target=%d runtime=%d); "
                     "not executed, not passed\n",
                     mode, paths->parser_present, paths->image_present, paths->report_present,
                     paths->runtime_present);
        (void)fflush(stdout);
        return QA_SKIP_RETURN_CODE;
    }
    if (!paths->cli_present || paths->cli[0] == '\0' || !qa_path_is_file(paths->cli)) {
        QA_CHECK(ctx, 0, "CLI executable missing despite target present: '%s'", paths->cli);
        return 1;
    }
    if (qa_probe_runtime(ctx, paths, work) != 0) {
        return 1;
    }
    return 0;
}

static const char *qa_generator_for_set(const qa_paths *paths, const char *fixture_set)
{
    if (strcmp(fixture_set, "legacy19") == 0) { return paths->gen_legacy; }
    if (strcmp(fixture_set, "detail15") == 0) { return paths->gen_detail; }
    if (strcmp(fixture_set, "optics16") == 0) { return paths->gen_optics; }
    if (strcmp(fixture_set, "render27") == 0) { return paths->gen_render; }
    if (strcmp(fixture_set, "trace45") == 0) { return paths->gen_trace; }
    return NULL;
}

static size_t qa_expected_set_count(const char *fixture_set)
{
    size_t count = 0u;
    size_t n = 0u;
    size_t i;
    const qa_html_case_expect *cases = qa_html_cases(&n);

    for (i = 0u; i < n; ++i) {
        if (strcmp(cases[i].fixture_set, fixture_set) == 0) {
            ++count;
        }
    }
    return count;
}

static int qa_run_generator(qa_ctx *ctx, const qa_paths *paths, const char *fixture_set, const char *work,
                            const char *samples_dir)
{
    const char *exe = qa_generator_for_set(paths, fixture_set);
    const char *argv[3];
    qa_proc_result res;
    qa_strlist dirs;
    size_t expected_count = qa_expected_set_count(fixture_set);
    size_t i;
    int rc = 0;

    QA_CHECK(ctx, exe != NULL && exe[0] != '\0' && qa_path_is_file(exe),
             "generator for %s missing: '%s'", fixture_set, exe != NULL ? exe : "?");
    if (exe == NULL || !qa_path_is_file(exe)) {
        return -1;
    }
    argv[0] = exe;
    argv[1] = "--out";
    argv[2] = samples_dir;
    if (qa_run_tool(ctx, work, argv, 3u, &res) != 0) {
        return -1;
    }
    QA_CHECK(ctx, res.exit_code == 0, "generator %s failed exit=%d stderr=%.160s", fixture_set, res.exit_code,
             res.err != NULL ? res.err : "");
    if (res.exit_code != 0) {
        qa_proc_result_free(&res);
        return -1;
    }
    qa_proc_result_free(&res);
    if (qa_list_dir(samples_dir, &dirs, 1, 0) != 0) {
        QA_CHECK(ctx, 0, "cannot list generated samples dir %s", samples_dir);
        return -1;
    }
    QA_CHECK(ctx, dirs.count == expected_count, "%s expected %lu case dirs got %lu", fixture_set,
             (unsigned long)expected_count, (unsigned long)dirs.count);
    for (i = 0u; i < dirs.count; ++i) {
        const qa_html_case_expect *exp = qa_html_find_case(dirs.items[i]);
        char manifest[QA_HTML_PATH_MAX];
        QA_CHECK(ctx, exp != NULL, "unexpected generated case %s", dirs.items[i]);
        if (exp != NULL) {
            QA_CHECK(ctx, strcmp(exp->fixture_set, fixture_set) == 0, "case %s generated in wrong set %s",
                     dirs.items[i], fixture_set);
        }
        if (qa_path_join(manifest, sizeof(manifest), samples_dir, dirs.items[i]) == 0) {
            char mfile[QA_HTML_PATH_MAX];
            if (qa_path_join(mfile, sizeof(mfile), manifest, "manifest.ini") == 0) {
                QA_CHECK(ctx, qa_path_is_file(mfile), "generated case %s lacks manifest.ini", dirs.items[i]);
            }
        }
    }
    qa_strlist_free(&dirs);
    return rc;
}

static int qa_run_case_generate(qa_ctx *ctx, const qa_paths *paths, const qa_html_case_expect *exp,
                                const char *work, char *report_dir, size_t report_cap, char *html_path,
                                size_t html_cap)
{
    const char *set_dir = qa_html_fixture_set_dir(exp->fixture_set);
    char parent[QA_HTML_PATH_MAX];
    char manifest[QA_HTML_PATH_MAX];
    const char *argv[6];
    qa_proc_result res;
    int rc = 0;

    if (set_dir == NULL || snprintf(report_dir, report_cap, "%s/reports/%s/%s", work, set_dir, exp->case_id) >=
                               (int)report_cap ||
        snprintf(html_path, html_cap, "%s/html/%s.html", work, exp->case_id) >= (int)html_cap ||
        snprintf(parent, sizeof(parent), "%s/reports/%s", work, set_dir) >= (int)sizeof(parent)) {
        QA_CHECK(ctx, 0, "path buffer overflow for case %s", exp->case_id);
        return -1;
    }
    if (qa_mkdir_p(parent) != 0 || qa_mkdir_p(work) != 0) {
        QA_CHECK(ctx, 0, "cannot create parent dir for case %s", exp->case_id);
        return -1;
    }
    {
        char html_parent[QA_HTML_PATH_MAX];
        (void)snprintf(html_parent, sizeof(html_parent), "%s/html", work);
        if (qa_mkdir_p(html_parent) != 0) {
            QA_CHECK(ctx, 0, "cannot create html dir for case %s", exp->case_id);
            return -1;
        }
    }
    (void)remove(html_path);
    (void)qa_remove_tree(report_dir);
    if (snprintf(manifest, sizeof(manifest), "%s/samples/%s/%s/manifest.ini", work, set_dir, exp->case_id) >=
        (int)sizeof(manifest)) {
        QA_CHECK(ctx, 0, "manifest path too long for case %s", exp->case_id);
        return -1;
    }
    QA_CHECK(ctx, qa_path_is_file(manifest), "generated manifest missing for %s: %s", exp->case_id, manifest);
    if (!qa_path_is_file(manifest)) {
        return -1;
    }
    argv[0] = paths->cli;
    argv[1] = exp->kind == QA_HTML_KIND_TRACE ? "trace" : "run";
    argv[2] = "--manifest";
    argv[3] = manifest;
    argv[4] = "--out";
    argv[5] = report_dir;
    if (qa_run_tool(ctx, work, argv, 6u, &res) != 0) {
        return -1;
    }
    QA_CHECK(ctx, res.exit_code == 0, "%s %s failed exit=%d stderr=%.180s", argv[1], exp->case_id,
             res.exit_code, res.err != NULL ? res.err : "");
    if (res.exit_code != 0) {
        rc = -1;
    }
    qa_proc_result_free(&res);
    if (rc != 0) {
        return rc;
    }
    {
        char sp[QA_HTML_PATH_MAX];
        char mp[QA_HTML_PATH_MAX];
        if (qa_path_join(sp, sizeof(sp), report_dir, "summary.txt") != 0 ||
            qa_path_join(mp, sizeof(mp), report_dir, "metrics.csv") != 0) {
            QA_CHECK(ctx, 0, "report path overflow for %s", exp->case_id);
            return -1;
        }
        QA_CHECK(ctx, qa_path_is_file(sp), "%s report summary.txt missing", exp->case_id);
        QA_CHECK(ctx, qa_path_is_file(mp), "%s report metrics.csv missing", exp->case_id);
    }
    argv[0] = paths->cli;
    argv[1] = "report";
    argv[2] = "--input";
    argv[3] = report_dir;
    argv[4] = "--out";
    argv[5] = html_path;
    if (qa_run_tool(ctx, work, argv, 6u, &res) != 0) {
        return -1;
    }
    QA_CHECK(ctx, res.exit_code == 0, "report CLI %s failed exit=%d stderr=%.200s", exp->case_id, res.exit_code,
             res.err != NULL ? res.err : "");
    if (res.exit_code != 0) {
        rc = -1;
    }
    qa_proc_result_free(&res);
    if (rc != 0) {
        return rc;
    }
    {
        size_t hsize = 0u;
        QA_CHECK(ctx, qa_path_is_file(html_path) && qa_file_size(html_path, &hsize) == 0 && hsize > 0u &&
                 hsize <= 67108864u, "%s HTML missing/empty/oversize", exp->case_id);
    }
    return 0;
}

static int qa_verify_html(qa_ctx *ctx, const qa_paths *paths, const char *report_dir, const char *html_path,
                          const qa_html_case_expect *frozen, const char *extra_forbidden)
{
    qa_report rep;
    char err[256];
    char *html = NULL;
    size_t len = 0u;
    const char *fpaths[4];
    char storage[16][QA_HTML_PATH_MAX];
    const char *forbidden[16];
    size_t fcount;

    err[0] = '\0';
    if (qa_report_load(report_dir, &rep, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "independent report parse failed for %s: %s", report_dir, err);
        return -1;
    }
    if (qa_read_file(html_path, &html, &len) != 0) {
        QA_CHECK(ctx, 0, "cannot read HTML %s", html_path);
        return -1;
    }
    fpaths[0] = paths->work;
    fpaths[1] = paths->source_root;
    fpaths[2] = report_dir;
    fpaths[3] = html_path;
    fcount = qa_build_forbidden(storage, fpaths, 4u, extra_forbidden, NULL, forbidden);
    (void)qa_html_check_report(ctx, html, len, &rep, frozen, forbidden, fcount);
    free(html);
    return 0;
}

static int qa_mode_table(const qa_paths *paths)
{
    qa_ctx ctx;
    char err[256];
    const qa_html_case_expect *cases;
    size_t count = 0u;
    size_t image_count = 0u;
    size_t trace_count = 0u;
    size_t metrics_total = 0u;
    size_t invalid_total = 0u;
    size_t roi_total = 0u;
    size_t ref_total = 0u;
    size_t verdicts[5] = {0u, 0u, 0u, 0u, 0u};
    size_t trace_ab[3] = {0u, 0u, 0u};
    size_t i;
    (void)paths;

    qa_ctx_init(&ctx, "html_qa.expected_table");
    err[0] = '\0';
    QA_CHECK(&ctx, qa_html_expected_validate(err, sizeof(err)) == 0, "frozen expected table invalid: %s", err);
    cases = qa_html_cases(&count);
    QA_CHECK(&ctx, count == QA_HTML_CASE_COUNT, "expected %u cases got %lu", QA_HTML_CASE_COUNT,
             (unsigned long)count);
    for (i = 0u; i < count; ++i) {
        const qa_html_case_expect *c = &cases[i];
        metrics_total += c->metric_count;
        invalid_total += (size_t)c->invalid_metric_count;
        if (c->kind == QA_HTML_KIND_IMAGE) {
            ++image_count;
            roi_total += c->roi_count;
            if (strcmp(c->outcome, "improved") == 0) { ++verdicts[0]; }
            else if (strcmp(c->outcome, "improved_with_cost") == 0) { ++verdicts[1]; }
            else if (strcmp(c->outcome, "no_significant_change") == 0) { ++verdicts[2]; }
            else if (strcmp(c->outcome, "worse") == 0) { ++verdicts[3]; }
            else if (strcmp(c->outcome, "unverified") == 0) { ++verdicts[4]; }
        } else {
            ++trace_count;
            ref_total += c->reference_count;
            if (strcmp(c->outcome, "improved") == 0) { ++trace_ab[0]; }
            else if (strcmp(c->outcome, "no_significant_change") == 0) { ++trace_ab[1]; }
            else if (strcmp(c->outcome, "unverified") == 0) { ++trace_ab[2]; }
        }
    }
    QA_CHECK(&ctx, image_count == QA_HTML_IMAGE_CASE_COUNT && trace_count == QA_HTML_TRACE_CASE_COUNT,
             "kind totals image=%lu trace=%lu", (unsigned long)image_count, (unsigned long)trace_count);
    QA_CHECK(&ctx, verdicts[0] == 25u && verdicts[1] == 24u && verdicts[2] == 25u && verdicts[3] == 2u &&
             verdicts[4] == 1u, "image verdict distribution %lu/%lu/%lu/%lu/%lu", (unsigned long)verdicts[0],
             (unsigned long)verdicts[1], (unsigned long)verdicts[2], (unsigned long)verdicts[3],
             (unsigned long)verdicts[4]);
    QA_CHECK(&ctx, trace_ab[0] == 22u && trace_ab[1] == 12u && trace_ab[2] == 11u,
             "trace controlled_ab distribution %lu/%lu/%lu", (unsigned long)trace_ab[0],
             (unsigned long)trace_ab[1], (unsigned long)trace_ab[2]);
    QA_CHECK(&ctx, qa_expected_set_count("legacy19") == 19u && qa_expected_set_count("detail15") == 15u &&
             qa_expected_set_count("optics16") == 16u && qa_expected_set_count("render27") == 27u &&
             qa_expected_set_count("trace45") == 45u, "fixture set counts mismatch");
    (void)printf("qa html expected_table: %lu cases (77 image + 45 trace), %lu metric rows (%lu invalid), "
                 "%lu image ROI entries, %lu trace references, 5 frozen fixture sets\n",
                 (unsigned long)count, (unsigned long)metrics_total, (unsigned long)invalid_total,
                 (unsigned long)roi_total, (unsigned long)ref_total);
    return qa_ctx_finish(&ctx);
}

static int qa_mode_cli_contract(const qa_paths *paths)
{
    qa_ctx ctx;
    const char *argv[8];
    qa_proc_result res;
    char work[QA_HTML_PATH_MAX];
    char out[QA_HTML_PATH_MAX];
    char missing[QA_HTML_PATH_MAX];
    int rc;

    qa_ctx_init(&ctx, "html_qa.cli_contract");
    if (!paths->cli_present || paths->cli[0] == '\0' || !qa_path_is_file(paths->cli)) {
        (void)printf("UNRUN/SKIPPED: html_qa.cli_contract: isp_eval CLI target not present; "
                     "not executed, not passed\n");
        return QA_SKIP_RETURN_CODE;
    }
    if (snprintf(work, sizeof(work), "%s", paths->work) >= (int)sizeof(work)) {
        return 2;
    }
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(out, sizeof(out), work, "cli_contract.html") != 0 ||
        qa_path_join(missing, sizeof(missing), work, "definitely_missing_report_dir") != 0) {
        QA_CHECK(&ctx, 0, "work path too long");
        return qa_ctx_finish(&ctx);
    }
    (void)remove(out);

    argv[0] = paths->cli;
    argv[1] = "--help";
    if (qa_run_tool(&ctx, work, argv, 2u, &res) == 0) {
        QA_CHECK(&ctx, res.exit_code == 0, "--help exit expected 0 got %d", res.exit_code);
        QA_CHECK(&ctx, res.out != NULL && strstr(res.out, "report --input") != NULL,
                 "--help must mention report --input");
        qa_proc_result_free(&res);
    }
    argv[1] = "report";
    if (qa_run_tool(&ctx, work, argv, 2u, &res) == 0) {
        QA_CHECK(&ctx, res.exit_code == 2, "report without args exit expected 2 got %d", res.exit_code);
        QA_CHECK(&ctx, res.err != NULL && strstr(res.err, "missing required option") != NULL,
                 "report without args stderr missing required option");
        qa_proc_result_free(&res);
    }
    argv[0] = paths->cli;
    argv[1] = "report";
    argv[2] = "--input";
    argv[3] = missing;
    argv[4] = "--out";
    argv[5] = out;
    argv[6] = "--manifest";
    argv[7] = "x.ini";
    if (qa_run_tool(&ctx, work, argv, 8u, &res) == 0) {
        QA_CHECK(&ctx, res.exit_code == 2, "report with --manifest exit expected 2 got %d", res.exit_code);
        QA_CHECK(&ctx, res.err != NULL && strstr(res.err, "unknown option") != NULL,
                 "report --manifest stderr unknown option");
        qa_proc_result_free(&res);
    }
    argv[0] = paths->cli;
    argv[1] = "report";
    argv[2] = "--input";
    argv[3] = missing;
    argv[4] = "--out";
    argv[5] = out;
    if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
        QA_CHECK(&ctx, res.exit_code == 3, "report missing input exit expected 3 got %d", res.exit_code);
        QA_CHECK(&ctx, res.err != NULL && strstr(res.err, "isp_eval: error:") != NULL,
                 "report missing input stderr must start with isp_eval: error:");
        QA_CHECK(&ctx, !qa_path_is_file(out), "report missing input must not create HTML");
        if (!paths->runtime_present || !paths->parser_present || !paths->image_present || !paths->report_present) {
            QA_CHECK(&ctx, res.err != NULL &&
                     strstr(res.err, "HTML report generation is not available in this build") != NULL,
                     "missing parser/image build must report explicit missing dependency");
            QA_CHECK(&ctx, res.err != NULL && strstr(res.err, "no HTML was written") != NULL,
                     "missing dependency stderr must say no HTML was written");
        } else {
            QA_CHECK(&ctx, res.err == NULL ||
                     strstr(res.err, "HTML report generation is not available in this build") == NULL,
                     "runtime present but CLI reported missing HTML library");
        }
        qa_proc_result_free(&res);
    }
    (void)remove(out);
    rc = qa_ctx_finish(&ctx);
    if (rc == 0) {
        (void)printf("qa html cli_contract: runtime=%s\n",
                     paths->runtime_present && paths->parser_present && paths->image_present ? "present" : "missing");
    }
    return rc;
}

static int qa_mode_image77(const qa_paths *paths)
{
    qa_ctx ctx;
    const qa_html_case_expect *cases;
    size_t count = 0u;
    size_t i;
    size_t executed = 0u;
    char work[QA_HTML_PATH_MAX];
    char samples[QA_HTML_PATH_MAX];
    int skip;
    const char *const image_sets[] = {"legacy19", "detail15", "optics16", "render27"};

    qa_ctx_init(&ctx, "html_qa.image77");
    (void)snprintf(work, sizeof(work), "%s", paths->work);
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    skip = qa_require_runtime(&ctx, "image77", paths, work);
    if (skip != 0) {
        return skip;
    }
    for (i = 0u; i < sizeof(image_sets) / sizeof(image_sets[0]); ++i) {
        const char *set_dir = qa_html_fixture_set_dir(image_sets[i]);
        char base[QA_HTML_PATH_MAX];
        if (qa_path_join(base, sizeof(base), work, "samples") != 0 ||
            qa_path_join(samples, sizeof(samples), base, set_dir) != 0) {
            QA_CHECK(&ctx, 0, "samples path too long");
            return qa_ctx_finish(&ctx);
        }
        if (qa_run_generator(&ctx, paths, image_sets[i], work, samples) != 0) {
            return qa_ctx_finish(&ctx);
        }
    }
    cases = qa_html_cases(&count);
    for (i = 0u; i < count; ++i) {
        const qa_html_case_expect *exp = &cases[i];
        char report_dir[QA_HTML_PATH_MAX];
        char html_path[QA_HTML_PATH_MAX];
        if (exp->kind != QA_HTML_KIND_IMAGE) {
            continue;
        }
        if (qa_run_case_generate(&ctx, paths, exp, work, report_dir, sizeof(report_dir), html_path,
                                 sizeof(html_path)) == 0) {
            (void)qa_verify_html(&ctx, paths, report_dir, html_path, exp, NULL);
        }
        ++executed;
    }
    QA_CHECK(&ctx, executed == QA_HTML_IMAGE_CASE_COUNT, "executed %lu image cases, expected 77",
             (unsigned long)executed);
    (void)printf("qa html image77: generated and verified %lu/77 image reports -> offline HTML\n",
                 (unsigned long)executed);
    return qa_ctx_finish(&ctx);
}

static int qa_mode_trace45(const qa_paths *paths)
{
    qa_ctx ctx;
    const qa_html_case_expect *cases;
    size_t count = 0u;
    size_t i;
    size_t executed = 0u;
    char work[QA_HTML_PATH_MAX];
    char samples[QA_HTML_PATH_MAX];
    int skip;

    qa_ctx_init(&ctx, "html_qa.trace45");
    (void)snprintf(work, sizeof(work), "%s", paths->work);
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    skip = qa_require_runtime(&ctx, "trace45", paths, work);
    if (skip != 0) {
        return skip;
    }
    {
        char base[QA_HTML_PATH_MAX];
        if (qa_path_join(base, sizeof(base), work, "samples") != 0 ||
            qa_path_join(samples, sizeof(samples), base, "samples_trace45") != 0) {
            QA_CHECK(&ctx, 0, "samples path too long");
            return qa_ctx_finish(&ctx);
        }
    }
    if (qa_run_generator(&ctx, paths, "trace45", work, samples) != 0) {
        return qa_ctx_finish(&ctx);
    }
    cases = qa_html_cases(&count);
    for (i = 0u; i < count; ++i) {
        const qa_html_case_expect *exp = &cases[i];
        char report_dir[QA_HTML_PATH_MAX];
        char html_path[QA_HTML_PATH_MAX];
        if (exp->kind != QA_HTML_KIND_TRACE) {
            continue;
        }
        if (qa_run_case_generate(&ctx, paths, exp, work, report_dir, sizeof(report_dir), html_path,
                                 sizeof(html_path)) == 0) {
            (void)qa_verify_html(&ctx, paths, report_dir, html_path, exp, NULL);
        }
        ++executed;
    }
    QA_CHECK(&ctx, executed == QA_HTML_TRACE_CASE_COUNT, "executed %lu trace cases, expected 45",
             (unsigned long)executed);
    (void)printf("qa html trace45: generated and verified %lu/45 trace reports -> offline HTML\n",
                 (unsigned long)executed);
    return qa_ctx_finish(&ctx);
}

static int qa_prepare_case_set(qa_ctx *ctx, const qa_paths *paths, const char *work, const char *fixture_set)
{
    char samples[QA_HTML_PATH_MAX];
    char base[QA_HTML_PATH_MAX];
    const char *set_dir = qa_html_fixture_set_dir(fixture_set);
    if (qa_path_join(base, sizeof(base), work, "samples") != 0 ||
        qa_path_join(samples, sizeof(samples), base, set_dir) != 0) {
        QA_CHECK(ctx, 0, "samples path too long");
        return -1;
    }
    return qa_run_generator(ctx, paths, fixture_set, work, samples);
}

static int qa_mode_offline_move(const qa_paths *paths)
{
    static const char *const reps[] = {
        "synthetic_color_transform_sidefx",
        "synthetic_alsc_overcorr_saturated",
        "synthetic_ae_control"
    };
    qa_ctx ctx;
    char work[QA_HTML_PATH_MAX];
    int skip;
    size_t i;

    qa_ctx_init(&ctx, "html_qa.offline_move");
    (void)snprintf(work, sizeof(work), "%s", paths->work);
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    skip = qa_require_runtime(&ctx, "offline_move", paths, work);
    if (skip != 0) {
        return skip;
    }
    if (qa_prepare_case_set(&ctx, paths, work, "legacy19") != 0 ||
        qa_prepare_case_set(&ctx, paths, work, "render27") != 0 ||
        qa_prepare_case_set(&ctx, paths, work, "trace45") != 0) {
        return qa_ctx_finish(&ctx);
    }
    for (i = 0u; i < sizeof(reps) / sizeof(reps[0]); ++i) {
        const qa_html_case_expect *exp = qa_html_find_case(reps[i]);
        char report_dir[QA_HTML_PATH_MAX];
        char html1[QA_HTML_PATH_MAX];
        char html2[QA_HTML_PATH_MAX];
        char copy_dir[QA_HTML_PATH_MAX];
        char copy_html[QA_HTML_PATH_MAX];
        char moved_dir[QA_HTML_PATH_MAX];
        char moved_html[QA_HTML_PATH_MAX];
        char decoy_manifest[QA_HTML_PATH_MAX];
        char decoy_crop_dir[QA_HTML_PATH_MAX];
        char decoy_crop[QA_HTML_PATH_MAX];
        char missing_parent[QA_HTML_PATH_MAX];
        const char *argv[6];
        qa_proc_result res;
        qa_strlist files;

        QA_CHECK(&ctx, exp != NULL, "representative case %s missing from frozen table", reps[i]);
        if (exp == NULL) {
            continue;
        }
        if (qa_run_case_generate(&ctx, paths, exp, work, report_dir, sizeof(report_dir), html1,
                                 sizeof(html1)) != 0) {
            continue;
        }
        (void)qa_verify_html(&ctx, paths, report_dir, html1, exp, NULL);
        (void)snprintf(html2, sizeof(html2), "%s/html/%s_second.html", work, exp->case_id);
        (void)remove(html2);
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = report_dir;
        argv[4] = "--out";
        argv[5] = html2;
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "second report run failed for %s: %.160s", exp->case_id,
                     res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
            QA_CHECK(&ctx, qa_files_equal(html1, html2), "HTML output not deterministic for %s", exp->case_id);
        }
        (void)snprintf(copy_dir, sizeof(copy_dir), "%s/isolated/%s/report_copy", work, exp->case_id);
        if (qa_copy_tree(report_dir, copy_dir) != 0) {
            QA_CHECK(&ctx, 0, "cannot copy report dir for %s", exp->case_id);
            continue;
        }
        if (qa_path_join(decoy_manifest, sizeof(decoy_manifest), copy_dir, "manifest.ini") == 0) {
            static const char msg[] = "QA_DECOY_MANIFEST_SECRET\n";
            (void)qa_write_file(decoy_manifest, msg, sizeof(msg) - 1u);
        }
        if (qa_path_join(decoy_crop_dir, sizeof(decoy_crop_dir), copy_dir, "crops") == 0 &&
            qa_mkdir_p(decoy_crop_dir) == 0 &&
            qa_path_join(decoy_crop, sizeof(decoy_crop), decoy_crop_dir, "qa_unreferenced.ppm") == 0) {
            static const char msg[] = "QA_DECOY_UNREFERENCED_CROP_SECRET\n";
            (void)qa_write_file(decoy_crop, msg, sizeof(msg) - 1u);
        }
        (void)snprintf(copy_html, sizeof(copy_html), "%s/isolated/%s/copy.html", work, exp->case_id);
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = copy_dir;
        argv[4] = "--out";
        argv[5] = copy_html;
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "isolated report run failed for %s: %.180s", exp->case_id,
                     res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
            if (qa_path_is_file(copy_html)) {
                QA_CHECK(&ctx, qa_files_equal(html1, copy_html),
                         "isolated copy (with decoys) changed HTML for %s", exp->case_id);
                {
                    char *copy_data = NULL;
                    size_t copy_len = 0u;
                    if (qa_read_file(copy_html, &copy_data, &copy_len) == 0) {
                        QA_CHECK(&ctx, strstr(copy_data, "QA_DECOY_MANIFEST_SECRET") == NULL &&
                                 strstr(copy_data, "QA_DECOY_UNREFERENCED_CROP_SECRET") == NULL,
                                 "HTML leaked decoy manifest/unreferenced crop content for %s", exp->case_id);
                        free(copy_data);
                    }
                }
                (void)qa_verify_html(&ctx, paths, copy_dir, copy_html, exp, copy_dir);
            }
        }
        (void)snprintf(moved_dir, sizeof(moved_dir), "%s/moved single %s", work, exp->case_id);
        if (qa_mkdir_p(moved_dir) != 0 ||
            qa_path_join(moved_html, sizeof(moved_html), moved_dir, "report.html") != 0) {
            QA_CHECK(&ctx, 0, "cannot create moved directory for %s", exp->case_id);
            continue;
        }
        (void)remove(moved_html);
        if (rename(html1, moved_html) != 0) {
            if (qa_copy_file(html1, moved_html) != 0) {
                QA_CHECK(&ctx, 0, "cannot move HTML for %s", exp->case_id);
                continue;
            }
            (void)remove(html1);
        }
        QA_CHECK(&ctx, !qa_path_is_file(html1) && qa_path_is_file(moved_html),
                 "moved HTML missing/not moved for %s", exp->case_id);
        QA_CHECK(&ctx, qa_files_equal(moved_html, html2), "moved HTML bytes changed for %s", exp->case_id);
        if (qa_list_dir(moved_dir, &files, 0, 1) == 0) {
            QA_CHECK(&ctx, files.count == 1u, "moved dir must contain single HTML file for %s (got %lu)",
                     exp->case_id, (unsigned long)files.count);
            qa_strlist_free(&files);
        }
        (void)qa_verify_html(&ctx, paths, report_dir, moved_html, exp, copy_dir);
        (void)snprintf(missing_parent, sizeof(missing_parent), "%s/no_such_parent", work);
        QA_CHECK(&ctx, !qa_path_is_dir(missing_parent), "unexpected parent dir in offline move test");
    }
    return qa_ctx_finish(&ctx);
}

static int qa_mode_missing_image(const qa_paths *paths)
{
    qa_ctx ctx;
    char work[QA_HTML_PATH_MAX];
    int skip;
    const qa_html_case_expect *exp = qa_html_find_case("synthetic_color_transform");
    char report_dir[QA_HTML_PATH_MAX];
    char base_html[QA_HTML_PATH_MAX];
    char miss_dir[QA_HTML_PATH_MAX];
    char miss_html[QA_HTML_PATH_MAX];
    char nodir[QA_HTML_PATH_MAX];
    char nodir_html[QA_HTML_PATH_MAX];
    char path[QA_HTML_PATH_MAX];
    char *html = NULL;
    size_t html_len = 0u;
    qa_report rep;
    char err[256];

    qa_ctx_init(&ctx, "html_qa.negative_missing_image");
    (void)snprintf(work, sizeof(work), "%s", paths->work);
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    skip = qa_require_runtime(&ctx, "negative_missing_image", paths, work);
    if (skip != 0) {
        return skip;
    }
    if (qa_prepare_case_set(&ctx, paths, work, "render27") != 0) {
        return qa_ctx_finish(&ctx);
    }
    QA_CHECK(&ctx, exp != NULL, "fixture case synthetic_color_transform missing");
    if (exp == NULL) {
        return qa_ctx_finish(&ctx);
    }
    if (qa_run_case_generate(&ctx, paths, exp, work, report_dir, sizeof(report_dir), base_html,
                             sizeof(base_html)) != 0) {
        return qa_ctx_finish(&ctx);
    }

    (void)snprintf(miss_dir, sizeof(miss_dir), "%s/missing_crop_report", work);
    if (qa_copy_tree(report_dir, miss_dir) != 0) {
        QA_CHECK(&ctx, 0, "cannot copy report for missing image test");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(path, sizeof(path), miss_dir, "crops/color_bars_ab.ppm") == 0) {
        QA_CHECK(&ctx, remove(path) == 0, "failed to delete color_bars_ab.ppm fixture");
    }
    if (qa_path_join(path, sizeof(path), miss_dir, "crops/range_guard_diff.ppm") == 0) {
        QA_CHECK(&ctx, qa_write_file(path, "P6\nnot-a-ppm\n", 13u) == 0, "failed to corrupt range_guard_diff.ppm");
    }
    (void)snprintf(miss_html, sizeof(miss_html), "%s/html/missing_crop_report.html", work);
    {
        const char *argv[6];
        qa_proc_result res;
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = miss_dir;
        argv[4] = "--out";
        argv[5] = miss_html;
        (void)remove(miss_html);
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "missing crop should still produce HTML (exit=%d stderr=%.160s)",
                     res.exit_code, res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
        }
    }
    if (qa_path_is_file(miss_html)) {
        QA_CHECK(&ctx, qa_report_load(miss_dir, &rep, err, sizeof(err)) == 0,
                 "independent parse of missing-crop report failed: %s", err);
        QA_CHECK(&ctx, rep.crop_count == 2u, "missing-crop report expected 2 ROI, got %lu",
                 (unsigned long)rep.crop_count);
        QA_CHECK(&ctx, rep.crops[0].available[2] == 0 && rep.crops[1].available[3] == 0,
                 "independent PPM parser did not detect missing/corrupt crops");
        {
            char storage[16][QA_HTML_PATH_MAX];
            const char *fpaths[4];
            const char *forbidden[16];
            size_t fcount;
            fpaths[0] = work;
            fpaths[1] = paths->source_root;
            fpaths[2] = miss_dir;
            fpaths[3] = miss_html;
            fcount = qa_build_forbidden(storage, fpaths, 4u, base_html, NULL, forbidden);
            if (qa_read_file(miss_html, &html, &html_len) == 0) {
                (void)qa_html_check_report(&ctx, html, html_len, &rep, NULL, forbidden, fcount);
                QA_CHECK(&ctx, qa_count_substr(html, "该图不可用：") == 2u,
                         "missing/corrupt crops should render exactly 2 honest placeholders");
                QA_CHECK(&ctx, qa_count_substr(html, "<img ") == 6u,
                         "missing/corrupt crops should embed exactly 6 images");
                free(html);
                html = NULL;
            }
        }
    }

    (void)snprintf(nodir, sizeof(nodir), "%s/no_crops_report", work);
    if (qa_copy_tree(report_dir, nodir) != 0) {
        QA_CHECK(&ctx, 0, "cannot copy report for missing crops dir test");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(path, sizeof(path), nodir, "crops") == 0) {
        QA_CHECK(&ctx, qa_remove_tree(path) == 0, "cannot delete crops dir fixture");
    }
    (void)snprintf(nodir_html, sizeof(nodir_html), "%s/html/no_crops_report.html", work);
    {
        const char *argv[6];
        qa_proc_result res;
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = nodir;
        argv[4] = "--out";
        argv[5] = nodir_html;
        (void)remove(nodir_html);
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "missing crops dir should still produce HTML (exit=%d)",
                     res.exit_code);
            qa_proc_result_free(&res);
        }
    }
    if (qa_path_is_file(nodir_html)) {
        if (qa_read_file(nodir_html, &html, &html_len) == 0) {
            QA_CHECK(&ctx, qa_count_substr(html, "<img ") == 0u, "missing crops dir must not fabricate img");
            QA_CHECK(&ctx, qa_count_substr(html, "该图不可用：") == 8u,
                     "missing crops dir must render 8 honest placeholders");
            {
                char storage[16][QA_HTML_PATH_MAX];
                const char *fpaths[4];
                const char *forbidden[16];
                size_t fcount;
                fpaths[0] = work;
                fpaths[1] = paths->source_root;
                fpaths[2] = nodir;
                fpaths[3] = nodir_html;
                fcount = qa_build_forbidden(storage, fpaths, 4u, base_html, NULL, forbidden);
                qa_html_check_document(&ctx, html, html_len, forbidden, fcount);
                QA_CHECK(&ctx, qa_report_load(nodir, &rep, err, sizeof(err)) == 0,
                         "independent parse of no-crops report failed: %s", err);
                (void)qa_html_check_report(&ctx, html, html_len, &rep, NULL, forbidden, fcount);
                free(html);
            }
        }
    }
    return qa_ctx_finish(&ctx);
}

static int qa_mode_inconsistency(const qa_paths *paths)
{
    qa_ctx ctx;
    char work[QA_HTML_PATH_MAX];
    int skip;
    const qa_html_case_expect *exp = qa_html_find_case("synthetic_color_transform");
    char base_dir[QA_HTML_PATH_MAX];
    char base_html[QA_HTML_PATH_MAX];
    struct mutate_case {
        const char *name;
        int kind;
    };
    static const struct mutate_case mutations[] = {
        {"missing_summary", 1},
        {"missing_metrics", 2},
        {"csv_role_mismatch", 3},
        {"csv_row_count_mismatch", 4},
        {"csv_bad_header", 5},
        {"summary_duplicate_key", 6},
        {"crop_path_traversal", 7},
        {"ambiguous_kind", 8},
        {"oversize_summary", 9},
        {"oversize_metrics_csv", 10}
    };
    size_t i;

    qa_ctx_init(&ctx, "html_qa.negative_inconsistency");
    (void)snprintf(work, sizeof(work), "%s", paths->work);
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    skip = qa_require_runtime(&ctx, "negative_inconsistency", paths, work);
    if (skip != 0) {
        return skip;
    }
    if (qa_prepare_case_set(&ctx, paths, work, "render27") != 0) {
        return qa_ctx_finish(&ctx);
    }
    QA_CHECK(&ctx, exp != NULL, "fixture case synthetic_color_transform missing");
    if (exp == NULL) {
        return qa_ctx_finish(&ctx);
    }
    if (qa_run_case_generate(&ctx, paths, exp, work, base_dir, sizeof(base_dir), base_html,
                             sizeof(base_html)) != 0) {
        return qa_ctx_finish(&ctx);
    }

    {
        char sentinel[QA_HTML_PATH_MAX];
        static const char k_sentinel[] = "QA_SENTINEL_DO_NOT_OVERWRITE\n";
        const char *argv[6];
        qa_proc_result res;
        char *data = NULL;
        size_t size = 0u;
        (void)snprintf(sentinel, sizeof(sentinel), "%s/existing_output.html", work);
        QA_CHECK(&ctx, qa_write_file(sentinel, k_sentinel, sizeof(k_sentinel) - 1u) == 0,
                 "cannot write sentinel output file");
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = base_dir;
        argv[4] = "--out";
        argv[5] = sentinel;
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 3, "existing output file must be refused (exit=%d got)",
                     res.exit_code);
            QA_CHECK(&ctx, res.err != NULL && strstr(res.err, "isp_eval: error:") != NULL,
                     "existing output refusal stderr missing isp_eval: error:");
            QA_CHECK(&ctx, res.err == NULL ||
                     strstr(res.err, "HTML report generation is not available in this build") == NULL,
                     "existing output refusal reported missing build library");
            qa_proc_result_free(&res);
        }
        QA_CHECK(&ctx, qa_read_file(sentinel, &data, &size) == 0 && size == sizeof(k_sentinel) - 1u &&
                 memcmp(data, k_sentinel, size) == 0, "existing output file was modified");
        free(data);
    }
    {
        char copy[QA_HTML_PATH_MAX];
        char summary_path[QA_HTML_PATH_MAX];
        char *before = NULL;
        char *after = NULL;
        size_t before_len = 0u;
        size_t after_len = 0u;
        const char *argv[6];
        qa_proc_result res;
        (void)snprintf(copy, sizeof(copy), "%s/out_equals_summary", work);
        if (qa_copy_tree(base_dir, copy) == 0 &&
            qa_path_join(summary_path, sizeof(summary_path), copy, "summary.txt") == 0) {
            QA_CHECK(&ctx, qa_read_file(summary_path, &before, &before_len) == 0, "cannot read summary copy");
            argv[0] = paths->cli;
            argv[1] = "report";
            argv[2] = "--input";
            argv[3] = copy;
            argv[4] = "--out";
            argv[5] = summary_path;
            if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
                QA_CHECK(&ctx, res.exit_code == 3, "--out summary.txt must fail with exit 3");
                qa_proc_result_free(&res);
            }
            QA_CHECK(&ctx, qa_read_file(summary_path, &after, &after_len) == 0 && before_len == after_len &&
                     (before_len == 0u || memcmp(before, after, before_len) == 0),
                     "input summary.txt modified by --out summary.txt");
            free(before);
            free(after);
        } else {
            QA_CHECK(&ctx, 0, "cannot prepare out_equals_summary copy");
        }
    }
    {
        char dirpath[QA_HTML_PATH_MAX];
        const char *argv[6];
        qa_proc_result res;
        (void)snprintf(dirpath, sizeof(dirpath), "%s/existing_dir_out", work);
        QA_CHECK(&ctx, qa_mkdir_p(dirpath) == 0, "cannot create existing dir out fixture");
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = base_dir;
        argv[4] = "--out";
        argv[5] = dirpath;
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 3, "existing directory output must fail with exit 3");
            qa_proc_result_free(&res);
        }
        QA_CHECK(&ctx, qa_path_is_dir(dirpath), "existing output directory was altered");
    }
    {
        char outpath[QA_HTML_PATH_MAX];
        char parent[QA_HTML_PATH_MAX];
        const char *argv[6];
        qa_proc_result res;
        (void)snprintf(parent, sizeof(parent), "%s/no_such_parent_dir", work);
        (void)snprintf(outpath, sizeof(outpath), "%s/no_such_parent_dir/out.html", work);
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = base_dir;
        argv[4] = "--out";
        argv[5] = outpath;
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 3, "missing output parent must fail with exit 3");
            qa_proc_result_free(&res);
        }
        QA_CHECK(&ctx, !qa_path_is_dir(parent) && !qa_path_is_file(outpath),
                 "missing output parent must not be created");
    }

    for (i = 0u; i < sizeof(mutations) / sizeof(mutations[0]); ++i) {
        char dir[QA_HTML_PATH_MAX];
        char out[QA_HTML_PATH_MAX];
        char path[QA_HTML_PATH_MAX];
        const char *argv[6];
        qa_proc_result res;
        int ok = 1;

        (void)snprintf(dir, sizeof(dir), "%s/mut_%s", work, mutations[i].name);
        (void)snprintf(out, sizeof(out), "%s/mut_%s.html", work, mutations[i].name);
        if (qa_copy_tree(base_dir, dir) != 0) {
            QA_CHECK(&ctx, 0, "cannot copy base report for mutation %s", mutations[i].name);
            continue;
        }
        (void)remove(out);
        switch (mutations[i].kind) {
        case 1:
            if (qa_path_join(path, sizeof(path), dir, "summary.txt") == 0) {
                ok = (remove(path) == 0);
            }
            break;
        case 2:
            if (qa_path_join(path, sizeof(path), dir, "metrics.csv") == 0) {
                ok = (remove(path) == 0);
            }
            break;
        case 3: {
            char *data = NULL;
            char *hit;
            qa_buf nb;
            size_t size = 0u;
            if (qa_path_join(path, sizeof(path), dir, "metrics.csv") == 0 &&
                qa_read_file(path, &data, &size) == 0 && (hit = strstr(data, ",target,")) != NULL) {
                qa_buf_init(&nb);
                (void)qa_buf_append(&nb, data, (size_t)(hit - data));
                (void)qa_buf_append_cstr(&nb, ",side_effect,");
                (void)qa_buf_append_cstr(&nb, hit + 8u);
                ok = qa_write_file(path, nb.data, nb.len) == 0;
                qa_buf_free(&nb);
            } else {
                ok = 0;
            }
            free(data);
            break;
        }
        case 4: {
            char *data = NULL;
            size_t size = 0u;
            if (qa_path_join(path, sizeof(path), dir, "metrics.csv") == 0 &&
                qa_read_file(path, &data, &size) == 0) {
                size_t pos = size;
                size_t prev = 0u;
                while (pos > 0u && (data[pos - 1u] == '\n' || data[pos - 1u] == '\r')) {
                    --pos;
                }
                while (pos > 0u && data[pos - 1u] != '\n') {
                    --pos;
                }
                if (pos > 0u) {
                    prev = pos;
                }
                ok = pos > 0u && qa_write_file(path, data, prev) == 0;
            } else {
                ok = 0;
            }
            free(data);
            break;
        }
        case 5: {
            char *data = NULL;
            size_t size = 0u;
            if (qa_path_join(path, sizeof(path), dir, "metrics.csv") == 0 &&
                qa_read_file(path, &data, &size) == 0) {
                char *hit = strstr(data, "metric_id");
                if (hit != NULL) {
                    qa_buf nb;
                    qa_buf_init(&nb);
                    (void)qa_buf_append(&nb, data, (size_t)(hit - data));
                    (void)qa_buf_append_cstr(&nb, "metricid");
                    (void)qa_buf_append_cstr(&nb, hit + 9u);
                    ok = qa_write_file(path, nb.data, nb.len) == 0;
                    qa_buf_free(&nb);
                } else {
                    ok = 0;
                }
            } else {
                ok = 0;
            }
            free(data);
            break;
        }
        case 6: {
            char *data = NULL;
            size_t size = 0u;
            if (qa_path_join(path, sizeof(path), dir, "summary.txt") == 0 &&
                qa_read_file(path, &data, &size) == 0) {
                char *nl = strchr(data, '\n');
                if (nl != NULL) {
                    qa_buf nb;
                    qa_buf_init(&nb);
                    (void)qa_buf_append(&nb, data, (size_t)(nl - data + 1));
                    (void)qa_buf_append_cstr(&nb, "verdict: improved\n");
                    (void)qa_buf_append_cstr(&nb, nl + 1);
                    ok = qa_write_file(path, nb.data, nb.len) == 0;
                    qa_buf_free(&nb);
                } else {
                    ok = 0;
                }
            } else {
                ok = 0;
            }
            free(data);
            break;
        }
        case 7: {
            char *data = NULL;
            size_t size = 0u;
            if (qa_path_join(path, sizeof(path), dir, "summary.txt") == 0 &&
                qa_read_file(path, &data, &size) == 0) {
                char *hit = strstr(data, "crops/color_bars_off.ppm");
                if (hit != NULL) {
                    qa_buf nb;
                    qa_buf_init(&nb);
                    (void)qa_buf_append(&nb, data, (size_t)(hit - data));
                    (void)qa_buf_append_cstr(&nb, "crops/../summary.txt");
                    (void)qa_buf_append_cstr(&nb, hit + strlen("crops/color_bars_off.ppm"));
                    ok = qa_write_file(path, nb.data, nb.len) == 0;
                    qa_buf_free(&nb);
                } else {
                    ok = 0;
                }
            } else {
                ok = 0;
            }
            free(data);
            break;
        }
        case 8: {
            qa_buf nb;
            char *data = NULL;
            size_t size = 0u;
            qa_buf_init(&nb);
            if (qa_path_join(path, sizeof(path), dir, "summary.txt") == 0 &&
                qa_read_file(path, &data, &size) == 0) {
                (void)qa_buf_append(&nb, data, size);
                (void)qa_buf_append_cstr(&nb, "log_format: valid\n");
                ok = qa_write_file(path, nb.data, nb.len) == 0;
            } else {
                ok = 0;
            }
            qa_buf_free(&nb);
            free(data);
            break;
        }
        case 9: {
            qa_buf nb;
            char *data = NULL;
            size_t size = 0u;
            qa_buf_init(&nb);
            if (qa_path_join(path, sizeof(path), dir, "summary.txt") == 0 &&
                qa_read_file(path, &data, &size) == 0) {
                (void)qa_buf_append(&nb, data, size);
                while (nb.len < 270000u) {
                    (void)qa_buf_append(&nb, "A", 1u);
                }
                ok = qa_write_file(path, nb.data, nb.len) == 0;
            } else {
                ok = 0;
            }
            qa_buf_free(&nb);
            free(data);
            break;
        }
        case 10: {
            qa_buf nb;
            char *data = NULL;
            size_t size = 0u;
            qa_buf_init(&nb);
            if (qa_path_join(path, sizeof(path), dir, "metrics.csv") == 0 &&
                qa_read_file(path, &data, &size) == 0) {
                (void)qa_buf_append(&nb, data, size);
                while (nb.len < 1100000u) {
                    (void)qa_buf_append(&nb, "A", 1u);
                }
                ok = qa_write_file(path, nb.data, nb.len) == 0;
            } else {
                ok = 0;
            }
            qa_buf_free(&nb);
            free(data);
            break;
        }
        default:
            ok = 0;
            break;
        }
        QA_CHECK(&ctx, ok, "failed to construct mutation %s", mutations[i].name);
        if (!ok) {
            continue;
        }
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = dir;
        argv[4] = "--out";
        argv[5] = out;
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 3, "mutation %s exit expected 3 got %d (stderr=%.140s)",
                     mutations[i].name, res.exit_code, res.err != NULL ? res.err : "");
            QA_CHECK(&ctx, res.err != NULL && strstr(res.err, "isp_eval: error:") != NULL,
                     "mutation %s stderr missing isp_eval: error:", mutations[i].name);
            QA_CHECK(&ctx, res.err == NULL ||
                     strstr(res.err, "HTML report generation is not available in this build") == NULL,
                     "mutation %s hit missing build library instead of input error", mutations[i].name);
            qa_proc_result_free(&res);
        }
        QA_CHECK(&ctx, !qa_path_is_file(out), "mutation %s wrote HTML on failure", mutations[i].name);
    }
    return qa_ctx_finish(&ctx);
}

/* ------------------------------------------------------------------------- */
/* File mutation helpers for negative fixtures                               */
/* ------------------------------------------------------------------------- */

static int qa_file_replace_line(const char *path, const char *prefix, const char *new_line, int *replaced)
{
    char *data = NULL;
    size_t size = 0u;
    qa_buf out;
    size_t pos = 0u;
    size_t plen = strlen(prefix);
    int done = 0;
    int rc;

    *replaced = 0;
    if (qa_read_file(path, &data, &size) != 0) {
        return -1;
    }
    qa_buf_init(&out);
    while (pos < size) {
        size_t line_end = pos;
        while (line_end < size && data[line_end] != '\n') {
            ++line_end;
        }
        if (line_end < size) {
            ++line_end;
        }
        if (!done && line_end - pos >= plen && memcmp(data + pos, prefix, plen) == 0) {
            (void)qa_buf_append_cstr(&out, new_line);
            if (new_line[0] != '\0' && new_line[strlen(new_line) - 1u] != '\n') {
                (void)qa_buf_append_cstr(&out, "\n");
            }
            done = 1;
        } else {
            (void)qa_buf_append(&out, data + pos, line_end - pos);
        }
        pos = line_end;
    }
    rc = qa_write_file(path, out.data != NULL ? out.data : "", out.len);
    qa_buf_free(&out);
    free(data);
    if (rc == 0) {
        *replaced = done;
    }
    return rc;
}

static int qa_file_replace_once(const char *path, const char *needle, const char *repl)
{
    char *data = NULL;
    size_t size = 0u;
    char *hit;
    qa_buf out;
    int rc;

    if (qa_read_file(path, &data, &size) != 0) {
        return -1;
    }
    hit = strstr(data, needle);
    if (hit == NULL) {
        free(data);
        return -1;
    }
    qa_buf_init(&out);
    (void)qa_buf_append(&out, data, (size_t)(hit - data));
    (void)qa_buf_append_cstr(&out, repl);
    (void)qa_buf_append_cstr(&out, hit + strlen(needle));
    rc = qa_write_file(path, out.data != NULL ? out.data : "", out.len);
    qa_buf_free(&out);
    free(data);
    return rc;
}

static int qa_file_replace_once_bytes(const char *path, const char *needle, const char *repl, size_t repl_len)
{
    char *data = NULL;
    size_t size = 0u;
    char *hit;
    qa_buf out;
    int rc;

    if (qa_read_file(path, &data, &size) != 0) {
        return -1;
    }
    hit = strstr(data, needle);
    if (hit == NULL) {
        free(data);
        return -1;
    }
    qa_buf_init(&out);
    (void)qa_buf_append(&out, data, (size_t)(hit - data));
    (void)qa_buf_append(&out, repl, repl_len);
    (void)qa_buf_append_cstr(&out, hit + strlen(needle));
    rc = qa_write_file(path, out.data != NULL ? out.data : "", out.len);
    qa_buf_free(&out);
    free(data);
    return rc;
}

static int qa_file_remove_lines_prefix(const char *path, const char *prefix, int *removed)
{
    char *data = NULL;
    size_t size = 0u;
    qa_buf out;
    size_t pos = 0u;
    size_t plen = strlen(prefix);
    int count = 0;
    int rc;

    *removed = 0;
    if (qa_read_file(path, &data, &size) != 0) {
        return -1;
    }
    qa_buf_init(&out);
    while (pos < size) {
        size_t line_end = pos;
        while (line_end < size && data[line_end] != '\n') {
            ++line_end;
        }
        if (line_end < size) {
            ++line_end;
        }
        if (line_end - pos >= plen && memcmp(data + pos, prefix, plen) == 0) {
            ++count;
        } else {
            (void)qa_buf_append(&out, data + pos, line_end - pos);
        }
        pos = line_end;
    }
    rc = qa_write_file(path, out.data != NULL ? out.data : "", out.len);
    qa_buf_free(&out);
    free(data);
    if (rc == 0) {
        *removed = count;
    }
    return rc;
}

static int qa_file_append_text(const char *path, const char *text)
{
    char *data = NULL;
    size_t size = 0u;
    qa_buf out;
    int rc;

    if (qa_read_file(path, &data, &size) != 0) {
        return -1;
    }
    qa_buf_init(&out);
    (void)qa_buf_append(&out, data, size);
    (void)qa_buf_append_cstr(&out, text);
    rc = qa_write_file(path, out.data != NULL ? out.data : "", out.len);
    qa_buf_free(&out);
    free(data);
    return rc;
}

static int qa_mode_crop_error(const qa_paths *paths)
{
    qa_ctx ctx;
    char work[QA_HTML_PATH_MAX];
    int skip;
    const qa_html_case_expect *exp = qa_html_find_case("synthetic_color_transform");
    char base_dir[QA_HTML_PATH_MAX];
    char base_html[QA_HTML_PATH_MAX];
    char per_dir[QA_HTML_PATH_MAX];
    char per_html[QA_HTML_PATH_MAX];
    char glob_dir[QA_HTML_PATH_MAX];
    char glob_html[QA_HTML_PATH_MAX];
    char path[QA_HTML_PATH_MAX];
    qa_report rep;
    char err[256];

    qa_ctx_init(&ctx, "html_qa.negative_crop_error");
    (void)snprintf(work, sizeof(work), "%s", paths->work);
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    skip = qa_require_runtime(&ctx, "negative_crop_error", paths, work);
    if (skip != 0) {
        return skip;
    }
    if (qa_prepare_case_set(&ctx, paths, work, "render27") != 0) {
        return qa_ctx_finish(&ctx);
    }
    QA_CHECK(&ctx, exp != NULL, "fixture case synthetic_color_transform missing");
    if (exp == NULL) {
        return qa_ctx_finish(&ctx);
    }
    if (qa_run_case_generate(&ctx, paths, exp, work, base_dir, sizeof(base_dir), base_html,
                             sizeof(base_html)) != 0) {
        return qa_ctx_finish(&ctx);
    }

    (void)snprintf(per_dir, sizeof(per_dir), "%s/per_roi_crop_error", work);
    if (qa_copy_tree(base_dir, per_dir) != 0) {
        QA_CHECK(&ctx, 0, "cannot copy report for per-ROI crop_error");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(path, sizeof(path), per_dir, "summary.txt") == 0) {
        int removed = 0;
        QA_CHECK(&ctx, qa_file_remove_lines_prefix(path, "crop: range_guard ", &removed) == 0 && removed == 1,
                 "cannot remove range_guard crop line");
        QA_CHECK(&ctx, qa_file_append_text(path, "crop_error: range_guard: qa_missing_crop_reason\n") == 0,
                 "cannot append per-ROI crop_error line");
    }
    {
        char p2[QA_HTML_PATH_MAX];
        int k;
        if (qa_path_join(p2, sizeof(p2), per_dir, "crops") == 0) {
            static const char *const names[4] = {"range_guard_off.ppm", "range_guard_on.ppm",
                                                 "range_guard_ab.ppm", "range_guard_diff.ppm"};
            for (k = 0; k < 4; ++k) {
                char fp[QA_HTML_PATH_MAX];
                if (qa_path_join(fp, sizeof(fp), p2, names[k]) == 0) {
                    (void)remove(fp);
                }
            }
        }
    }
    (void)snprintf(per_html, sizeof(per_html), "%s/html/per_roi_crop_error.html", work);
    {
        const char *argv[6];
        qa_proc_result res;
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = per_dir;
        argv[4] = "--out";
        argv[5] = per_html;
        (void)remove(per_html);
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "crop_error must not block HTML (per-ROI exit=%d stderr=%.160s)",
                     res.exit_code, res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
        }
    }
    if (qa_path_is_file(per_html)) {
        QA_CHECK(&ctx, qa_report_load(per_dir, &rep, err, sizeof(err)) == 0, "parse per-ROI crop_error failed: %s",
                 err);
        QA_CHECK(&ctx, rep.crop_count == 1u && rep.crop_error_count == 1u,
                 "per-ROI crop_error report model expected 1 crop + 1 error, got %lu/%lu",
                 (unsigned long)rep.crop_count, (unsigned long)rep.crop_error_count);
        (void)qa_verify_html(&ctx, paths, per_dir, per_html, NULL, base_html);
        {
            char *html = NULL;
            size_t len = 0u;
            if (qa_read_file(per_html, &html, &len) == 0) {
                QA_CHECK(&ctx, qa_count_substr(html, "<img ") == 4u, "per-ROI crop_error should show 4 images");
                QA_CHECK(&ctx, strstr(html, "qa_missing_crop_reason") != NULL,
                         "per-ROI crop_error reason missing from HTML");
                QA_CHECK(&ctx, strstr(html, "局部图错误（crop_error）") != NULL,
                         "crop_error heading missing from HTML");
                free(html);
            }
        }
    }

    (void)snprintf(glob_dir, sizeof(glob_dir), "%s/global_crop_error", work);
    if (qa_copy_tree(base_dir, glob_dir) != 0) {
        QA_CHECK(&ctx, 0, "cannot copy report for global crop_error");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(path, sizeof(path), glob_dir, "summary.txt") == 0) {
        int removed = 0;
        QA_CHECK(&ctx, qa_file_remove_lines_prefix(path, "crop: ", &removed) == 0 && removed == 2,
                 "cannot remove crop lines for global crop_error");
        QA_CHECK(&ctx, qa_file_append_text(path, "crop_error: qa_global_crop_failure\n") == 0,
                 "cannot append global crop_error line");
    }
    if (qa_path_join(path, sizeof(path), glob_dir, "crops") == 0) {
        QA_CHECK(&ctx, qa_remove_tree(path) == 0, "cannot remove crops dir for global crop_error");
    }
    (void)snprintf(glob_html, sizeof(glob_html), "%s/html/global_crop_error.html", work);
    {
        const char *argv[6];
        qa_proc_result res;
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = glob_dir;
        argv[4] = "--out";
        argv[5] = glob_html;
        (void)remove(glob_html);
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "global crop_error must not block HTML (exit=%d stderr=%.160s)",
                     res.exit_code, res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
        }
    }
    if (qa_path_is_file(glob_html)) {
        QA_CHECK(&ctx, qa_report_load(glob_dir, &rep, err, sizeof(err)) == 0, "parse global crop_error failed: %s",
                 err);
        QA_CHECK(&ctx, rep.crop_count == 0u && rep.crop_error_count == 1u,
                 "global crop_error report model expected 0 crops + 1 error, got %lu/%lu",
                 (unsigned long)rep.crop_count, (unsigned long)rep.crop_error_count);
        (void)qa_verify_html(&ctx, paths, glob_dir, glob_html, NULL, base_html);
        {
            char *html = NULL;
            size_t len = 0u;
            if (qa_read_file(glob_html, &html, &len) == 0) {
                QA_CHECK(&ctx, qa_count_substr(html, "<img ") == 0u,
                         "global crop_error must not embed fabricated images");
                QA_CHECK(&ctx, strstr(html, "qa_global_crop_failure") != NULL,
                         "global crop_error reason missing from HTML");
                free(html);
            }
        }
    }
    return qa_ctx_finish(&ctx);
}

static int qa_mode_chinese_escape(const qa_paths *paths)
{
    qa_ctx ctx;
    char work[QA_HTML_PATH_MAX];
    int skip;
    const qa_html_case_expect *img_exp = qa_html_find_case("synthetic_color_transform");
    const qa_html_case_expect *tr_exp = qa_html_find_case("synthetic_ae_control");
    char base_img[QA_HTML_PATH_MAX];
    char base_img_html[QA_HTML_PATH_MAX];
    char base_tr[QA_HTML_PATH_MAX];
    char base_tr_html[QA_HTML_PATH_MAX];
    char img_dir[QA_HTML_PATH_MAX];
    char img_html[QA_HTML_PATH_MAX];
    char tr_dir[QA_HTML_PATH_MAX];
    char tr_html[QA_HTML_PATH_MAX];
    char utf8_dir[QA_HTML_PATH_MAX];
    char utf8_html[QA_HTML_PATH_MAX];
    char path[QA_HTML_PATH_MAX];

    qa_ctx_init(&ctx, "html_qa.negative_chinese");
    (void)snprintf(work, sizeof(work), "%s", paths->work);
    if (qa_prepare_work(&ctx, paths) != 0) {
        return qa_ctx_finish(&ctx);
    }
    skip = qa_require_runtime(&ctx, "negative_chinese", paths, work);
    if (skip != 0) {
        return skip;
    }
    if (qa_prepare_case_set(&ctx, paths, work, "render27") != 0 ||
        qa_prepare_case_set(&ctx, paths, work, "trace45") != 0) {
        return qa_ctx_finish(&ctx);
    }
    QA_CHECK(&ctx, img_exp != NULL && tr_exp != NULL, "Chinese fixture base cases missing");
    if (img_exp == NULL || tr_exp == NULL) {
        return qa_ctx_finish(&ctx);
    }
    if (qa_run_case_generate(&ctx, paths, img_exp, work, base_img, sizeof(base_img), base_img_html,
                             sizeof(base_img_html)) != 0 ||
        qa_run_case_generate(&ctx, paths, tr_exp, work, base_tr, sizeof(base_tr), base_tr_html,
                             sizeof(base_tr_html)) != 0) {
        return qa_ctx_finish(&ctx);
    }

    /* Image fixture with Chinese + HTML/CSV special characters. */
    (void)snprintf(img_dir, sizeof(img_dir), "%s/chinese_image", work);
    if (qa_copy_tree(base_img, img_dir) != 0) {
        QA_CHECK(&ctx, 0, "cannot copy image report for Chinese fixture");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(path, sizeof(path), img_dir, "summary.txt") == 0) {
        int r = 0;
        QA_CHECK(&ctx, qa_file_replace_line(path, "scene: ",
                                            "scene: 中文场景</style><script>alert(1)</script>", &r) == 0 && r == 1,
                 "replace scene header Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(path, "data_note: ",
                                            "data_note: 中文说明：合成自检 & <b>非真机</b> \"引号\" '单引号'", &r) == 0 &&
                 r == 1, "replace data_note Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(
                            path, "side_effect_note: ",
                            "side_effect_note: 说明：中文 & <img src=x onerror=alert(3)> \"x\" 'y'", &r) == 0 &&
                 r == 1, "replace side_effect_note Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(
                            path, "metric: primary_rgb_max_error ",
                            "metric: primary_rgb_max_error | 中文标签, 带\"引号\" & <标签> | role=side_effect | "
                            "direction=lower_is_better | unit=code8 | a=n/a | b=n/a | delta=n/a | valid=false | "
                            "reason=中文原因 & </style><script>alert(2)</script> \"引号\"", &r) == 0 &&
                 r == 1, "replace invalid metric summary Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(
                            path, "metric: primary_channel_bias_max ",
                            "metric: primary_channel_bias_max | 中文标签 & <unit> | role=side_effect | "
                            "direction=lower_is_better | unit=单位\"中&<x> | a=26.875 | b=0 | delta=-26.875 | "
                            "valid=true | reason=-", &r) == 0 && r == 1,
                 "replace unit metric summary Chinese fixture");
    }
    if (qa_path_join(path, sizeof(path), img_dir, "metrics.csv") == 0) {
        int r = 0;
        QA_CHECK(&ctx, qa_file_replace_line(
                            path, "color_transform,primary_rgb_max_error,",
                            "color_transform,primary_rgb_max_error,\"中文标签, 带\"\"引号\"\" & <标签>\",side_effect,"
                            "lower_is_better,code8,,,,false,\"中文原因 & </style><script>alert(2)</script> "
                            "\"\"引号\"\"\"", &r) == 0 && r == 1, "replace invalid metric CSV Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(
                            path, "color_transform,primary_channel_bias_max,",
                            "color_transform,primary_channel_bias_max,\"中文标签 & <unit>\",side_effect,"
                            "lower_is_better,\"单位\"\"中&<x>\",26.875,0,-26.875,true,", &r) == 0 && r == 1,
                 "replace unit metric CSV Chinese fixture");
    }
    (void)snprintf(img_html, sizeof(img_html), "%s/html/chinese_image.html", work);
    {
        const char *argv[6];
        qa_proc_result res;
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = img_dir;
        argv[4] = "--out";
        argv[5] = img_html;
        (void)remove(img_html);
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "Chinese image report CLI failed exit=%d stderr=%.180s",
                     res.exit_code, res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
        }
    }
    if (qa_path_is_file(img_html)) {
        char *html = NULL;
        size_t len = 0u;
        (void)qa_verify_html(&ctx, paths, img_dir, img_html, NULL, base_img_html);
        if (qa_read_file(img_html, &html, &len) == 0) {
            QA_CHECK(&ctx, strstr(html, "&lt;script&gt;") != NULL, "escaped script payload missing");
            QA_CHECK(&ctx, strstr(html, "&lt;/style&gt;") != NULL, "escaped style payload missing");
            QA_CHECK(&ctx, strstr(html, "中文标签") != NULL, "Chinese label lost");
            QA_CHECK(&ctx, strstr(html, "<script>") == NULL && strstr(html, "<img src=x") == NULL,
                     "raw XSS payload leaked into HTML");
            free(html);
        }
    }

    /* Trace fixture with Chinese + special characters. */
    (void)snprintf(tr_dir, sizeof(tr_dir), "%s/chinese_trace", work);
    if (qa_copy_tree(base_tr, tr_dir) != 0) {
        QA_CHECK(&ctx, 0, "cannot copy trace report for Chinese fixture");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(path, sizeof(path), tr_dir, "summary.txt") == 0) {
        int r = 0;
        QA_CHECK(&ctx, qa_file_replace_line(path, "scene: ",
                                            "scene: 中文日志</style><script>alert(4)</script>", &r) == 0 && r == 1,
                 "replace trace scene Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(path, "data_note: ",
                                            "data_note: 中文说明：日志 & <b>合成自检</b> \"引号\" '单引号'", &r) == 0 &&
                 r == 1, "replace trace data_note Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(path, "missing_fields: ",
                                            "missing_fields: 中文缺失<&>\"'", &r) == 0 && r == 1,
                 "replace trace missing_fields Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_once(path, "source=synthetic_reference/ae_control/target_luma",
                                            "source=参考源<&>\"'") == 0,
                 "replace trace reference source Chinese fixture");
        QA_CHECK(&ctx, qa_file_replace_line(
                            path, "metric: ae_settle_time_ms ",
                            "metric: ae_settle_time_ms | 中文标签, \"引号\" & <x> | role=target | "
                            "direction=lower_is_better | unit=ms | a=540 | b=40 | delta=-500 | valid=true | "
                            "reason=-", &r) == 0 && r == 1, "replace trace metric summary Chinese fixture");
    }
    if (qa_path_join(path, sizeof(path), tr_dir, "metrics.csv") == 0) {
        int r = 0;
        QA_CHECK(&ctx, qa_file_replace_line(
                            path, "ae_control,ae_settle_time_ms,",
                            "ae_control,ae_settle_time_ms,\"中文标签, \"\"引号\"\" & <x>\",target,"
                            "lower_is_better,ms,540,40,-500,true,", &r) == 0 && r == 1,
                 "replace trace metric CSV Chinese fixture");
    }
    (void)snprintf(tr_html, sizeof(tr_html), "%s/html/chinese_trace.html", work);
    {
        const char *argv[6];
        qa_proc_result res;
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = tr_dir;
        argv[4] = "--out";
        argv[5] = tr_html;
        (void)remove(tr_html);
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "Chinese trace report CLI failed exit=%d stderr=%.180s",
                     res.exit_code, res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
        }
    }
    if (qa_path_is_file(tr_html)) {
        char *html = NULL;
        size_t len = 0u;
        (void)qa_verify_html(&ctx, paths, tr_dir, tr_html, NULL, base_tr_html);
        if (qa_read_file(tr_html, &html, &len) == 0) {
            QA_CHECK(&ctx, strstr(html, "&lt;script&gt;") != NULL, "trace escaped script payload missing");
            QA_CHECK(&ctx, strstr(html, "中文缺失") != NULL, "trace Chinese missing_fields lost");
            QA_CHECK(&ctx, strstr(html, "<script>") == NULL, "trace raw XSS payload leaked");
            free(html);
        }
    }

    /* Invalid UTF-8 byte in data_note must be replaced by U+FFFD, not leak. */
    (void)snprintf(utf8_dir, sizeof(utf8_dir), "%s/invalid_utf8_image", work);
    if (qa_copy_tree(base_img, utf8_dir) == 0 && qa_path_join(path, sizeof(path), utf8_dir, "summary.txt") == 0) {
        char repl[16];
        size_t repl_len = 0u;
        int r = 0;
        memcpy(repl, "中文", 6u);
        repl[6] = (char)0xFF;
        memcpy(repl + 7u, "自检", 6u);
        repl_len = 13u;
        QA_CHECK(&ctx, qa_file_replace_once_bytes(
                            path, "synthetic self-check only; does not validate a real ISP or real-device image quality",
                            repl, repl_len) == 0, "cannot inject invalid UTF-8 byte");
        QA_CHECK(&ctx, qa_file_replace_line(path, "scene: ", "scene: 中文UTF8修复场景", &r) == 0 && r == 1,
                 "cannot replace scene in invalid UTF-8 fixture");
        (void)utf8_html;
        (void)repl_len;
    }
    (void)snprintf(utf8_html, sizeof(utf8_html), "%s/html/invalid_utf8_image.html", work);
    {
        const char *argv[6];
        qa_proc_result res;
        argv[0] = paths->cli;
        argv[1] = "report";
        argv[2] = "--input";
        argv[3] = utf8_dir;
        argv[4] = "--out";
        argv[5] = utf8_html;
        (void)remove(utf8_html);
        if (qa_run_tool(&ctx, work, argv, 6u, &res) == 0) {
            QA_CHECK(&ctx, res.exit_code == 0, "invalid UTF-8 report should be repaired (exit=%d stderr=%.180s)",
                     res.exit_code, res.err != NULL ? res.err : "");
            qa_proc_result_free(&res);
        }
    }
    if (qa_path_is_file(utf8_html)) {
        char *html = NULL;
        size_t len = 0u;
        if (qa_read_file(utf8_html, &html, &len) == 0) {
            char storage[16][QA_HTML_PATH_MAX];
            const char *fpaths[4];
            const char *forbidden[16];
            size_t fcount;
            fpaths[0] = work;
            fpaths[1] = paths->source_root;
            fpaths[2] = utf8_dir;
            fpaths[3] = utf8_html;
            fcount = qa_build_forbidden(storage, fpaths, 4u, base_img_html, NULL, forbidden);
            qa_html_check_document(&ctx, html, len, forbidden, fcount);
            QA_CHECK(&ctx, qa_utf8_valid((const unsigned char *)html, len) == 1,
                     "repaired HTML must be valid UTF-8");
            QA_CHECK(&ctx, !qa_contains_byte(html, len, 0xFFu), "raw 0xFF leaked into HTML");
            QA_CHECK(&ctx, strstr(html, "\xEF\xBF\xBD") != NULL, "U+FFFD replacement missing for invalid UTF-8");
            QA_CHECK(&ctx, strstr(html, "中文UTF8修复场景") != NULL, "valid Chinese text lost in repair");
            free(html);
        }
    }
    return qa_ctx_finish(&ctx);
}

int qa_run_mode(const char *mode, const qa_paths *paths)
{
    if (mode == NULL || paths == NULL) {
        return 2;
    }
    if (strcmp(mode, "table") == 0) {
        return qa_mode_table(paths);
    }
    if (strcmp(mode, "cli_contract") == 0) {
        return qa_mode_cli_contract(paths);
    }
    if (strcmp(mode, "image77") == 0) {
        return qa_mode_image77(paths);
    }
    if (strcmp(mode, "trace45") == 0) {
        return qa_mode_trace45(paths);
    }
    if (strcmp(mode, "offline_move") == 0) {
        return qa_mode_offline_move(paths);
    }
    if (strcmp(mode, "missing_image") == 0) {
        return qa_mode_missing_image(paths);
    }
    if (strcmp(mode, "inconsistency") == 0) {
        return qa_mode_inconsistency(paths);
    }
    if (strcmp(mode, "chinese_escape") == 0) {
        return qa_mode_chinese_escape(paths);
    }
    if (strcmp(mode, "crop_error") == 0) {
        return qa_mode_crop_error(paths);
    }
    return 2;
}
