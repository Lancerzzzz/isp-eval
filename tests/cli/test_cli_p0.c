#include "../io/test_io_util.h"

#define MANIFEST "p0-cli.ini"
#define A_FILE "p0-cli-a.nv12"
#define B_FILE "p0-cli-b.nv12"
#define OUT_DIR "p0-cli-out"
#define SUMMARY OUT_DIR "/summary.txt"
#define METRICS OUT_DIR "/metrics.csv"
#define HTML "p0-cli-report.html"
#define CAPTURE "p0-cli.capture"

static char text[128u * 1024u];

static bool contains_text(const char *path, const char *needle, bool expected)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (f == NULL) {
        fprintf(stderr, "Cannot read %s\n", path);
        return false;
    }
    n = fread(text, 1u, sizeof(text) - 1u, f);
    (void)fclose(f);
    text[n] = '\0';
    if ((strstr(text, needle) != NULL) != expected) {
        fprintf(stderr, "%s %s %s\n", path, expected ? "does not contain" : "unexpectedly contains", needle);
        return false;
    }
    return true;
}

static bool has(const char *path, const char *needle)
{
    return contains_text(path, needle, true);
}

static void clean_report(void)
{
    const char *const names[] = {"target", "guard", "y_flat", "y_weak_texture"};
    const char *const variants[] = {"off", "on", "ab", "diff"};
    char path[128];
    size_t i;
    size_t j;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        for (j = 0; j < sizeof(variants) / sizeof(variants[0]); ++j) {
            (void)snprintf(path, sizeof(path), OUT_DIR "/crops/%s_%s.ppm", names[i], variants[j]);
            (void)remove(path);
        }
    }
    (void)remove(OUT_DIR "/crops");
    (void)remove(SUMMARY);
    (void)remove(METRICS);
    (void)remove(OUT_DIR);
    (void)remove(HTML);
}

static bool run_expect(const char *exe, const char *args, int expected)
{
    char command[2048];
    int len;

    /* Compare exit status in the shell so the test uses only ISO C APIs. */
#if defined(_WIN32)
    len = snprintf(command, sizeof(command),
                   "\"\"%s\" %s > " CAPTURE " 2>&1 & if errorlevel %d (exit /b 1)"
                   " else if errorlevel %d (exit /b 0) else (exit /b 1)\"",
                   exe, args, expected + 1, expected);
#else
    len = snprintf(command, sizeof(command), "\"%s\" %s > " CAPTURE " 2>&1; test \"$?\" -eq %d",
                   exe, args, expected);
#endif
    return len > 0 && (size_t)len < sizeof(command) && system(command) == 0;
}

static bool write_manifest(const char *module, const char *declaration, const char *target, const char *guard)
{
    char body[2048];
    int len = snprintf(body, sizeof(body),
                       "[manifest]\nschema=1\nprovenance=synthetic_selfcheck\ncase_id=p0_fixture\n"
                       "[case]\n%s"
                       "module=%s\nscene=fixture\nsource_id=p0-test\nsource_frames=all\nexposure_group=fixed\n"
                       "arm_a_config=off\narm_b_config=on\nswitch_confirmed=yes\n"
                       "start_frame=1\nframe_count=4\nwarmup_frames=1\n"
                       "[arm_a]\npath=" A_FILE "\nformat=nv12\nwidth=8\nheight=4\nframes=5\n"
                       "stride_y=8\nstride_uv=8\nrange=limited\nmatrix=bt709\n"
                       "[arm_b]\npath=" B_FILE "\nformat=nv12\nwidth=8\nheight=4\nframes=5\n"
                       "stride_y=8\nstride_uv=8\nrange=limited\nmatrix=bt709\n"
                       "[roi.%s]\nx=0\ny=0\nwidth=4\nheight=4\nrole=primary\n"
                       "[roi.%s]\nx=4\ny=0\nwidth=4\nheight=4\nrole=guard\n",
                       declaration, module, target, guard);
    return len > 0 && (size_t)len < sizeof(body) && test_write_text(MANIFEST, body);
}

static void fixture_report(const char *exe)
{
    isp_eval_manifest manifest;
    isp_eval_error err;
    isp_eval_module_result result;
    isp_eval_metric_result *metric;
    const isp_eval_report_options options = {OUT_DIR, 2};

    clean_report();
    CHECK(write_manifest("luma_nr_multiframe", "static_scene_confirmed=yes\n", "y_flat", "y_weak_texture"));
    isp_eval_error_clear(&err);
    if (isp_eval_manifest_load_file(MANIFEST, &manifest, &err) != ISP_EVAL_OK) {
        CHECK(false);
        return;
    }
    CHECK(manifest.static_scene_confirmed);
    /* Test-only result to check serialization without supplying a product evaluator. */
    isp_eval_module_result_init(&result, manifest.module);
    metric = isp_eval_module_result_add_metric(&result, "luma_temporal_noise", "Temporal Y noise",
                                              ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    CHECK(metric != NULL);
    isp_eval_metric_set_invalid(metric, "fixture_target_unmeasured");
    metric = isp_eval_module_result_add_metric(&result, "weak_y_detail", "Weak Y detail",
                                              ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    CHECK(metric != NULL);
    isp_eval_metric_set_valid(metric, 8.0, 2.0);
    isp_eval_module_result_set_unverified(&result, "fixture_inconclusive");
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_COST, "fixture_local_loss:y_weak_texture");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_report_write(&manifest, &result, &options, "test", &err) == ISP_EVAL_OK);
    CHECK(has(SUMMARY, "start_frame=1, frame_count=4, warmup_frames=1"));
    CHECK(has(SUMMARY, "static_scene_confirmed=yes (operator declaration, not proof)"));
    CHECK(has(SUMMARY, "does not validate a real ISP"));
    CHECK(has(SUMMARY, "side_effect: cost"));
    CHECK(has(SUMMARY, "verdict: unverified"));
    CHECK(has(METRICS, "fixture_target_unmeasured"));
    CHECK(has(METRICS, "higher_is_better"));
    CHECK(test_file_size(OUT_DIR "/crops/y_weak_texture_ab.ppm") > 0u);

#if ISP_EVAL_TEST_HAVE_P0_HTML
    CHECK(run_expect(exe, "report --input " OUT_DIR " --out " HTML, 0));
    CHECK(has(HTML, "luma_nr_multiframe"));
    CHECK(has(HTML, "static_scene_confirmed=yes (operator declaration, not proof)"));
    CHECK(has(HTML, "fixture_inconclusive"));
    CHECK(has(HTML, "fixture_local_loss:y_weak_texture"));
    CHECK(has(HTML, "fixture_target_unmeasured"));
    CHECK(has(HTML, "data:image/"));
    CHECK(has(HTML, "静态须由操作者确认"));
    CHECK(has(HTML, "单帧裁图不能证明多帧效果"));
    CHECK(has(HTML, "无效指标不等于零"));
    CHECK(has(HTML, "<code>metrics.csv</code> 应与 <code>summary.txt</code>"));
    CHECK(has(HTML, "目标未验证，仍需单独看待已测代价"));

    {
        static const isp_eval_module modes[] = {ISP_EVAL_MODULE_FALSE_COLOR_CHART, ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME,
                                                ISP_EVAL_MODULE_FALSE_COLOR};
        size_t i;

        /* Display-only fixtures: the renderer must not infer the result from these cases. */
        for (i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
            isp_eval_manifest display_manifest = manifest;
            isp_eval_module_result display_result = result;
            isp_eval_report_options display_options = options;
            bool chart = modes[i] == ISP_EVAL_MODULE_FALSE_COLOR_CHART;
            bool multiframe = modes[i] == ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME;

            clean_report();
            display_manifest.module = modes[i];
            display_manifest.static_scene_confirmed = multiframe;
            if (!multiframe) {
                display_manifest.frame_count = 1;
                display_options.crop_frame_offset = 0;
            }
            display_result.module = modes[i];
            isp_eval_metric_set_valid(&display_result.metrics[0], 4.0, 2.0);
            isp_eval_metric_set_valid(&display_result.metrics[1], 8.0, 8.0);
            display_result.target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
            isp_eval_module_result_set_side_effect(&display_result, ISP_EVAL_SIDE_EFFECT_CLEAN, "fixture_guard_clean");
            CHECK(isp_eval_module_result_finalize(&display_result, &err) == ISP_EVAL_OK);
            CHECK(isp_eval_report_write(&display_manifest, &display_result, &display_options, "test", &err) == ISP_EVAL_OK);
            CHECK(run_expect(exe, "report --input " OUT_DIR " --out " HTML, 0));
            CHECK(has(HTML, "fixture_guard_clean"));
            CHECK(contains_text(HTML, "已测保护区未见超限损害", chart || multiframe));
            CHECK(contains_text(HTML, "不代表真实画质无损", chart || multiframe));
            CHECK(contains_text(HTML, "无代价（已测）", !chart && !multiframe));
            CHECK(contains_text(HTML, "中性和真彩区域是操作者声明的输入前提", chart));
            CHECK(contains_text(HTML, "静态须由操作者确认", multiframe));
            CHECK(contains_text(HTML, "单帧裁图不能证明多帧效果", multiframe));
            CHECK(contains_text(HTML, "目标未验证，仍需单独看待已测代价", false));
        }
    }
#else
    (void)exe;
#endif

    /* Exercise missing static evidence even when no NR library is linked. */
    {
        isp_eval_manifest missing;
        isp_eval_module_result unverified;

        clean_report();
        CHECK(write_manifest("luma_nr_multiframe", "", "y_flat", "y_weak_texture"));
        CHECK(isp_eval_manifest_load_file(MANIFEST, &missing, &err) == ISP_EVAL_OK);
        CHECK(!missing.static_scene_confirmed);
        missing.provenance = ISP_EVAL_PROVENANCE_REAL_DEVICE;
        isp_eval_module_result_init(&unverified, missing.module);
        metric = isp_eval_module_result_add_metric(&unverified, "luma_temporal_noise", "Temporal Y noise",
                                                  ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
        CHECK(metric != NULL);
        isp_eval_metric_set_invalid(metric, "static_scene_not_confirmed");
        isp_eval_module_result_set_unverified(&unverified, "static_scene_not_confirmed");
        CHECK(isp_eval_module_result_finalize(&unverified, &err) == ISP_EVAL_OK);
        CHECK(isp_eval_report_write(&missing, &unverified, &options, "test", &err) == ISP_EVAL_OK);
        CHECK(has(SUMMARY, "provenance: real_device\n"));
        CHECK(has(SUMMARY, "provenance not verified by tool"));
        CHECK(has(SUMMARY, "static scene not confirmed (static_scene_confirmed not affirmed; omitted or no)"));
        CHECK(contains_text(SUMMARY, "static_scene_confirmed=yes", false));
        CHECK(contains_text(SUMMARY, "static_scene_confirmed=no", false));
        CHECK(has(SUMMARY, "verdict: unverified\nverdict_reason: static_scene_not_confirmed\n"));
#if ISP_EVAL_TEST_HAVE_P0_HTML
        CHECK(run_expect(exe, "report --input " OUT_DIR " --out " HTML, 0));
        CHECK(has(HTML, "来源声明 real_device（工具不核验来源）"));
        CHECK(has(HTML, "静态须由操作者确认"));
        CHECK(has(HTML, "static scene not confirmed (static_scene_confirmed not affirmed; omitted or no)"));
        CHECK(contains_text(HTML, "static_scene_confirmed=yes", false));
        CHECK(contains_text(HTML, "static_scene_confirmed=no", false));
#endif
    }

    /* Direct report callers must not reopen oversized sources for crops. */
    clean_report();
    manifest.arm_a.stride_y = UINT32_MAX;
    CHECK(isp_eval_report_write(&manifest, &result, &options, "test", &err) == ISP_EVAL_OK);
    CHECK(has(SUMMARY, "p0_budget:frame_bytes:arm_a"));
    CHECK(test_file_size(OUT_DIR "/crops/y_weak_texture_ab.ppm") == 0u);
}

int main(int argc, char **argv)
{
    static const char *const modules[] = {"false_color", "luma_nr", "chroma_nr",
                                         "false_color_chart", "luma_nr_multiframe", "chroma_nr_multiframe"};
    uint8_t bytes[5u * 8u * 6u];
    isp_eval_manifest parsed;
    isp_eval_error err;
    size_t i;

    if (argc != 8) {
        return 2;
    }
    memset(bytes, 128, sizeof(bytes));
    CHECK(test_write_bytes(A_FILE, bytes, sizeof(bytes)));
    CHECK(test_write_bytes(B_FILE, bytes, sizeof(bytes)));
    for (i = 0; i < sizeof(modules) / sizeof(modules[0]); ++i) {
        char match[128];
        bool available = strcmp(argv[2u + i], "yes") == 0;

        clean_report();
        CHECK(write_manifest(modules[i], "", "target", "guard"));
        CHECK(run_expect(argv[1], "run --manifest " MANIFEST " --out " OUT_DIR, available ? 0 : 3));
        if (available) {
            (void)snprintf(match, sizeof(match), "module: %s\n", modules[i]);
            CHECK(has(SUMMARY, match));
            CHECK(has(SUMMARY, "verdict: unverified"));
            if (i <= 3u) {
                CHECK(has(SUMMARY, "unsupported_frame_count"));
            } else {
                CHECK(has(SUMMARY, "static_scene_not_confirmed"));
            }
        } else {
            CHECK(has(CAPTURE, "is not available in this build"));
            if (i >= 3u) {
                (void)snprintf(match, sizeof(match), "missing isp_eval_%s", modules[i]);
                CHECK(has(CAPTURE, match));
            }
            CHECK(test_file_size(SUMMARY) == 0u && test_file_size(METRICS) == 0u);
        }
    }
    isp_eval_error_clear(&err);
    CHECK(write_manifest("luma_nr", "static_scene_confirmed=yes\n", "target", "guard"));
    CHECK(isp_eval_manifest_load_file(MANIFEST, &parsed, &err) == ISP_EVAL_ERR_MANIFEST);
    CHECK_CONTAINS(err.message, "only for NR multiframe");
    CHECK(write_manifest("chroma_nr_multiframe", "static_scene_confirmed=no\nstatic_scene_confirmed=yes\n",
                         "target", "guard"));
    CHECK(isp_eval_manifest_load_file(MANIFEST, &parsed, &err) == ISP_EVAL_ERR_MANIFEST);
    CHECK_CONTAINS(err.message, "duplicate key");
    CHECK(write_manifest("chroma_nr_multiframe", "static_scene_confirmed=no\n", "target", "guard"));
    CHECK(isp_eval_manifest_load_file(MANIFEST, &parsed, &err) == ISP_EVAL_OK && !parsed.static_scene_confirmed);
    fixture_report(argv[1]);
    clean_report();
    (void)remove(MANIFEST);
    (void)remove(A_FILE);
    (void)remove(B_FILE);
    (void)remove(CAPTURE);
    return g_failures == 0 ? 0 : 1;
}
