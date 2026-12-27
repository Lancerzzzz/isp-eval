#include "test_io_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#ifndef ISP_EVAL_IO_MANIFEST_TMP
#error "ISP_EVAL_IO_MANIFEST_TMP must be defined by CMake"
#endif

static const char *const BASE_PPM =
    "[manifest]\n"
    "schema = 1\n"
    "provenance = synthetic_selfcheck\n"
    "case_id = base_case\n"
    "\n"
    "[case]\n"
    "module = ccm\n"
    "scene = base scene\n"
    "source_id = source/id v1\n"
    "source_frames = frame 0\n"
    "exposure_group = single\n"
    "arm_a_config = ccm=identity\n"
    "arm_b_config = ccm=candidate\n"
    "switch_confirmed = yes\n"
    "start_frame = 0\n"
    "frame_count = 1\n"
    "warmup_frames = 0\n"
    "\n"
    "[arm_a]\n"
    "path = media/off.ppm\n"
    "format = ppm\n"
    "width = 4\n"
    "height = 2\n"
    "frames = 1\n"
    "\n"
    "[arm_b]\n"
    "path = media/on.ppm\n"
    "format = ppm\n"
    "width = 4\n"
    "height = 2\n"
    "frames = 1\n"
    "\n"
    "[roi.chart]\n"
    "x = 0\n"
    "y = 0\n"
    "width = 4\n"
    "height = 2\n"
    "role = primary\n";

static const char *const BASE_NV12 =
    "[manifest]\n"
    "schema = 1\n"
    "provenance = synthetic_selfcheck\n"
    "case_id = nv12_case\n"
    "\n"
    "[case]\n"
    "module = 3dnr\n"
    "scene = nv12 scene\n"
    "source_id = nv12/src\n"
    "source_frames = frames 0-5\n"
    "exposure_group = single\n"
    "arm_a_config = 3dnr=off\n"
    "arm_b_config = 3dnr=on\n"
    "switch_confirmed = yes\n"
    "start_frame = 1\n"
    "frame_count = 4\n"
    "warmup_frames = 1\n"
    "\n"
    "[arm_a]\n"
    "path = media/off.nv12\n"
    "format = nv12\n"
    "width = 4\n"
    "height = 4\n"
    "frames = 6\n"
    "stride_y = 4\n"
    "stride_uv = 6\n"
    "range = limited\n"
    "matrix = bt709\n"
    "\n"
    "[arm_b]\n"
    "path = media/on.nv12\n"
    "format = nv12\n"
    "width = 4\n"
    "height = 4\n"
    "frames = 6\n"
    "stride_y = 4\n"
    "stride_uv = 6\n"
    "range = limited\n"
    "matrix = bt709\n"
    "\n"
    "[roi.wall]\n"
    "x = 0\n"
    "y = 0\n"
    "width = 4\n"
    "height = 4\n"
    "role = primary\n"
    "\n"
    "[roi.moving]\n"
    "x = 0\n"
    "y = 0\n"
    "width = 2\n"
    "height = 4\n"
    "role = guard\n";

static void tmp_file(char *out, size_t cap, const char *rel)
{
    test_join_path(out, cap, ISP_EVAL_IO_MANIFEST_TMP, rel);
}

static int replace_inplace(char *buf, size_t cap, const char *find, const char *repl)
{
    char *tmp;
    const char *pos = strstr(buf, find);
    size_t prefix;
    size_t flen;
    size_t rlen;
    size_t total;

    if (pos == NULL) {
        return 0;
    }
    prefix = (size_t)(pos - buf);
    flen = strlen(find);
    rlen = strlen(repl);
    total = prefix + rlen + strlen(pos + flen) + 1u;
    if (total > cap) {
        return 0;
    }
    tmp = (char *)malloc(cap);
    if (tmp == NULL) {
        return 0;
    }
    memcpy(tmp, buf, prefix);
    memcpy(tmp + prefix, repl, rlen);
    memcpy(tmp + prefix + rlen, pos + flen, strlen(pos + flen) + 1u);
    memcpy(buf, tmp, total);
    free(tmp);
    return 1;
}

static int append_text(char *buf, size_t cap, const char *text)
{
    size_t blen = strlen(buf);
    size_t tlen = strlen(text);

    if (blen + tlen + 1u > cap) {
        return 0;
    }
    memcpy(buf + blen, text, tlen + 1u);
    return 1;
}

static void write_load_path(char *out, size_t cap)
{
    tmp_file(out, cap, "load.ini");
}

static isp_eval_status check_manifest_bytes(const char *label, const void *data, size_t len,
                                            isp_eval_manifest *out, isp_eval_error *err)
{
    char path[1024];

    write_load_path(path, sizeof(path));
    if (!test_write_bytes(path, data, len)) {
        fprintf(stderr, "FAIL [%s]: could not write test manifest\n", label);
        ++g_checks;
        ++g_failures;
        return ISP_EVAL_ERR_IO;
    }
    isp_eval_error_clear(err);
    return isp_eval_manifest_load_file(path, out, err);
}

static int load_text_ok(const char *label, const char *content, isp_eval_manifest *m, isp_eval_error *err)
{
    isp_eval_status st;

    memset(m, 0xAA, sizeof(*m));
    st = check_manifest_bytes(label, content, strlen(content), m, err);
    ++g_checks;
    if (st != ISP_EVAL_OK) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s]: expected OK, got %d (%s)\n", label, (int)st, err->message);
        return 0;
    }
    return 1;
}

static void expect_fail_bytes(const char *label, const void *data, size_t len, const char *substr, int line_no)
{
    isp_eval_manifest m;
    isp_eval_manifest zero;
    isp_eval_error err;
    isp_eval_status st;

    memset(&m, 0xAA, sizeof(m));
    memset(&zero, 0, sizeof(zero));
    st = check_manifest_bytes(label, data, len, &m, &err);
    ++g_checks;
    if (st != ISP_EVAL_ERR_MANIFEST) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s]: expected MANIFEST, got %d (%s)\n", label, (int)st, err.message);
    }
    ++g_checks;
    if (memcmp(&m, &zero, sizeof(zero)) != 0) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s]: out manifest was not zeroed on failure\n", label);
    }
    ++g_checks;
    if (strstr(err.message, "line ") == NULL) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s]: error message lacks line number: \"%s\"\n", label, err.message);
    }
    if (line_no > 0) {
        char needle[32];

        (void)snprintf(needle, sizeof(needle), "line %d:", line_no);
        ++g_checks;
        if (strstr(err.message, needle) == NULL) {
            ++g_failures;
            fprintf(stderr, "FAIL [%s]: expected \"%s\" in \"%s\"\n", label, needle, err.message);
        }
    }
    if (substr != NULL) {
        ++g_checks;
        if (strstr(err.message, substr) == NULL) {
            ++g_failures;
            fprintf(stderr, "FAIL [%s]: expected \"%s\" in \"%s\"\n", label, substr, err.message);
        }
    }
}

static void expect_fail_text(const char *label, const char *content, const char *substr, int line_no)
{
    expect_fail_bytes(label, content, strlen(content), substr, line_no);
}

static void expect_mutation_fail(const char *label, const char *base, const char *find, const char *repl,
                                 const char *substr, int line_no)
{
    char buf[8192];

    (void)snprintf(buf, sizeof(buf), "%s", base);
    ++g_checks;
    if (!replace_inplace(buf, sizeof(buf), find, repl)) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s]: mutation target not found: \"%s\"\n", label, find);
        return;
    }
    expect_fail_text(label, buf, substr, line_no);
}

static void append_section(char *buf, size_t cap, const char *section)
{
    ++g_checks;
    if (!append_text(buf, cap, section)) {
        ++g_failures;
        fprintf(stderr, "FAIL: append_section overflow\n");
    }
}

static void test_valid_ppm_and_forms(void)
{
    char buf[8192];
    char alt[8192];
    char path[1024];
    isp_eval_manifest m;
    isp_eval_error err;
    size_t i;
    size_t j;

    /* Valid PPM manifest with trailing newline. */
    if (load_text_ok("base PPM", BASE_PPM, &m, &err)) {
        CHECK(m.schema_version == 1u);
        CHECK(m.provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK);
        CHECK_STR_EQ(m.case_id, "base_case");
        CHECK(m.module == ISP_EVAL_MODULE_CCM);
        CHECK_STR_EQ(m.scene, "base scene");
        CHECK_STR_EQ(m.description, "");
        CHECK_STR_EQ(m.source_id, "source/id v1");
        CHECK_STR_EQ(m.source_frames, "frame 0");
        CHECK_STR_EQ(m.exposure_group, "single");
        CHECK_STR_EQ(m.arm_a_config, "ccm=identity");
        CHECK_STR_EQ(m.arm_b_config, "ccm=candidate");
        CHECK(m.switch_confirmed);
        CHECK(m.start_frame == 0u && m.frame_count == 1u && m.warmup_frames == 0u);
        CHECK(m.roi_count == 1u);
        CHECK_STR_EQ(m.rois[0].name, "chart");
        CHECK(m.rois[0].role == ISP_EVAL_ROI_PRIMARY);
        CHECK(m.rois[0].x == 0u && m.rois[0].y == 0u && m.rois[0].width == 4u && m.rois[0].height == 2u);
        CHECK(m.arm_a.format == ISP_EVAL_PIX_RGB24);
        CHECK(m.arm_a.width == 4u && m.arm_a.height == 2u && m.arm_a.frames == 1u);
        CHECK(m.arm_a.stride_y == 12u && m.arm_a.stride_uv == 0u);
        CHECK(m.arm_a.range == ISP_EVAL_RANGE_FULL && m.arm_a.matrix == ISP_EVAL_MATRIX_RGB);
        CHECK(m.arm_b.format == ISP_EVAL_PIX_RGB24 && m.arm_b.stride_y == 12u);
        CHECK(m.arm_a.path[0] != '\0');
        CHECK_CONTAINS(m.arm_a.path, "/media/off.ppm");
        CHECK(strstr(m.arm_a.path, "..") == NULL);
        CHECK_CONTAINS(m.arm_b.path, "/media/on.ppm");
        CHECK(strlen(m.arm_a.path) < ISP_EVAL_PATH_MAX);
        for (i = 0; i < (size_t)ISP_EVAL_REF_KIND_COUNT; ++i) {
            CHECK(!m.refs[i].present && !m.refs[i].valid);
            CHECK(m.refs[i].invalid_reason[0] == '\0');
            CHECK(m.refs[i].source.path[0] == '\0');
        }
    }

    /* No trailing newline on the final line. */
    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    CHECK(buf[strlen(buf) - 1u] == '\n');
    buf[strlen(buf) - 1u] = '\0';
    if (load_text_ok("no trailing newline", buf, &m, &err)) {
        CHECK_STR_EQ(m.case_id, "base_case");
        CHECK(m.arm_a.format == ISP_EVAL_PIX_RGB24);
        CHECK_CONTAINS(m.arm_a.path, "/media/off.ppm");
    }

    /* CRLF line endings. */
    i = 0;
    j = 0;
    while (BASE_PPM[i] != '\0' && j + 2u < sizeof(alt)) {
        if (BASE_PPM[i] == '\n') {
            alt[j++] = '\r';
            alt[j++] = '\n';
        } else {
            alt[j++] = BASE_PPM[i];
        }
        ++i;
    }
    alt[j] = '\0';
    if (load_text_ok("CRLF", alt, &m, &err)) {
        CHECK_STR_EQ(m.case_id, "base_case");
        CHECK(m.roi_count == 1u);
    }

    /* Whitespace, comments, tabs and literal '#' in values. */
    (void)snprintf(buf, sizeof(buf), "  \n# leading comment = [manifest]\n\t\n%s", BASE_PPM);
    CHECK(replace_inplace(buf, sizeof(buf), "schema = 1", "  schema\t=\t1   "));
    CHECK(replace_inplace(buf, sizeof(buf), "scene = base scene", "scene =\t  spaced scene   "));
    CHECK(replace_inplace(buf, sizeof(buf), "warmup_frames = 0\n",
                          "warmup_frames = 0\ndescription = keep # literal   \n  # comment inside\n"));
    if (load_text_ok("whitespace comments", buf, &m, &err)) {
        CHECK_STR_EQ(m.scene, "spaced scene");
        CHECK_STR_EQ(m.description, "keep # literal");
        CHECK_STR_EQ(m.source_id, "source/id v1");
        CHECK(m.roi_count == 1u);
    }

    /* UTF-8 BOM at file start is accepted. */
    {
        unsigned char bom_buf[4096];
        size_t blen = strlen(BASE_PPM);

        bom_buf[0] = 0xEFu;
        bom_buf[1] = 0xBBu;
        bom_buf[2] = 0xBFu;
        memcpy(bom_buf + 3, BASE_PPM, blen);
        ++g_checks;
        if (check_manifest_bytes("BOM", bom_buf, blen + 3u, &m, &err) == ISP_EVAL_OK) {
            CHECK_STR_EQ(m.case_id, "base_case");
        } else {
            ++g_failures;
            fprintf(stderr, "FAIL [BOM]: %s\n", err.message);
        }
    }

    /* Valid UTF-8 in a read-only text field. */
    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    CHECK(replace_inplace(buf, sizeof(buf), "scene = base scene", "scene = \xE5\x9C\xBA\xE6\x99\xAF"));
    if (load_text_ok("utf8 scene", buf, &m, &err)) {
        CHECK_STR_EQ(m.scene, "\xE5\x9C\xBA\xE6\x99\xAF");
    }

    /* 63-character identifier and empty optional description. */
    {
        char id[65];
        char repl[128];

        test_fill_repeat(id, 63u, 'a');
        (void)snprintf(repl, sizeof(repl), "case_id = %s", id);
        (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
        CHECK(replace_inplace(buf, sizeof(buf), "case_id = base_case", repl));
        CHECK(replace_inplace(buf, sizeof(buf), "warmup_frames = 0\n", "warmup_frames = 0\ndescription =\n"));
        if (load_text_ok("max case_id", buf, &m, &err)) {
            CHECK_STR_EQ(m.case_id, id);
            CHECK_STR_EQ(m.description, "");
        }
    }

    /* Manifest in a nested directory resolves ../ relative media path. */
    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    CHECK(replace_inplace(buf, sizeof(buf), "media/off.ppm", "..\\media/./off.ppm"));
    CHECK(replace_inplace(buf, sizeof(buf), "media/on.ppm", "../media/on.ppm"));
    tmp_file(path, sizeof(path), "sub/nested.ini");
    ++g_checks;
    if (test_write_text(path, buf)) {
        isp_eval_error_clear(&err);
        if (isp_eval_manifest_load_file(path, &m, &err) == ISP_EVAL_OK) {
            char expected[ISP_EVAL_PATH_MAX];
            tmp_file(expected, sizeof(expected), "media/off.ppm");
            CHECK_STR_EQ(m.arm_a.path, expected);
            tmp_file(expected, sizeof(expected), "media/on.ppm");
            CHECK_STR_EQ(m.arm_b.path, expected);
        } else {
            ++g_failures;
            fprintf(stderr, "FAIL [nested path]: %s\n", err.message);
        }
    } else {
        ++g_failures;
        fprintf(stderr, "FAIL [nested path]: could not write nested manifest\n");
    }

#if !defined(_WIN32)
    /* A native dirname can contain a backslash; only the INI field treats it as a separator. */
    {
        char base[ISP_EVAL_PATH_MAX];
        char expected[ISP_EVAL_PATH_MAX];
        struct stat info;

        tmp_file(base, sizeof(base), "native\\directory");
        CHECK(mkdir(base, 0700) == 0 || (stat(base, &info) == 0 && S_ISDIR(info.st_mode)));
        tmp_file(path, sizeof(path), "native\\directory/native.ini");
        (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
        CHECK(replace_inplace(buf, sizeof(buf), "media/off.ppm", "media\\off.ppm"));
        CHECK(replace_inplace(buf, sizeof(buf), "media/on.ppm", "/../../isp-eval-missing.ppm"));
        CHECK(test_write_text(path, buf));
        CHECK(isp_eval_manifest_load_file(path, &m, &err) == ISP_EVAL_OK);
        tmp_file(expected, sizeof(expected), "native\\directory/media/off.ppm");
        CHECK_STR_EQ(m.arm_a.path, expected);
        CHECK_STR_EQ(m.arm_b.path, "/isp-eval-missing.ppm");
    }
#endif
}

static void test_valid_ccm_refs(void)
{
    char buf[8192];
    isp_eval_manifest m;
    isp_eval_error err;
    static const char *const REFS =
        "\n[ref.color_chart]\n"
        "valid = yes\n"
        "path = data/chart_ref.ppm\n"
        "format = ppm\n"
        "width = 8\n"
        "height = 4\n"
        "frames = 1\n"
        "chart_cols = 2\n"
        "chart_rows = 1\n"
        "chart_inset = 1\n"
        "\n"
        "[ref.full_color]\n"
        "valid = yes\n"
        "path = data/full.ppm\n"
        "format = ppm\n"
        "width = 4\n"
        "height = 2\n"
        "frames = 1\n"
        "\n"
        "[ref.dark]\n"
        "valid = no\n"
        "reason = no short exposure captured\n"
        "\n"
        "[ref.bright]\n"
        "valid = no\n"
        "reason = clipped\n"
        "\n"
        "[ref.motion]\n"
        "valid = yes\n"
        "path = data/motion.nv12\n"
        "format = nv12\n"
        "width = 4\n"
        "height = 4\n"
        "frames = 3\n"
        "stride_y = 4\n"
        "stride_uv = 6\n"
        "range = limited\n"
        "matrix = bt601\n"
        "\n"
        "[ref.texture]\n"
        "valid = yes\n"
        "path = data/texture.ppm\n"
        "format = ppm\n"
        "width = 4\n"
        "height = 2\n"
        "frames = 1\n";

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), REFS);
    if (load_text_ok("all refs", buf, &m, &err)) {
        isp_eval_ref_spec *cc = &m.refs[ISP_EVAL_REF_COLOR_CHART];
        isp_eval_ref_spec *fc = &m.refs[ISP_EVAL_REF_FULL_COLOR];
        isp_eval_ref_spec *dk = &m.refs[ISP_EVAL_REF_DARK];
        isp_eval_ref_spec *br = &m.refs[ISP_EVAL_REF_BRIGHT];
        isp_eval_ref_spec *mo = &m.refs[ISP_EVAL_REF_MOTION];
        isp_eval_ref_spec *tx = &m.refs[ISP_EVAL_REF_TEXTURE];

        CHECK(cc->present && cc->valid);
        CHECK(cc->invalid_reason[0] == '\0');
        CHECK(cc->source.format == ISP_EVAL_PIX_RGB24);
        CHECK(cc->source.width == 8u && cc->source.height == 4u && cc->source.frames == 1u);
        CHECK(cc->source.stride_y == 24u && cc->source.stride_uv == 0u);
        CHECK(cc->source.range == ISP_EVAL_RANGE_FULL && cc->source.matrix == ISP_EVAL_MATRIX_RGB);
        CHECK_CONTAINS(cc->source.path, "/data/chart_ref.ppm");
        CHECK(cc->chart_cols == 2u && cc->chart_rows == 1u && cc->chart_inset == 1u);

        CHECK(fc->present && fc->valid);
        CHECK(fc->source.format == ISP_EVAL_PIX_RGB24 && fc->source.stride_y == 12u);
        CHECK_CONTAINS(fc->source.path, "/data/full.ppm");
        CHECK(fc->chart_cols == 0u && fc->chart_rows == 0u && fc->chart_inset == 0u);

        CHECK(dk->present && !dk->valid);
        CHECK_STR_EQ(dk->invalid_reason, "no short exposure captured");
        CHECK(dk->source.path[0] == '\0' && dk->source.format == ISP_EVAL_PIX_UNKNOWN);
        CHECK(dk->source.width == 0u && dk->chart_cols == 0u);
        CHECK(br->present && !br->valid);
        CHECK_STR_EQ(br->invalid_reason, "clipped");

        CHECK(mo->present && mo->valid);
        CHECK(mo->source.format == ISP_EVAL_PIX_NV12);
        CHECK(mo->source.width == 4u && mo->source.height == 4u && mo->source.frames == 3u);
        CHECK(mo->source.stride_y == 4u && mo->source.stride_uv == 6u);
        CHECK(mo->source.range == ISP_EVAL_RANGE_LIMITED && mo->source.matrix == ISP_EVAL_MATRIX_BT601);
        CHECK_CONTAINS(mo->source.path, "/data/motion.nv12");
        CHECK(mo->chart_cols == 0u);

        CHECK(tx->present && tx->valid);
        CHECK(tx->source.format == ISP_EVAL_PIX_RGB24);
        CHECK_CONTAINS(tx->source.path, "/data/texture.ppm");
    }
}

static void test_manifest_failures(void)
{
    char buf[8192];
    char repl[1200];
    char needle[1400];

    expect_fail_text("empty file", "", "missing required section", 1);

    expect_mutation_fail("unknown section", BASE_PPM, "[arm_b]", "[mystery]", "unknown section", 26);
    expect_mutation_fail("bad section header", BASE_PPM, "[case]", "[case", "malformed section header", 6);
    expect_mutation_fail("empty section name", BASE_PPM, "[roi.chart]", "[]", "empty section name", 33);
    expect_mutation_fail("invalid section name", BASE_PPM, "[roi.chart]", "[roi.a b]", "roi name", 33);
    expect_mutation_fail("key outside section", BASE_PPM, "[manifest]", "schema = 1\n[manifest]",
                         "outside any section", 1);
    expect_mutation_fail("line without equals", BASE_PPM, "[manifest]", "broken line\n[manifest]",
                         "expected key", 1);
    expect_mutation_fail("empty key", BASE_PPM, "schema = 1", "= 1", "empty key", 2);

    expect_mutation_fail("missing manifest key", BASE_PPM, "provenance = synthetic_selfcheck\n", "",
                         "missing required key 'provenance'", 1);
    expect_mutation_fail("missing case key", BASE_PPM, "module = ccm\n", "", "missing required key 'module'", 6);
    expect_mutation_fail("missing arm key", BASE_PPM, "path = media/off.ppm\n", "",
                         "missing required key 'path'", 19);
    expect_mutation_fail("missing roi key", BASE_PPM, "role = primary\n", "",
                         "missing required key 'role'", 33);
    expect_mutation_fail("unknown key manifest", BASE_PPM, "schema = 1\n", "schema = 1\nbogus = yes\n",
                         "unknown key 'bogus'", 3);
    expect_mutation_fail("unknown key case", BASE_PPM, "module = ccm\n", "module = ccm\nbogus = 1\n",
                         "unknown key 'bogus'", 8);
    expect_mutation_fail("unknown key arm", BASE_PPM, "format = ppm\n", "format = ppm\nbogus = 1\n",
                         "unknown key 'bogus'", 22);
    expect_mutation_fail("unknown key roi", BASE_PPM, "role = primary\n", "role = primary\nbogus = 1\n",
                         "unknown key 'bogus'", 39);
    expect_mutation_fail("duplicate manifest key", BASE_PPM, "schema = 1\n", "schema = 1\nschema = 1\n",
                         "duplicate key 'schema'", 3);
    expect_mutation_fail("duplicate arm key", BASE_PPM, "format = ppm\n", "format = ppm\nformat = ppm\n",
                         "duplicate key 'format'", 22);
    expect_mutation_fail("duplicate roi key", BASE_PPM, "role = primary\n", "role = primary\nrole = primary\n",
                         "duplicate key 'role'", 39);

    expect_mutation_fail("duplicate section", BASE_PPM, "role = primary\n",
                         "role = primary\n\n[manifest]\nschema = 1\n", "duplicate section", 40);
    expect_mutation_fail("duplicate roi section", BASE_PPM, "role = primary\n",
                         "role = primary\n\n[roi.chart]\nx = 0\n", "duplicate section", 40);

    /* Missing whole required sections. */
    {
        static const char *const CASE_BLOCK =
            "[case]\n"
            "module = ccm\n"
            "scene = base scene\n"
            "source_id = source/id v1\n"
            "source_frames = frame 0\n"
            "exposure_group = single\n"
            "arm_a_config = ccm=identity\n"
            "arm_b_config = ccm=candidate\n"
            "switch_confirmed = yes\n"
            "start_frame = 0\n"
            "frame_count = 1\n"
            "warmup_frames = 0\n"
            "\n";
        static const char *const ARM_B_BLOCK =
            "[arm_b]\n"
            "path = media/on.ppm\n"
            "format = ppm\n"
            "width = 4\n"
            "height = 2\n"
            "frames = 1\n"
            "\n";
        static const char *const ROI_BLOCK =
            "[roi.chart]\n"
            "x = 0\n"
            "y = 0\n"
            "width = 4\n"
            "height = 2\n"
            "role = primary\n";

        (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
        CHECK(replace_inplace(buf, sizeof(buf), CASE_BLOCK, ""));
        expect_fail_text("missing case section", buf, "missing required section [case]", 0);

        (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
        CHECK(replace_inplace(buf, sizeof(buf), ARM_B_BLOCK, ""));
        expect_fail_text("missing arm_b section", buf, "missing required section [arm_b]", 0);

        (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
        CHECK(replace_inplace(buf, sizeof(buf), ROI_BLOCK, ""));
        expect_fail_text("missing roi section", buf, "at least one [roi", 0);
    }

    /* Case ID charset and lengths. */
    expect_mutation_fail("case_id space", BASE_PPM, "base_case", "bad id", "case_id", 4);
    test_fill_repeat(needle, 63u, 'a');
    needle[63] = 'b';
    needle[64] = '\0';
    (void)snprintf(repl, sizeof(repl), "case_id = %s", needle);
    expect_mutation_fail("case_id too long", BASE_PPM, "case_id = base_case", repl, "case_id", 4);
    test_fill_repeat(repl, 64u, 's');
    (void)snprintf(needle, sizeof(needle), "scene = %s", repl);
    expect_mutation_fail("scene too long", BASE_PPM, "scene = base scene", needle, "scene", 8);
    test_fill_repeat(repl, 128u, 'i');
    (void)snprintf(needle, sizeof(needle), "source_id = %s", repl);
    expect_mutation_fail("source_id too long", BASE_PPM, "source_id = source/id v1", needle, "source_id", 9);
    test_fill_repeat(repl, 256u, 'c');
    (void)snprintf(needle, sizeof(needle), "arm_a_config = %s", repl);
    expect_mutation_fail("arm config too long", BASE_PPM, "arm_a_config = ccm=identity", needle, "arm_a_config",
                         12);
    (void)snprintf(needle, sizeof(needle), "warmup_frames = 0\ndescription = %s\n", repl);
    expect_mutation_fail("description too long", BASE_PPM, "warmup_frames = 0\n", needle, "description", 18);
    test_fill_repeat(repl, 1024u, 'p');
    (void)snprintf(needle, sizeof(needle), "path = %s", repl);
    expect_mutation_fail("raw path too long", BASE_PPM, "path = media/off.ppm", needle, "path", 20);
    {
        size_t tmp_len = strlen(ISP_EVAL_IO_MANIFEST_TMP);
        size_t raw_len;

        if (tmp_len < 1023u) {
            raw_len = 1023u - tmp_len;
            test_fill_repeat(repl, raw_len, 'q');
            (void)snprintf(needle, sizeof(needle), "path = %s", repl);
            expect_mutation_fail("resolved path too long", BASE_PPM, "path = media/off.ppm", needle, "path",
                                 20);
        }
    }

    /* Numeric limits and enums. */
    expect_mutation_fail("negative int", BASE_PPM, "start_frame = 0", "start_frame = -1", "start_frame", 15);
    expect_mutation_fail("non-digit int", BASE_PPM, "start_frame = 0", "start_frame = 1x", "start_frame", 15);
    expect_mutation_fail("plus int", BASE_PPM, "start_frame = 0", "start_frame = +1", "start_frame", 15);
    expect_mutation_fail("empty int", BASE_PPM, "start_frame = 0", "start_frame = ", "start_frame", 15);
    expect_mutation_fail("u32 overflow", BASE_PPM, "start_frame = 0", "start_frame = 4294967296", "start_frame",
                         15);
    expect_mutation_fail("huge u32 overflow", BASE_PPM, "start_frame = 0",
                         "start_frame = 999999999999999999999999999999", "start_frame", 15);
    expect_mutation_fail("frame_count zero", BASE_PPM, "frame_count = 1", "frame_count = 0", "frame_count", 16);
    expect_mutation_fail("warmup > start", BASE_PPM, "warmup_frames = 0", "warmup_frames = 1", "warmup_frames", 17);
    expect_mutation_fail("schema 2", BASE_PPM, "schema = 1", "schema = 2", "schema", 2);
    expect_mutation_fail("schema overflow", BASE_PPM, "schema = 1", "schema = 4294967296", "schema", 2);
    expect_mutation_fail("provenance case", BASE_PPM, "synthetic_selfcheck", "SYNTHETIC_SELFCHECK", "provenance",
                         3);
    expect_mutation_fail("provenance unknown", BASE_PPM, "synthetic_selfcheck", "simulated", "provenance", 3);
    expect_mutation_fail("module case", BASE_PPM, "module = ccm", "module = CCM", "module", 7);
    expect_mutation_fail("module unknown", BASE_PPM, "module = ccm", "module = sharp", "module", 7);
    expect_mutation_fail("switch true", BASE_PPM, "switch_confirmed = yes", "switch_confirmed = true",
                         "switch_confirmed", 14);
    expect_mutation_fail("format case", BASE_PPM, "format = ppm", "format = PPM", "format", 21);
    expect_mutation_fail("role case", BASE_PPM, "role = primary", "role = Primary", "role", 38);
    expect_mutation_fail("role unknown", BASE_PPM, "role = primary", "role = observer", "role", 38);
    expect_mutation_fail("roi width zero", BASE_PPM, "width = 4\nheight = 2\nrole = primary",
                         "width = 0\nheight = 2\nrole = primary", "width", 36);
    expect_mutation_fail("roi height zero", BASE_PPM, "height = 2\nrole = primary",
                         "height = 0\nrole = primary", "height", 37);
    expect_mutation_fail("roi int overflow", BASE_PPM, "x = 0", "x = 4294967296", "x", 34);

    /* PPM format rules. */
    expect_mutation_fail("ppm frames two", BASE_PPM, "frames = 1\n", "frames = 2\n", "ppm frames must be 1", 24);
    expect_mutation_fail("ppm frames zero", BASE_PPM, "frames = 1\n", "frames = 0\n", "frames must be >= 1", 24);
    expect_mutation_fail("ppm width zero", BASE_PPM, "width = 4\nheight = 2\nframes = 1\n",
                         "width = 0\nheight = 2\nframes = 1\n", "width", 22);
    expect_mutation_fail("ppm height zero", BASE_PPM, "height = 2\nframes = 1\n", "height = 0\nframes = 1\n",
                         "height", 23);
    expect_mutation_fail("ppm width overflow", BASE_PPM, "width = 4\nheight = 2\nframes = 1\n",
                         "width = 1431655766\nheight = 2\nframes = 1\n", "overflows stride", 22);
    expect_mutation_fail("ppm missing format", BASE_PPM, "format = ppm\n", "", "missing required key 'format'", 19);
    expect_mutation_fail("ppm missing frames", BASE_PPM, "frames = 1\n", "", "missing required key 'frames'", 19);
    expect_mutation_fail("ppm forbidden stride_y", BASE_PPM, "format = ppm\n", "format = ppm\nstride_y = 8\n",
                         "stride_y", 22);
    expect_mutation_fail("ppm forbidden stride_uv", BASE_PPM, "format = ppm\n", "format = ppm\nstride_uv = 8\n",
                         "stride_uv", 22);
    expect_mutation_fail("ppm forbidden range", BASE_PPM, "format = ppm\n", "format = ppm\nrange = full\n", "range",
                         22);
    expect_mutation_fail("ppm forbidden matrix", BASE_PPM, "format = ppm\n", "format = ppm\nmatrix = rgb\n",
                         "matrix", 22);
}

static void test_nv12_manifest_rules(void)
{
    char buf[8192];
    isp_eval_manifest m;
    isp_eval_error err;

    if (load_text_ok("base NV12", BASE_NV12, &m, &err)) {
        CHECK(m.module == ISP_EVAL_MODULE_3DNR);
        CHECK(m.start_frame == 1u && m.frame_count == 4u && m.warmup_frames == 1u);
        CHECK(m.arm_a.format == ISP_EVAL_PIX_NV12);
        CHECK(m.arm_a.width == 4u && m.arm_a.height == 4u && m.arm_a.frames == 6u);
        CHECK(m.arm_a.stride_y == 4u && m.arm_a.stride_uv == 6u);
        CHECK(m.arm_a.range == ISP_EVAL_RANGE_LIMITED && m.arm_a.matrix == ISP_EVAL_MATRIX_BT709);
        CHECK_CONTAINS(m.arm_a.path, "/media/off.nv12");
        CHECK_CONTAINS(m.arm_b.path, "/media/on.nv12");
        CHECK(m.roi_count == 2u);
        CHECK_STR_EQ(m.rois[0].name, "wall");
        CHECK(m.rois[0].role == ISP_EVAL_ROI_PRIMARY);
        CHECK_STR_EQ(m.rois[1].name, "moving");
        CHECK(m.rois[1].role == ISP_EVAL_ROI_GUARD);
    }

    expect_mutation_fail("nv12 missing stride_y", BASE_NV12, "stride_y = 4\n", "",
                         "missing required key 'stride_y'", 19);
    expect_mutation_fail("nv12 missing stride_uv", BASE_NV12, "stride_uv = 6\n", "",
                         "missing required key 'stride_uv'", 19);
    expect_mutation_fail("nv12 missing range", BASE_NV12, "range = limited\n", "",
                         "missing required key 'range'", 19);
    expect_mutation_fail("nv12 missing matrix", BASE_NV12, "matrix = bt709\n", "",
                         "missing required key 'matrix'", 19);
    expect_mutation_fail("nv12 odd width", BASE_NV12, "width = 4\n", "width = 3\n", "width must be even", 22);
    expect_mutation_fail("nv12 odd height", BASE_NV12, "height = 4\n", "height = 3\n", "height must be even", 23);
    expect_mutation_fail("nv12 width zero", BASE_NV12, "width = 4\n", "width = 0\n", "width", 22);
    expect_mutation_fail("nv12 height zero", BASE_NV12, "height = 4\n", "height = 0\n", "height", 23);
    expect_mutation_fail("nv12 frames zero", BASE_NV12, "frames = 6\n", "frames = 0\n", "frames", 24);
    expect_mutation_fail("nv12 stride_y small", BASE_NV12, "stride_y = 4\n", "stride_y = 2\n",
                         "stride_y must be >= width", 25);
    expect_mutation_fail("nv12 stride_uv small", BASE_NV12, "stride_uv = 6\n", "stride_uv = 2\n",
                         "stride_uv must be >= width and even", 26);
    expect_mutation_fail("nv12 stride_uv odd", BASE_NV12, "stride_uv = 6\n", "stride_uv = 5\n",
                         "stride_uv must be >= width and even", 26);
    expect_mutation_fail("nv12 matrix rgb", BASE_NV12, "matrix = bt709\n", "matrix = rgb\n", "bt601 or bt709", 28);
    expect_mutation_fail("nv12 range unknown", BASE_NV12, "range = limited\n", "range = video\n", "range", 27);
    expect_mutation_fail("nv12 matrix case", BASE_NV12, "matrix = bt709\n", "matrix = BT709\n", "matrix", 28);

    /* Frame size and total size overflow are rejected without wrapping. */
    (void)snprintf(buf, sizeof(buf), "%s", BASE_NV12);
    CHECK(replace_inplace(buf, sizeof(buf), "width = 4\n", "width = 4294967294\n"));
    CHECK(replace_inplace(buf, sizeof(buf), "height = 4\n", "height = 4294967294\n"));
    CHECK(replace_inplace(buf, sizeof(buf), "stride_y = 4\n", "stride_y = 4294967294\n"));
    CHECK(replace_inplace(buf, sizeof(buf), "stride_uv = 6\n", "stride_uv = 4294967294\n"));
    expect_fail_text("nv12 frame overflow", buf, "overflow", 25);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_NV12);
    CHECK(replace_inplace(buf, sizeof(buf), "width = 4\n", "width = 65536\n"));
    CHECK(replace_inplace(buf, sizeof(buf), "height = 4\n", "height = 65536\n"));
    CHECK(replace_inplace(buf, sizeof(buf), "stride_y = 4\n", "stride_y = 65536\n"));
    CHECK(replace_inplace(buf, sizeof(buf), "stride_uv = 6\n", "stride_uv = 65536\n"));
    CHECK(replace_inplace(buf, sizeof(buf), "frames = 6\n", "frames = 4294967295\n"));
    expect_fail_text("nv12 total overflow", buf, "overflow", 24);
}

static void test_roi_rules(void)
{
    char buf[8192];
    char sec[128];
    int i;
    isp_eval_manifest m;
    isp_eval_error err;

    /* Uppercase characters are legal in ROI names and preserved exactly. */
    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    CHECK(replace_inplace(buf, sizeof(buf), "[roi.chart]", "[roi.Chart_1-A]"));
    if (load_text_ok("uppercase roi name", buf, &m, &err)) {
        CHECK(m.roi_count == 1u);
        CHECK_STR_EQ(m.rois[0].name, "Chart_1-A");
    }

    /* Loader accepts numeric ROI coordinates; bounds are checked by pair reader. */
    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    CHECK(replace_inplace(buf, sizeof(buf), "x = 0\ny = 0\nwidth = 4\nheight = 2\nrole = primary",
                          "x = 100\ny = 0\nwidth = 4\nheight = 2\nrole = primary"));
    if (load_text_ok("roi out of frame accepted by loader", buf, &m, &err)) {
        CHECK(m.roi_count == 1u);
        CHECK(m.rois[0].x == 100u);
    }

    /* 16 ROIs load, 17 ROIs fail. */
    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    for (i = 0; i < 15; ++i) {
        (void)snprintf(sec, sizeof(sec),
                       "[roi.r%d]\nx = 0\ny = 0\nwidth = 1\nheight = 1\nrole = guard\n\n", i);
        append_section(buf, sizeof(buf), sec);
    }
    if (load_text_ok("16 rois", buf, &m, &err)) {
        CHECK(m.roi_count == 16u);
    }
    (void)snprintf(sec, sizeof(sec), "[roi.r15]\nx = 0\ny = 0\nwidth = 1\nheight = 1\nrole = guard\n\n");
    append_section(buf, sizeof(buf), sec);
    expect_fail_text("17 rois", buf, "too many", 0);
}

static void test_ref_rules(void)
{
    char buf[8192];
    isp_eval_manifest m;
    isp_eval_error err;

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), "[ref.dark]\nvalid = no\n");
    expect_fail_text("ref invalid missing reason", buf, "missing required key 'reason'", 39);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), "[ref.dark]\nvalid = no\nreason =   \n");
    expect_fail_text("ref invalid empty reason", buf, "reason must not be empty", 41);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), "[ref.dark]\nvalid = no\npath = x.ppm\nreason = r\n");
    expect_fail_text("ref invalid forbids source key", buf, "not allowed when valid = no", 41);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = no\nchart_cols = 2\nreason = chart missing\n");
    expect_fail_text("ref invalid forbids chart key", buf, "not allowed when valid = no", 41);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.dark]\nvalid = yes\npath = d.ppm\nformat = ppm\nwidth = 4\nheight = 2\nframes = 1\n"
                   "reason = nope\n");
    expect_fail_text("ref valid forbids reason", buf, "not allowed when valid = yes", 46);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), "[ref.dark]\nvalid = yes\npath = d.ppm\nformat = ppm\nwidth = 4\nheight = 2\n");
    expect_fail_text("ref valid missing source key", buf, "missing required key 'frames'", 39);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), "[ref.dark]\nvalid = maybe\n");
    expect_fail_text("ref valid enum", buf, "valid must be yes or no", 40);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), "[ref.foo]\nvalid = no\nreason = x\n");
    expect_fail_text("unknown ref kind", buf, "unknown section", 39);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf), "[ref.dark]\nvalid = no\nreason = x\n\n[ref.dark]\nvalid = no\nreason = y\n");
    expect_fail_text("duplicate ref section", buf, "duplicate section", 43);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = yes\npath = c.ppm\nformat = nv12\nwidth = 4\nheight = 4\nframes = 1\n"
                   "stride_y = 4\nstride_uv = 4\nrange = full\nmatrix = bt601\nchart_cols = 2\nchart_rows = 1\n"
                   "chart_inset = 0\n");
    expect_fail_text("color_chart requires ppm", buf, "format must be ppm", 42);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.full_color]\nvalid = yes\npath = f.ppm\nformat = nv12\nwidth = 4\nheight = 4\nframes = 1\n"
                   "stride_y = 4\nstride_uv = 4\nrange = full\nmatrix = bt601\n");
    expect_fail_text("full_color requires ppm", buf, "format must be ppm", 42);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = yes\npath = c.ppm\nformat = ppm\nwidth = 8\nheight = 4\nframes = 1\n"
                   "chart_cols = 2\nchart_rows = 1\n");
    expect_fail_text("color_chart missing inset", buf, "missing required key 'chart_inset'", 39);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = yes\npath = c.ppm\nformat = ppm\nwidth = 8\nheight = 4\nframes = 1\n"
                   "chart_cols = 0\nchart_rows = 1\nchart_inset = 0\n");
    expect_fail_text("chart_cols zero", buf, "chart_cols must be >= 1", 46);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = yes\npath = c.ppm\nformat = ppm\nwidth = 8\nheight = 4\nframes = 1\n"
                   "chart_cols = 2\nchart_rows = 0\nchart_inset = 0\n");
    expect_fail_text("chart_rows zero", buf, "chart_rows must be >= 1", 47);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = yes\npath = c.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n"
                   "chart_cols = 2\nchart_rows = 1\nchart_inset = 1\n");
    expect_fail_text("chart width inset boundary", buf, "width/chart_cols", 0);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = yes\npath = c.ppm\nformat = ppm\nwidth = 8\nheight = 2\nframes = 1\n"
                   "chart_cols = 2\nchart_rows = 1\nchart_inset = 1\n");
    expect_fail_text("chart height inset boundary", buf, "height/chart_rows", 0);

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.color_chart]\nvalid = yes\npath = c.ppm\nformat = ppm\nwidth = 8\nheight = 4\nframes = 1\n"
                   "chart_cols = 2\nchart_rows = 1\nchart_inset = 1\n");
    if (load_text_ok("chart grid valid", buf, &m, &err)) {
        CHECK(m.refs[ISP_EVAL_REF_COLOR_CHART].present);
        CHECK(m.refs[ISP_EVAL_REF_COLOR_CHART].valid);
        CHECK(m.refs[ISP_EVAL_REF_COLOR_CHART].chart_cols == 2u);
        CHECK(m.refs[ISP_EVAL_REF_COLOR_CHART].chart_rows == 1u);
        CHECK(m.refs[ISP_EVAL_REF_COLOR_CHART].chart_inset == 1u);
    }

    (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
    append_section(buf, sizeof(buf),
                   "[ref.dark]\nvalid = yes\npath = d.ppm\nformat = ppm\nwidth = 4\nheight = 2\nframes = 1\n"
                   "chart_cols = 1\n");
    expect_fail_text("chart key on non-chart ref", buf, "unknown key 'chart_cols'", 46);

    {
        char reason[300];
        char repl[340];

        test_fill_repeat(reason, 256u, 'r');
        (void)snprintf(repl, sizeof(repl), "[ref.dark]\nvalid = no\nreason = %s\n", reason);
        (void)snprintf(buf, sizeof(buf), "%s", BASE_PPM);
        append_section(buf, sizeof(buf), repl);
        expect_fail_text("ref reason too long", buf, "reason", 41);
    }
}

static void test_control_and_line_limits(void)
{
    char *insert;
    char big[16384];
    isp_eval_manifest m;
    isp_eval_error err;

    expect_mutation_fail("control char", BASE_PPM, "scene = base scene", "scene = bad\001value",
                         "control character", 8);
    expect_mutation_fail("lone CR", BASE_PPM, "schema = 1\n", "schema = 1\r", "control character", 2);
    expect_mutation_fail("DEL char", BASE_PPM, "schema = 1", "schema = 1\x7F", "control character", 2);
    expect_mutation_fail("invalid utf8", BASE_PPM, "scene = base scene", "scene = bad\xFF", "UTF-8", 8);
    expect_mutation_fail("C1 control", BASE_PPM, "scene = base scene", "scene = bad\xC2\x80", "control character",
                         8);

    /* Embedded NUL is a control character, not a string terminator. */
    (void)snprintf(big, sizeof(big), "%s", BASE_PPM);
    insert = strstr(big, "scene = base scene\n");
    CHECK(insert != NULL);
    if (insert != NULL) {
        size_t prefix = (size_t)(insert - big);
        size_t rest_len = strlen(insert + strlen("scene = base scene\n"));
        char payload[32];
        size_t plen;

        memcpy(payload, "scene = abc", 11u);
        payload[11] = '\0';
        memcpy(payload + 12, "def\n", 4u);
        plen = 16u;
        memcpy(big + prefix, payload, plen);
        memcpy(big + prefix + plen, insert + strlen("scene = base scene\n"), rest_len + 1u);
        expect_fail_bytes("embedded NUL", big, prefix + plen + rest_len, "control character", 8);
    }

    /* Lines longer than 2048 bytes are rejected; exactly 2048 is accepted. */
    big[0] = '#';
    memset(big + 1, 'a', 2049u);
    big[2050] = '\n';
    memcpy(big + 2051, BASE_PPM, strlen(BASE_PPM) + 1u);
    expect_fail_bytes("line over 2048", big, 2051u + strlen(BASE_PPM), "exceeds 2048 bytes", 1);

    big[0] = '#';
    memset(big + 1, 'a', 2047u);
    big[2048] = '\n';
    memcpy(big + 2049, BASE_PPM, strlen(BASE_PPM) + 1u);
    {
        char path[1024];

        write_load_path(path, sizeof(path));
        ++g_checks;
        if (!test_write_bytes(path, big, 2049u + strlen(BASE_PPM))) {
            ++g_failures;
            fprintf(stderr, "FAIL [line exactly 2048]: write failed\n");
        } else {
            isp_eval_error_clear(&err);
            if (isp_eval_manifest_load_file(path, &m, &err) != ISP_EVAL_OK) {
                ++g_failures;
                fprintf(stderr, "FAIL [line exactly 2048]: %s\n", err.message);
            } else {
                CHECK_STR_EQ(m.case_id, "base_case");
            }
        }
    }
}

static void test_load_errors(void)
{
    char path[1024];
    isp_eval_manifest m;
    isp_eval_manifest zero;
    isp_eval_error err;

    tmp_file(path, sizeof(path), "does_not_exist.ini");
    memset(&m, 0xAA, sizeof(m));
    memset(&zero, 0, sizeof(zero));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_manifest_load_file(path, &m, &err) == ISP_EVAL_ERR_IO);
    CHECK(memcmp(&m, &zero, sizeof(zero)) == 0);
    CHECK(err.message[0] != '\0');

    isp_eval_error_clear(&err);
    CHECK(isp_eval_manifest_load_file(NULL, &m, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_manifest_load_file(path, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
}

int main(void)
{
    test_valid_ppm_and_forms();
    test_valid_ccm_refs();
    test_manifest_failures();
    test_nv12_manifest_rules();
    test_roi_rules();
    test_ref_rules();
    test_control_and_line_limits();
    test_load_errors();

    if (g_failures != 0) {
        fprintf(stderr, "io manifest test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("io manifest test: %d checks passed\n", g_checks);
    return 0;
}
