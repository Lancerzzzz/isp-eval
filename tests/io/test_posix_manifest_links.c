#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include "test_io_util.h"

#include <sys/stat.h>
#include <unistd.h>

static void require(bool ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "POSIX manifest links: %s\n", what);
        exit(EXIT_FAILURE);
    }
}

static void write_ppm(const char *file, unsigned char sample)
{
    static const char header[] = "P6\n2 2\n255\n";
    unsigned char pixels[12];

    memset(pixels, sample, sizeof(pixels));
    require(test_write_parts(file, header, sizeof(header) - 1u, pixels, sizeof(pixels)), file);
}

static void write_manifest(const char *file, const char *id, const char *a, const char *b, const char *ref)
{
    char text[8192];
    int n = snprintf(text, sizeof(text),
                     "[manifest]\n"
                     "schema = 1\nprovenance = synthetic_selfcheck\ncase_id = %s\n"
                     "[case]\n"
                     "module = demosaic\nscene = path test\nsource_id = test\nsource_frames = frame 0\n"
                     "exposure_group = fixed\narm_a_config = off\narm_b_config = on\n"
                     "switch_confirmed = yes\nstart_frame = 0\nframe_count = 1\nwarmup_frames = 0\n"
                     "[arm_a]\npath = %s\nformat = ppm\nwidth = 2\nheight = 2\nframes = 1\n"
                     "[arm_b]\npath = %s\nformat = ppm\nwidth = 2\nheight = 2\nframes = 1\n"
                     "[ref.full_color]\nvalid = yes\npath = %s\nformat = ppm\nwidth = 2\nheight = 2\nframes = 1\n"
                     "[roi.chart]\nx = 0\ny = 0\nwidth = 2\nheight = 2\nrole = primary\n", id, a, b, ref);

    require(n > 0 && (size_t)n < sizeof(text) && test_write_text(file, text), file);
}

static void check_pixel(const isp_eval_source_spec *spec, int expected)
{
    isp_eval_source *source = NULL;
    isp_eval_frame_view frame;
    isp_eval_error err;
    isp_eval_status status = isp_eval_file_source_open(spec, &source, &err);

    if (expected < 0) {
        CHECK(status == ISP_EVAL_ERR_IO && source == NULL);
    } else {
        CHECK(status == ISP_EVAL_OK && source != NULL);
        if (source != NULL) {
            status = isp_eval_source_next(source, &frame, &err);
            CHECK(status == ISP_EVAL_OK && frame.data[0][0] == (unsigned char)expected);
        }
    }
    isp_eval_source_close(source);
}

static void check_case(const char *path, int a, int b, int ref)
{
    isp_eval_manifest m;
    isp_eval_error err;
    const isp_eval_ref_spec *reference = &m.refs[ISP_EVAL_REF_FULL_COLOR];

    require(chdir("elsewhere") == 0, "could not enter manifest caller's CWD");
    if (isp_eval_manifest_load_file(path, &m, &err) != ISP_EVAL_OK) {
        fprintf(stderr, "load %s: %s\n", path, err.message);
        CHECK(false);
    } else {
        CHECK_STR_EQ(m.case_id, "target");
        CHECK(reference->present && reference->valid);
        require(chdir("../review") == 0, "could not change CWD after loading");
        check_pixel(&m.arm_a, a);
        check_pixel(&m.arm_b, b);
        check_pixel(&reference->source, ref);
        require(chdir("../elsewhere") == 0, "could not return to caller's CWD");
    }
    require(chdir("..") == 0, "could not return to fixture root");
}

int main(void)
{
    char tmp[] = "manifest-links-XXXXXX";
    char abspath[ISP_EVAL_PATH_MAX];
    char absolute_a[ISP_EVAL_PATH_MAX];
    char absolute_ref[ISP_EVAL_PATH_MAX];
    char *start = realpath(".", NULL);
    char *base;

    require(start != NULL, "could not resolve build directory");
    require(mkdtemp(tmp) != NULL && chdir(tmp) == 0, "could not create fixture");
    base = realpath(".", NULL);
    require(base != NULL && strlen(base) + sizeof("/review/link/../case.ini") < sizeof(abspath),
            "fixture path too long");
    require(mkdir("review", 0700) == 0 && mkdir("review/sub", 0700) == 0 && mkdir("real", 0700) == 0 &&
                mkdir("real/sub", 0700) == 0 && mkdir("elsewhere", 0700) == 0, "could not make case directories");
    require(symlink("../real/sub", "review/link") == 0 && symlink("../review/sub", "real/through") == 0 &&
                symlink("sub", "review/through") == 0 &&
                symlink("../real/case.ini", "review/entry.ini") == 0, "could not create real POSIX symlinks");
    write_ppm("real/a.ppm", 11u);
    write_ppm("real/b.ppm", 13u);
    write_ppm("real/ref.ppm", 17u);
    write_ppm("review/a.ppm", 22u);
    write_ppm("review/b.ppm", 24u);
    write_ppm("review/ref.ppm", 28u);
    write_manifest("real/case.ini", "target", "a.ppm", "through/../b.ppm", "ref.ppm");
    write_manifest("review/case.ini", "decoy", "a.ppm", "b.ppm", "ref.ppm");
    write_manifest("real/missing.ini", "target", "absent/../a.ppm", "a.ppm/../b.ppm", "ref.ppm");
    test_join_path(absolute_a, sizeof(absolute_a), base, "review/link/../a.ppm");
    test_join_path(absolute_ref, sizeof(absolute_ref), base, "review/link/../ref.ppm");
    write_manifest("review/absolute.ini", "target", absolute_a, "b.ppm", absolute_ref);

    /* Two plausible file sets: verify actual bytes in both arms and the reference. */
    check_case("../review/link/../case.ini", 11, 24, 17);
    test_join_path(abspath, sizeof(abspath), base, "review/link/../case.ini");
    check_case(abspath, 11, 24, 17);
    check_case("../review/entry.ini", 22, 24, 28);
    check_case("../review/absolute.ini", 11, 24, 17);
    check_case("../real/missing.ini", -1, -1, 17);
    {
        isp_eval_manifest m;
        isp_eval_error err;
        CHECK(isp_eval_manifest_load_file("review/absent/../case.ini", &m, &err) == ISP_EVAL_ERR_IO);
        CHECK(isp_eval_manifest_load_file("review/a.ppm/../case.ini", &m, &err) == ISP_EVAL_ERR_IO);
    }

    require(chdir(start) == 0, "could not leave fixture directory");
    free(base);
    free(start);
    /* CMake owns this binary test directory; leave unique fixtures on failure for diagnostics. */
    if (g_failures == 0) {
        const char *const files[] = {"review/link", "real/through", "review/through", "review/entry.ini",
                                     "real/a.ppm", "real/b.ppm", "real/ref.ppm", "review/a.ppm", "review/b.ppm",
                                     "review/ref.ppm", "real/case.ini", "review/case.ini", "real/missing.ini",
                                     "review/absolute.ini"};
        const char *const directories[] = {"review/sub", "real/sub", "real", "review", "elsewhere"};
        size_t i;
        for (i = 0u; i < sizeof(files) / sizeof(files[0]); ++i) {
            test_join_path(abspath, sizeof(abspath), tmp, files[i]);
            require(unlink(abspath) == 0, abspath);
        }
        for (i = 0u; i < sizeof(directories) / sizeof(directories[0]); ++i) {
            test_join_path(abspath, sizeof(abspath), tmp, directories[i]);
            require(rmdir(abspath) == 0, abspath);
        }
        require(rmdir(tmp) == 0, tmp);
    }
    printf("POSIX manifest links: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
