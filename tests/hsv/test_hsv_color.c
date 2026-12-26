/*
 * HSV colour math unit tests (pure C11, no external assets).
 *
 * Covers RGB8 -> HSV conversion, chroma, circular hue distance across the
 * 0/360 seam, low-chroma behaviour and clamping.
 */
#include "hsv_color.h"

#include <stdio.h>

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

static double t_abs(double v)
{
    return v < 0.0 ? -v : v;
}

#define CHECK_NEAR(actual, expected, tol)                                                            \
    do {                                                                                             \
        double a_ = (double)(actual);                                                                \
        double e_ = (double)(expected);                                                              \
        double t_ = (double)(tol);                                                                   \
        ++g_checks;                                                                                  \
        if (!(t_abs(a_ - e_) <= t_)) {                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s = %.12f, expected %.12f +/- %.12f\n", __FILE__, __LINE__, \
                    #actual, a_, e_, t_);                                                           \
        }                                                                                            \
    } while (0)

static void test_primaries(void)
{
    hsv_color_value c;

    isp_eval_hsv_rgb8_to_hsv(0.0, 0.0, 0.0, &c);
    CHECK_NEAR(c.h, 0.0, 1e-12);
    CHECK_NEAR(c.s, 0.0, 1e-12);
    CHECK_NEAR(c.v, 0.0, 1e-12);
    CHECK_NEAR(c.c, 0.0, 1e-12);

    isp_eval_hsv_rgb8_to_hsv(255.0, 255.0, 255.0, &c);
    CHECK_NEAR(c.h, 0.0, 1e-12);
    CHECK_NEAR(c.s, 0.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 0.0, 1e-12);

    isp_eval_hsv_rgb8_to_hsv(255.0, 0.0, 0.0, &c);
    CHECK_NEAR(c.h, 0.0, 1e-12);
    CHECK_NEAR(c.s, 1.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 1.0, 1e-12);

    isp_eval_hsv_rgb8_to_hsv(0.0, 255.0, 0.0, &c);
    CHECK_NEAR(c.h, 120.0, 1e-12);
    CHECK_NEAR(c.s, 1.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 1.0, 1e-12);

    isp_eval_hsv_rgb8_to_hsv(0.0, 0.0, 255.0, &c);
    CHECK_NEAR(c.h, 240.0, 1e-12);
    CHECK_NEAR(c.s, 1.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 1.0, 1e-12);

    isp_eval_hsv_rgb8_to_hsv(255.0, 255.0, 0.0, &c);
    CHECK_NEAR(c.h, 60.0, 1e-12);
    isp_eval_hsv_rgb8_to_hsv(0.0, 255.0, 255.0, &c);
    CHECK_NEAR(c.h, 180.0, 1e-12);
    isp_eval_hsv_rgb8_to_hsv(255.0, 0.0, 255.0, &c);
    CHECK_NEAR(c.h, 300.0, 1e-12);

    /* Tie / boundary ordering: R=G>B is yellow, G=B>R is cyan, B=R>G is magenta. */
    isp_eval_hsv_rgb8_to_hsv(200.0, 200.0, 100.0, &c);
    CHECK_NEAR(c.h, 60.0, 1e-12);
    CHECK_NEAR(c.c, 100.0 / 255.0, 1e-12);
    isp_eval_hsv_rgb8_to_hsv(100.0, 200.0, 200.0, &c);
    CHECK_NEAR(c.h, 180.0, 1e-12);
    isp_eval_hsv_rgb8_to_hsv(200.0, 100.0, 200.0, &c);
    CHECK_NEAR(c.h, 300.0, 1e-12);
}

static void test_seam_and_fractions(void)
{
    hsv_color_value c;

    /* Near the 0/360 seam: (255,16,0) vs (255,0,16). */
    isp_eval_hsv_rgb8_to_hsv(255.0, 16.0, 0.0, &c);
    CHECK_NEAR(c.h, 60.0 * 16.0 / 255.0, 1e-12);
    CHECK_NEAR(c.s, 1.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 1.0, 1e-12);
    {
        hsv_color_value d;
        double dist;
        isp_eval_hsv_rgb8_to_hsv(255.0, 0.0, 16.0, &d);
        CHECK_NEAR(d.h, 360.0 - 60.0 * 16.0 / 255.0, 1e-12);
        dist = isp_eval_hsv_hue_distance_deg(c.h, d.h);
        CHECK_NEAR(dist, 120.0 * 16.0 / 255.0, 1e-12);
        CHECK_NEAR(dist, isp_eval_hsv_hue_distance_deg(d.h, c.h), 1e-12);
    }

    isp_eval_hsv_rgb8_to_hsv(200.0, 150.0, 150.0, &c);
    CHECK_NEAR(c.h, 0.0, 1e-12);
    CHECK_NEAR(c.s, 0.25, 1e-12);
    CHECK_NEAR(c.v, 200.0 / 255.0, 1e-12);
    CHECK_NEAR(c.c, 50.0 / 255.0, 1e-12);
    CHECK_NEAR(c.c, c.s * c.v, 1e-15);

    isp_eval_hsv_rgb8_to_hsv(150.0, 200.0, 150.0, &c);
    CHECK_NEAR(c.h, 120.0, 1e-12);
    CHECK_NEAR(c.s, 0.25, 1e-12);
    CHECK_NEAR(c.v, 200.0 / 255.0, 1e-12);

    isp_eval_hsv_rgb8_to_hsv(128.0, 128.0, 128.0, &c);
    CHECK_NEAR(c.h, 0.0, 1e-12);
    CHECK_NEAR(c.s, 0.0, 1e-12);
    CHECK_NEAR(c.v, 128.0 / 255.0, 1e-12);
    CHECK_NEAR(c.c, 0.0, 1e-12);

    /* Low-chroma sample: chroma stays small, hue still defined by formula. */
    isp_eval_hsv_rgb8_to_hsv(120.0, 118.0, 116.0, &c);
    CHECK_NEAR(c.c, 4.0 / 255.0, 1e-12);
    CHECK_NEAR(c.s, 4.0 / 120.0, 1e-12);
    CHECK_NEAR(c.v, 120.0 / 255.0, 1e-12);
    CHECK_NEAR(c.h, 30.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_rgb8_chroma(120.0, 118.0, 116.0), 4.0 / 255.0, 1e-12);

    /* Fractional block means are supported. */
    isp_eval_hsv_rgb8_to_hsv(200.5, 150.25, 100.25, &c);
    CHECK_NEAR(c.v, 200.5 / 255.0, 1e-12);
    CHECK_NEAR(c.c, 100.25 / 255.0, 1e-12);
    CHECK_NEAR(c.s, 100.25 / 200.5, 1e-12);
    CHECK_NEAR(c.h, 60.0 * ((150.25 - 100.25) / 100.25), 1e-12);

    /* Defensive clamping. */
    isp_eval_hsv_rgb8_to_hsv(-10.0, 300.0, 0.0, &c);
    CHECK_NEAR(c.h, 120.0, 1e-12);
    CHECK_NEAR(c.s, 1.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 1.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_rgb8_chroma(-12.0, 400.0, 12.0), 1.0, 1e-12);
}

static void test_circular_hue_distance(void)
{
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(0.0, 0.0), 0.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(10.0, 350.0), 20.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(350.0, 10.0), 20.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(359.0, 1.0), 2.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(355.0, 5.0), 10.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(5.0, 355.0), 10.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(0.0, 180.0), 180.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(90.0, 270.0), 180.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(300.0, 30.0), 90.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(30.0, 300.0), 90.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(180.0, 359.0), 179.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(180.0, 0.0), 180.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(720.0, 0.0), 0.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(-10.0, 10.0), 20.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(330.0, 150.0), 180.0, 1e-12);
    CHECK_NEAR(isp_eval_hsv_hue_distance_deg(354.0, 6.0), 12.0, 1e-12);
}

static void test_hue_range_sweep(void)
{
    int r;
    int g;
    int b;

    for (r = 0; r <= 255; r += 51) {
        for (g = 0; g <= 255; g += 51) {
            for (b = 0; b <= 255; b += 51) {
                hsv_color_value c;
                isp_eval_hsv_rgb8_to_hsv((double)r, (double)g, (double)b, &c);
                CHECK(c.h >= 0.0 && c.h < 360.0);
                CHECK(c.s >= 0.0 && c.s <= 1.0);
                CHECK(c.v >= 0.0 && c.v <= 1.0);
                CHECK(c.c >= 0.0 && c.c <= 1.0);
                CHECK_NEAR(c.c, c.s * c.v, 1e-12);
                if (c.c == 0.0) {
                    CHECK(c.h == 0.0);
                    CHECK(c.s == 0.0);
                }
            }
        }
    }
}

int main(void)
{
    test_primaries();
    test_seam_and_fractions();
    test_circular_hue_distance();
    test_hue_range_sweep();

    if (g_failures != 0) {
        fprintf(stderr, "hsv color math test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("hsv color math test: %d checks passed\n", g_checks);
    return 0;
}
