/*
 * Saturation colour math unit tests (pure C11, no external assets).
 *
 * Covers RGB8 -> HSV/chroma conversion, circular hue distance across the
 * 0/360 seam, low-chroma values and clamping.
 */
#include "sat_color.h"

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

static void test_chroma_and_hsv(void)
{
    sat_color_value c;

    isp_eval_sat_rgb8_to_hsv(0.0, 0.0, 0.0, &c);
    CHECK_NEAR(c.h, 0.0, 1e-12);
    CHECK_NEAR(c.s, 0.0, 1e-12);
    CHECK_NEAR(c.v, 0.0, 1e-12);
    CHECK_NEAR(c.c, 0.0, 1e-12);

    isp_eval_sat_rgb8_to_hsv(255.0, 255.0, 255.0, &c);
    CHECK_NEAR(c.s, 0.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 0.0, 1e-12);

    isp_eval_sat_rgb8_to_hsv(255.0, 0.0, 0.0, &c);
    CHECK_NEAR(c.h, 0.0, 1e-12);
    CHECK_NEAR(c.s, 1.0, 1e-12);
    CHECK_NEAR(c.v, 1.0, 1e-12);
    CHECK_NEAR(c.c, 1.0, 1e-12);

    isp_eval_sat_rgb8_to_hsv(0.0, 255.0, 0.0, &c);
    CHECK_NEAR(c.h, 120.0, 1e-12);
    isp_eval_sat_rgb8_to_hsv(0.0, 0.0, 255.0, &c);
    CHECK_NEAR(c.h, 240.0, 1e-12);
    isp_eval_sat_rgb8_to_hsv(255.0, 255.0, 0.0, &c);
    CHECK_NEAR(c.h, 60.0, 1e-12);
    isp_eval_sat_rgb8_to_hsv(0.0, 255.0, 255.0, &c);
    CHECK_NEAR(c.h, 180.0, 1e-12);
    isp_eval_sat_rgb8_to_hsv(255.0, 0.0, 255.0, &c);
    CHECK_NEAR(c.h, 300.0, 1e-12);

    /* Chroma depends on max-min only: same span at different value. */
    isp_eval_sat_rgb8_to_hsv(200.0, 150.0, 150.0, &c);
    CHECK_NEAR(c.c, 50.0 / 255.0, 1e-12);
    CHECK_NEAR(c.s, 0.25, 1e-12);
    CHECK_NEAR(c.v, 200.0 / 255.0, 1e-12);
    CHECK_NEAR(c.c, c.s * c.v, 1e-15);
    isp_eval_sat_rgb8_to_hsv(100.0, 50.0, 50.0, &c);
    CHECK_NEAR(c.c, 50.0 / 255.0, 1e-12);
    CHECK_NEAR(c.s, 0.5, 1e-12);
    CHECK_NEAR(c.v, 100.0 / 255.0, 1e-12);
    CHECK_NEAR(c.c, c.s * c.v, 1e-15);

    /* Low-chroma near-neutral sample. */
    isp_eval_sat_rgb8_to_hsv(120.0, 118.0, 116.0, &c);
    CHECK_NEAR(c.c, 4.0 / 255.0, 1e-12);
    CHECK_NEAR(c.s, 4.0 / 120.0, 1e-12);
    CHECK_NEAR(c.v, 120.0 / 255.0, 1e-12);
    CHECK_NEAR(c.h, 30.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_rgb8_chroma(120.0, 118.0, 116.0), 4.0 / 255.0, 1e-12);

    /* Channel permutations of equal max/min preserve S/V, rotate hue. */
    {
        sat_color_value a;
        sat_color_value b;
        isp_eval_sat_rgb8_to_hsv(128.0, 112.0, 120.0, &a);
        isp_eval_sat_rgb8_to_hsv(112.0, 128.0, 120.0, &b);
        CHECK_NEAR(a.c, 16.0 / 255.0, 1e-12);
        CHECK_NEAR(a.s, b.s, 1e-12);
        CHECK_NEAR(a.v, b.v, 1e-12);
        CHECK_NEAR(a.c, b.c, 1e-12);
        CHECK_NEAR(a.h, 330.0, 1e-12);
        CHECK_NEAR(b.h, 150.0, 1e-12);
        CHECK_NEAR(isp_eval_sat_hue_distance_deg(a.h, b.h), 180.0, 1e-9);
    }

    /* Fractional means and defensive clamping. */
    isp_eval_sat_rgb8_to_hsv(200.5, 150.25, 100.25, &c);
    CHECK_NEAR(c.c, 100.25 / 255.0, 1e-12);
    CHECK_NEAR(c.s, 100.25 / 200.5, 1e-12);
    isp_eval_sat_rgb8_to_hsv(-10.0, 300.0, 0.0, &c);
    CHECK_NEAR(c.h, 120.0, 1e-12);
    CHECK_NEAR(c.c, 1.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_rgb8_chroma(-12.0, 400.0, 12.0), 1.0, 1e-12);
}

static void test_circular_hue_distance(void)
{
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(0.0, 0.0), 0.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(10.0, 350.0), 20.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(350.0, 10.0), 20.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(359.0, 1.0), 2.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(355.0, 5.0), 10.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(0.0, 180.0), 180.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(90.0, 270.0), 180.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(300.0, 30.0), 90.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(30.0, 300.0), 90.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(180.0, 359.0), 179.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(720.0, 0.0), 0.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(-10.0, 10.0), 20.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(330.0, 150.0), 180.0, 1e-12);
    CHECK_NEAR(isp_eval_sat_hue_distance_deg(354.0, 6.0), 12.0, 1e-12);
}

static void test_sweep(void)
{
    int r;
    int g;
    int b;

    for (r = 0; r <= 255; r += 51) {
        for (g = 0; g <= 255; g += 51) {
            for (b = 0; b <= 255; b += 51) {
                sat_color_value c;
                isp_eval_sat_rgb8_to_hsv((double)r, (double)g, (double)b, &c);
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
    test_chroma_and_hsv();
    test_circular_hue_distance();
    test_sweep();

    if (g_failures != 0) {
        fprintf(stderr, "saturation color math test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("saturation color math test: %d checks passed\n", g_checks);
    return 0;
}
