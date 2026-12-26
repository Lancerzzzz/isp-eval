/*
 * End-to-end CLI regression for the shared v0.4 target-reference identity
 * check. Exercises the real isp_eval executable with real generated files:
 *  - valid B hitting the target (positive cases) is not rejected;
 *  - full-frame target pixel-identical to arm A (including padded NV12
 *    strides and declared conversion) is rejected as unverified;
 *  - a highly similar target differing in one pixel is not rejected as
 *    self-reference;
 *  - color_chart full-image target reuse is rejected;
 *  - temporal target reuse at the first scoring frame (after warmup) reports
 *    the absolute start_frame index, while a target matching only warmup
 *    frames does not trigger the scoring-frame self-reference rejection;
 *  - old modules/generators continue to work unchanged.
 */
#include "isp_eval/frame.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <process.h>
#define TEST_MKDIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define TEST_MKDIR(path) mkdir((path), 0755)
#endif

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                            \
    } while (0)

#define WORK_DIR "cli_v04_identity_work"
#define WORK_SAMPLES WORK_DIR "/samples"
#define WORK_OLD WORK_DIR "/old_samples"

static int normalize_system_status(int raw)
{
#if defined(_WIN32)
    return raw;
#else
    if (raw == -1) {
        return -1;
    }
    if (WIFEXITED(raw)) {
        return WEXITSTATUS(raw);
    }
    return -1;
#endif
}

static int run_cmd(const char *command)
{
    int raw = system(command);
    return normalize_system_status(raw);
}

static void cleanup_work_dir(void)
{
#if defined(_WIN32)
    (void)run_cmd("if exist \"" WORK_DIR "\" rmdir /s /q \"" WORK_DIR "\"");
#else
    (void)run_cmd("rm -rf \"" WORK_DIR "\"");
#endif
}

static bool file_exists(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }
    (void)fclose(fp);
    return true;
}

static bool read_bytes(const char *path, uint8_t **out, size_t *out_size)
{
    FILE *fp = fopen(path, "rb");
    long len;
    uint8_t *buf;

    *out = NULL;
    *out_size = 0u;
    if (fp == NULL) {
        return false;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        (void)fclose(fp);
        return false;
    }
    len = ftell(fp);
    if (len < 0) {
        (void)fclose(fp);
        return false;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        (void)fclose(fp);
        return false;
    }
    buf = (uint8_t *)malloc((size_t)len + 1u);
    if (buf == NULL) {
        (void)fclose(fp);
        return false;
    }
    if (len > 0 && fread(buf, 1, (size_t)len, fp) != (size_t)len) {
        free(buf);
        (void)fclose(fp);
        return false;
    }
    buf[len] = 0u;
    (void)fclose(fp);
    *out = buf;
    *out_size = (size_t)len;
    return true;
}

static bool write_bytes(const char *path, const uint8_t *data, size_t size)
{
    FILE *fp = fopen(path, "wb");
    bool ok;

    if (fp == NULL) {
        return false;
    }
    ok = (size == 0u) || (fwrite(data, 1, size, fp) == size);
    if (fclose(fp) != 0) {
        ok = false;
    }
    return ok;
}

static bool copy_file(const char *src, const char *dst)
{
    uint8_t *data;
    size_t size;
    bool ok;

    if (!read_bytes(src, &data, &size)) {
        return false;
    }
    ok = write_bytes(dst, data, size);
    free(data);
    return ok;
}

static bool read_text(const char *path, char *buf, size_t cap)
{
    uint8_t *data;
    size_t size;

    if (cap == 0u || !read_bytes(path, &data, &size)) {
        return false;
    }
    if (size + 1u > cap) {
        free(data);
        return false;
    }
    memcpy(buf, data, size + 1u);
    free(data);
    return true;
}

static bool write_text(const char *path, const char *text)
{
    return write_bytes(path, (const uint8_t *)text, strlen(text));
}

static bool manifest_get_value(const char *text, const char *section, const char *key, char *out, size_t out_cap)
{
    const char *p = text;
    char current[96] = "";

    out[0] = '\0';
    while (*p != '\0') {
        const char *eol = strchr(p, '\n');
        size_t len = eol != NULL ? (size_t)(eol - p) : strlen(p);
        char line[512];
        char lkey[128];

        if (len >= sizeof(line)) {
            len = sizeof(line) - 1u;
        }
        memcpy(line, p, len);
        line[len] = '\0';
        while (len > 0u && (line[len - 1u] == '\r' || line[len - 1u] == ' ' || line[len - 1u] == '\t')) {
            line[--len] = '\0';
        }
        if (line[0] == '[') {
            const char *close = strchr(line, ']');
            if (close != NULL) {
                size_t slen = (size_t)(close - line - 1);
                if (slen < sizeof(current)) {
                    memcpy(current, line + 1, slen);
                    current[slen] = '\0';
                }
            }
        } else if (strcmp(current, section) == 0) {
            const char *eq = strchr(line, '=');
            if (eq != NULL) {
                size_t klen = (size_t)(eq - line);
                const char *v = eq + 1;
                const char *end;
                while (klen > 0u && (line[klen - 1u] == ' ' || line[klen - 1u] == '\t')) {
                    --klen;
                }
                if (klen < sizeof(lkey)) {
                    memcpy(lkey, line, klen);
                    lkey[klen] = '\0';
                    while (*v == ' ' || *v == '\t') {
                        ++v;
                    }
                    end = v + strlen(v);
                    while (end > v && (end[-1] == ' ' || end[-1] == '\t')) {
                        --end;
                    }
                    if (strcmp(lkey, key) == 0) {
                        size_t vlen = (size_t)(end - v);
                        if (vlen + 1u > out_cap) {
                            return false;
                        }
                        memcpy(out, v, vlen);
                        out[vlen] = '\0';
                        return true;
                    }
                }
            }
        }
        if (eol == NULL) {
            break;
        }
        p = eol + 1;
    }
    return false;
}

static bool manifest_set_value(char *text, size_t cap, const char *section, const char *key, const char *value)
{
    char out[16384];
    size_t used = 0u;
    const char *p = text;
    char current[96] = "";
    bool replaced = false;

    out[0] = '\0';
    while (*p != '\0') {
        const char *eol = strchr(p, '\n');
        size_t len = eol != NULL ? (size_t)(eol - p) : strlen(p);
        char line[512];
        char raw[512];
        int n;

        if (len >= sizeof(line)) {
            len = sizeof(line) - 1u;
        }
        memcpy(raw, p, len);
        raw[len] = '\0';
        memcpy(line, raw, len + 1u);
        while (len > 0u && (line[len - 1u] == '\r' || line[len - 1u] == ' ' || line[len - 1u] == '\t')) {
            line[--len] = '\0';
        }
        if (line[0] == '[') {
            const char *close = strchr(line, ']');
            if (close != NULL) {
                size_t slen = (size_t)(close - line - 1);
                if (slen < sizeof(current)) {
                    memcpy(current, line + 1, slen);
                    current[slen] = '\0';
                }
            }
            n = snprintf(out + used, cap - used, "%s\n", raw);
        } else if (strcmp(current, section) == 0 && strchr(line, '=') != NULL) {
            const char *eq = strchr(line, '=');
            size_t klen = (size_t)(eq - line);
            while (klen > 0u && (line[klen - 1u] == ' ' || line[klen - 1u] == '\t')) {
                --klen;
            }
            if (klen == strlen(key) && strncmp(line, key, klen) == 0) {
                n = snprintf(out + used, cap - used, "%s = %s\n", key, value);
                replaced = true;
            } else {
                n = snprintf(out + used, cap - used, "%s\n", raw);
            }
        } else {
            n = snprintf(out + used, cap - used, "%s\n", raw);
        }
        if (n < 0 || (size_t)n >= cap - used) {
            return false;
        }
        used += (size_t)n;
        if (eol == NULL) {
            break;
        }
        p = eol + 1;
    }
    if (!replaced || used + 1u > cap) {
        return false;
    }
    memcpy(text, out, used + 1u);
    return true;
}

static bool decode_nv12_frame(const char *path, uint32_t frame_index, uint32_t width, uint32_t height,
                              uint32_t stride_y, uint32_t stride_uv, isp_eval_yuv_range range,
                              isp_eval_yuv_matrix matrix, uint8_t *rgb_out)
{
    uint8_t *data;
    size_t size;
    size_t frame_bytes = (size_t)stride_y * height + (size_t)stride_uv * (height / 2u);
    isp_eval_frame_view view;
    isp_eval_error err;
    isp_eval_status status;
    bool ok = false;

    if (!read_bytes(path, &data, &size)) {
        return false;
    }
    if ((uint64_t)(frame_index + 1u) * (uint64_t)frame_bytes <= (uint64_t)size) {
        const uint8_t *frame_data = data + (size_t)frame_index * frame_bytes;
        memset(&view, 0, sizeof(view));
        view.format = ISP_EVAL_PIX_NV12;
        view.width = width;
        view.height = height;
        view.data[0] = frame_data;
        view.data[1] = frame_data + (size_t)stride_y * height;
        view.stride[0] = stride_y;
        view.stride[1] = stride_uv;
        view.range = range;
        view.matrix = matrix;
        isp_eval_error_clear(&err);
        status = isp_eval_frame_to_rgb8(&view, 0u, 0u, width, height, rgb_out, width * 3u, &err);
        ok = status == ISP_EVAL_OK;
    }
    free(data);
    return ok;
}

static bool write_ppm(const char *path, uint32_t width, uint32_t height, const uint8_t *rgb)
{
    char header[64];
    int hlen = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)width, (unsigned)height);
    size_t total = (size_t)width * height * 3u;
    uint8_t *data;
    bool ok;

    if (hlen <= 0 || (size_t)hlen >= sizeof(header)) {
        return false;
    }
    data = (uint8_t *)malloc((size_t)hlen + total);
    if (data == NULL) {
        return false;
    }
    memcpy(data, header, (size_t)hlen);
    memcpy(data + hlen, rgb, total);
    ok = write_bytes(path, data, (size_t)hlen + total);
    free(data);
    return ok;
}

static bool copy_case(const char *case_id, const char *dst_name)
{
    static const char *const media_files[] = {
        "off.nv12", "on.nv12", "full_color_ref.ppm", "color_chart_ref.ppm", "dark_ref.ppm", "bright_ref.ppm"};
    char src[512];
    char dst[512];
    char path[512];
    char media[512];
    size_t i;
    bool ok;

    (void)snprintf(src, sizeof(src), WORK_SAMPLES "/%s", case_id);
    (void)snprintf(dst, sizeof(dst), WORK_DIR "/%s", dst_name);
    (void)snprintf(media, sizeof(media), "%s/media", dst);
    (void)TEST_MKDIR(dst);
    (void)TEST_MKDIR(media);
    (void)snprintf(path, sizeof(path), "%s/manifest.ini", src);
    (void)snprintf(media, sizeof(media), "%s/media", src);
    {
        char dst_manifest[512];
        char dst_media[512];
        (void)snprintf(dst_manifest, sizeof(dst_manifest), "%s/manifest.ini", dst);
        (void)snprintf(dst_media, sizeof(dst_media), "%s/media", dst);
        ok = copy_file(path, dst_manifest);
        for (i = 0u; ok && i < sizeof(media_files) / sizeof(media_files[0]); ++i) {
            char sfile[512];
            char dfile[512];
            (void)snprintf(sfile, sizeof(sfile), "%s/%s", media, media_files[i]);
            (void)snprintf(dfile, sizeof(dfile), "%s/%s", dst_media, media_files[i]);
            if (file_exists(sfile)) {
                ok = copy_file(sfile, dfile);
            }
        }
    }
    return ok;
}

static bool run_cli_json(const char *cli, const char *manifest, const char *out_dir)
{
    char command[2048];
#if defined(_WIN32)
    int n = snprintf(command, sizeof(command), "\"\"%s\" run --manifest \"%s\" --out \"%s\"\"", cli, manifest,
                     out_dir);
#else
    int n = snprintf(command, sizeof(command), "\"%s\" run --manifest \"%s\" --out \"%s\"", cli, manifest, out_dir);
#endif
    if (n <= 0 || (size_t)n >= sizeof(command)) {
        return false;
    }
    return run_cmd(command) == 0;
}

static bool read_summary(const char *case_dir, char *buf, size_t cap)
{
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/summary.txt", case_dir);
    return read_text(path, buf, cap);
}

int main(int argc, char **argv)
{
    const char *cli;
    const char *synth_render;
    const char *synth_old;
    char command[2048];
    char summary[32768];
    int n;

    if (argc != 4) {
        fprintf(stderr, "usage: %s <isp_eval> <isp_eval_synth_render> <isp_eval_synth>\n",
                (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    cli = argv[1];
    synth_render = argv[2];
    synth_old = argv[3];
    cleanup_work_dir();
    CHECK(TEST_MKDIR(WORK_DIR) == 0);

#if defined(_WIN32)
    n = snprintf(command, sizeof(command), "\"\"%s\" --out \"%s\"\"", synth_render, WORK_SAMPLES);
#else
    n = snprintf(command, sizeof(command), "\"%s\" --out \"%s\"", synth_render, WORK_SAMPLES);
#endif
    CHECK(n > 0 && (size_t)n < sizeof(command));
    CHECK(run_cmd(command) == 0);
    CHECK(file_exists(WORK_SAMPLES "/synthetic_color_transform/manifest.ini"));
    CHECK(file_exists(WORK_SAMPLES "/synthetic_temperature_compensation/manifest.ini"));
    CHECK(file_exists(WORK_SAMPLES "/synthetic_hsv/manifest.ini"));

    /* 1. Valid B hitting target (positive samples) must remain improved/clean. */
    {
        char outdir[512];
        char manifest[512];
        (void)snprintf(manifest, sizeof(manifest), "%s/synthetic_color_transform/manifest.ini", WORK_SAMPLES);
        (void)snprintf(outdir, sizeof(outdir), "%s/report_positive_target", WORK_DIR);
        CHECK(run_cli_json(cli, manifest, outdir));
        CHECK(read_summary(outdir, summary, sizeof(summary)));
        CHECK(strstr(summary, "verdict: improved\n") != NULL);
        CHECK(strstr(summary, "side_effect: clean\n") != NULL);
        (void)snprintf(manifest, sizeof(manifest), "%s/synthetic_hsv/manifest.ini", WORK_SAMPLES);
        (void)snprintf(outdir, sizeof(outdir), "%s/report_positive_chart", WORK_DIR);
        CHECK(run_cli_json(cli, manifest, outdir));
        CHECK(read_summary(outdir, summary, sizeof(summary)));
        CHECK(strstr(summary, "verdict: improved\n") != NULL);
    }

    /* 2. Full-frame self-proof with padded NV12 strides (declared limited BT.709). */
    {
        char case_dir[512];
        char manifest_path[512];
        char off_path[512];
        char on_path[512];
        char ref_rel[256];
        char ref_path[512];
        char out_dir[512];
        char manifest_text[16384];
        uint8_t *off_data = NULL;
        uint8_t *on_data = NULL;
        size_t off_size = 0u;
        size_t on_size = 0u;
        uint8_t rgb[96u * 64u * 3u];
        uint8_t *pad_off;
        uint8_t *pad_on;
        size_t compact_frame = 96u * 64u + 96u * 32u;
        size_t padded_frame = 112u * 64u + 112u * 32u;
        uint32_t y;
        bool ok = true;

        CHECK(copy_case("synthetic_color_transform", "case_pad"));
        (void)snprintf(case_dir, sizeof(case_dir), "%s/case_pad", WORK_DIR);
        (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
        (void)snprintf(off_path, sizeof(off_path), "%s/media/off.nv12", case_dir);
        (void)snprintf(on_path, sizeof(on_path), "%s/media/on.nv12", case_dir);
        ok = read_bytes(off_path, &off_data, &off_size) && read_bytes(on_path, &on_data, &on_size);
        CHECK(ok && off_size == compact_frame && on_size == compact_frame);
        if (ok) {
            pad_off = (uint8_t *)malloc(padded_frame);
            pad_on = (uint8_t *)malloc(padded_frame);
            CHECK(pad_off != NULL && pad_on != NULL);
            if (pad_off != NULL && pad_on != NULL) {
                memset(pad_off, 0x5A, padded_frame);
                memset(pad_on, 0x5A, padded_frame);
                for (y = 0u; y < 64u; ++y) {
                    memcpy(pad_off + (size_t)y * 112u, off_data + (size_t)y * 96u, 96u);
                    memcpy(pad_on + (size_t)y * 112u, on_data + (size_t)y * 96u, 96u);
                }
                for (y = 0u; y < 32u; ++y) {
                    memcpy(pad_off + (size_t)112u * 64u + (size_t)y * 112u,
                           off_data + (size_t)96u * 64u + (size_t)y * 96u, 96u);
                    memcpy(pad_on + (size_t)112u * 64u + (size_t)y * 112u,
                           on_data + (size_t)96u * 64u + (size_t)y * 96u, 96u);
                }
                CHECK(write_bytes(off_path, pad_off, padded_frame));
                CHECK(write_bytes(on_path, pad_on, padded_frame));
                CHECK(read_text(manifest_path, manifest_text, sizeof(manifest_text)));
                CHECK(manifest_set_value(manifest_text, sizeof(manifest_text), "arm_a", "stride_y", "112"));
                CHECK(manifest_set_value(manifest_text, sizeof(manifest_text), "arm_a", "stride_uv", "112"));
                CHECK(manifest_set_value(manifest_text, sizeof(manifest_text), "arm_b", "stride_y", "112"));
                CHECK(manifest_set_value(manifest_text, sizeof(manifest_text), "arm_b", "stride_uv", "112"));
                CHECK(write_text(manifest_path, manifest_text));
                CHECK(manifest_get_value(manifest_text, "ref.full_color", "path", ref_rel, sizeof(ref_rel)));
                (void)snprintf(ref_path, sizeof(ref_path), "%s/%s", case_dir, ref_rel);
                CHECK(decode_nv12_frame(off_path, 0u, 96u, 64u, 112u, 112u, ISP_EVAL_RANGE_LIMITED,
                                        ISP_EVAL_MATRIX_BT709, rgb));
                CHECK(write_ppm(ref_path, 96u, 64u, rgb));
                (void)snprintf(out_dir, sizeof(out_dir), "%s/report_pad_self", WORK_DIR);
                CHECK(run_cli_json(cli, manifest_path, out_dir));
                CHECK(read_summary(out_dir, summary, sizeof(summary)));
                CHECK(strstr(summary, "verdict: unverified\n") != NULL);
                CHECK(strstr(summary, "verdict_reason: reference_equals_input:full_color:frame=0\n") != NULL);
                CHECK(strstr(summary, "side_effect: unmeasured\n") != NULL);
                CHECK(strstr(summary, "valid=true") == NULL);
            }
            free(pad_off);
            free(pad_on);
        }
        free(off_data);
        free(on_data);
    }

    /* 3. Highly similar but different target (one pixel channel differs) is not
     * rejected as self-reference and still produces valid metrics. */
    {
        char case_dir[512];
        char manifest_path[512];
        char off_path[512];
        char ref_path[512];
        char out_dir[512];
        char ref_rel[256];
        char manifest_text[16384];
        uint8_t rgb[96u * 64u * 3u];

        CHECK(copy_case("synthetic_color_transform", "case_near"));
        (void)snprintf(case_dir, sizeof(case_dir), "%s/case_near", WORK_DIR);
        (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
        (void)snprintf(off_path, sizeof(off_path), "%s/media/off.nv12", case_dir);
        CHECK(read_text(manifest_path, manifest_text, sizeof(manifest_text)));
        CHECK(manifest_get_value(manifest_text, "ref.full_color", "path", ref_rel, sizeof(ref_rel)));
        (void)snprintf(ref_path, sizeof(ref_path), "%s/%s", case_dir, ref_rel);
        CHECK(decode_nv12_frame(off_path, 0u, 96u, 64u, 96u, 96u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                rgb));
        rgb[5u] = (uint8_t)(rgb[5u] == 255u ? 254u : rgb[5u] + 1u);
        CHECK(write_ppm(ref_path, 96u, 64u, rgb));
        (void)snprintf(out_dir, sizeof(out_dir), "%s/report_near_reference", WORK_DIR);
        CHECK(run_cli_json(cli, manifest_path, out_dir));
        CHECK(read_summary(out_dir, summary, sizeof(summary)));
        CHECK(strstr(summary, "reference_equals_input") == NULL);
        CHECK(strstr(summary, "verdict: unverified\n") == NULL);
        CHECK(strstr(summary, "valid=true") != NULL);
    }

    /* 4. Chart full-image target reuse is rejected as unverified. */
    {
        char case_dir[512];
        char manifest_path[512];
        char off_path[512];
        char ref_path[512];
        char out_dir[512];
        char ref_rel[256];
        char manifest_text[16384];
        uint8_t rgb[96u * 64u * 3u];

        CHECK(copy_case("synthetic_hsv", "case_chart"));
        (void)snprintf(case_dir, sizeof(case_dir), "%s/case_chart", WORK_DIR);
        (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
        (void)snprintf(off_path, sizeof(off_path), "%s/media/off.nv12", case_dir);
        CHECK(read_text(manifest_path, manifest_text, sizeof(manifest_text)));
        CHECK(manifest_get_value(manifest_text, "ref.color_chart", "path", ref_rel, sizeof(ref_rel)));
        (void)snprintf(ref_path, sizeof(ref_path), "%s/%s", case_dir, ref_rel);
        CHECK(decode_nv12_frame(off_path, 0u, 96u, 64u, 96u, 96u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                rgb));
        CHECK(write_ppm(ref_path, 96u, 64u, rgb));
        (void)snprintf(out_dir, sizeof(out_dir), "%s/report_chart_full_self", WORK_DIR);
        CHECK(run_cli_json(cli, manifest_path, out_dir));
        CHECK(read_summary(out_dir, summary, sizeof(summary)));
        CHECK(strstr(summary, "verdict: unverified\n") != NULL);
        CHECK(strstr(summary, "reference_equals_input:color_chart") != NULL);
        CHECK(strstr(summary, "side_effect: unmeasured\n") != NULL);
    }

    /* 5. Temporal scoring start frame (after warmup) self-proof reports the
     * absolute frame index; warmup-only identity does not trigger it. */
    {
        char case_dir[512];
        char manifest_path[512];
        char off_path[512];
        char ref_path[512];
        char out_dir[512];
        char ref_rel[256];
        char manifest_text[16384];
        uint8_t rgb[96u * 64u * 3u];

        CHECK(copy_case("synthetic_temperature_compensation", "case_temp_start"));
        (void)snprintf(case_dir, sizeof(case_dir), "%s/case_temp_start", WORK_DIR);
        (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
        (void)snprintf(off_path, sizeof(off_path), "%s/media/off.nv12", case_dir);
        CHECK(read_text(manifest_path, manifest_text, sizeof(manifest_text)));
        CHECK(manifest_get_value(manifest_text, "ref.full_color", "path", ref_rel, sizeof(ref_rel)));
        (void)snprintf(ref_path, sizeof(ref_path), "%s/%s", case_dir, ref_rel);
        CHECK(decode_nv12_frame(off_path, 2u, 96u, 64u, 96u, 96u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                rgb));
        CHECK(write_ppm(ref_path, 96u, 64u, rgb));
        (void)snprintf(out_dir, sizeof(out_dir), "%s/report_temp_start_self", WORK_DIR);
        CHECK(run_cli_json(cli, manifest_path, out_dir));
        CHECK(read_summary(out_dir, summary, sizeof(summary)));
        CHECK(strstr(summary, "verdict: unverified\n") != NULL);
        CHECK(strstr(summary, "reference_equals_input:full_color:frame=2\n") != NULL);
        CHECK(strstr(summary, "side_effect: unmeasured\n") != NULL);

        /* Warmup-only identical target (frame 0) is not a scoring frame. */
        CHECK(copy_case("synthetic_temperature_compensation", "case_temp_warm"));
        (void)snprintf(case_dir, sizeof(case_dir), "%s/case_temp_warm", WORK_DIR);
        (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
        (void)snprintf(off_path, sizeof(off_path), "%s/media/off.nv12", case_dir);
        CHECK(read_text(manifest_path, manifest_text, sizeof(manifest_text)));
        CHECK(manifest_get_value(manifest_text, "ref.full_color", "path", ref_rel, sizeof(ref_rel)));
        (void)snprintf(ref_path, sizeof(ref_path), "%s/%s", case_dir, ref_rel);
        CHECK(decode_nv12_frame(off_path, 0u, 96u, 64u, 96u, 96u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                rgb));
        CHECK(write_ppm(ref_path, 96u, 64u, rgb));
        (void)snprintf(out_dir, sizeof(out_dir), "%s/report_temp_warm_only", WORK_DIR);
        CHECK(run_cli_json(cli, manifest_path, out_dir));
        CHECK(read_summary(out_dir, summary, sizeof(summary)));
        CHECK(strstr(summary, "reference_equals_input") == NULL);
    }

    /* 6. Old module path/generator remains unaffected by the new v0.4 check. */
    {
        char manifest[512];
        char outdir[512];
#if defined(_WIN32)
        n = snprintf(command, sizeof(command), "\"\"%s\" --out \"%s\"\"", synth_old, WORK_OLD);
#else
        n = snprintf(command, sizeof(command), "\"%s\" --out \"%s\"", synth_old, WORK_OLD);
#endif
        CHECK(n > 0 && (size_t)n < sizeof(command));
        CHECK(run_cmd(command) == 0);
        (void)snprintf(manifest, sizeof(manifest), "%s/synthetic_ccm/manifest.ini", WORK_OLD);
        (void)snprintf(outdir, sizeof(outdir), "%s/report_old_ccm", WORK_DIR);
        CHECK(run_cli_json(cli, manifest, outdir));
        CHECK(read_summary(outdir, summary, sizeof(summary)));
        CHECK(strstr(summary, "module: ccm\n") != NULL);
        CHECK(strstr(summary, "verdict: improved\n") != NULL);
    }

    if (g_failures != 0) {
        fprintf(stderr, "cli v0.4 identity test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("cli v0.4 identity test: %d checks passed\n", g_checks);
    return 0;
}
