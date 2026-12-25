/*
 * W6 colour-math self-check: sRGB EOTF, fixed sRGB/D65 Lab conversion and
 * CIEDE2000. Uses only standard published mathematical reference values
 * (sRGB/D65 Lab coordinates and the CIEDE2000 worked examples from
 * Sharma, Wu & Dalal 2005) and no external data files.
 */
#include "ccm_color.h"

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

static double abs_d(double v)
{
    return v < 0.0 ? -v : v;
}

static int near_d(double actual, double expected, double tol)
{
    return abs_d(actual - expected) <= tol;
}

static void check_lab(const char *name, double r, double g, double b, double eL, double ea, double eb)
{
    ccm_lab lab;

    isp_eval_ccm_srgb8_to_lab(r, g, b, &lab);
    ++g_checks;
    if (!near_d(lab.L, eL, 0.01) || !near_d(lab.a, ea, 0.01) || !near_d(lab.b, eb, 0.01)) {
        ++g_failures;
        fprintf(stderr, "FAIL %s: Lab=(%.6f, %.6f, %.6f) expected=(%.6f, %.6f, %.6f)\n", name, lab.L, lab.a, lab.b,
                eL, ea, eb);
    }
}

typedef struct de00_case {
    double L1;
    double a1;
    double b1;
    double L2;
    double a2;
    double b2;
    double expected;
} de00_case;

int main(void)
{
    static const de00_case cases[] = {
        {50.0, 2.6772, -79.7751, 50.0, 0.0, -82.7485, 2.0425},
        {50.0, 3.1571, -77.2803, 50.0, 0.0, -82.7485, 2.8615},
        {50.0, 2.8361, -74.0200, 50.0, 0.0, -82.7485, 3.4412},
        {50.0, 0.0, 0.0, 50.0, -1.0, 2.0, 2.3669},
        {50.0, 2.4900, -0.0010, 50.0, -2.4900, 0.0009, 7.1792},
        {50.0, 2.5000, 0.0000, 50.0, 0.0000, -2.5000, 4.3065},
        {50.0, 2.5000, 0.0000, 73.0, 25.0, -18.0, 27.1492},
        {50.0, 2.5000, 0.0000, 61.0, -5.0, 29.0, 22.8977},
        {50.0, 2.5000, 0.0000, 56.0, -27.0, -3.0, 31.9030},
        {50.0, 2.5000, 0.0000, 58.0, 24.0, 15.0, 19.4535},
        {60.2574, -34.0099, 36.2677, 60.4626, -34.1751, 39.4387, 1.2644},
        {63.0109, -31.0961, -5.8663, 62.8187, -29.7946, -4.0864, 1.2630},
        {61.2901, 3.7196, -5.3901, 61.4292, 2.2480, -4.9620, 1.8731},
        {35.0831, -44.1164, 3.7933, 35.0232, -40.0716, 1.5901, 1.8645},
        {22.7233, 20.0904, -46.6940, 23.0331, 14.9730, -42.5619, 2.0373},
        {36.4612, 47.8580, 18.3852, 36.2715, 50.5065, 21.2231, 1.4146},
        {90.8027, -2.0831, 1.4410, 91.1528, -1.6435, 0.0447, 1.4441},
        {90.9257, -0.5406, -0.9208, 88.6381, -0.8985, -0.7239, 1.5381},
        {6.7747, -0.2908, -2.4247, 5.8714, -0.0985, -2.2286, 0.6377},
        {2.0776, 0.0795, -1.1350, 0.9033, -0.0636, -0.5514, 0.9082}
    };
    size_t i;
    ccm_lab chroma_test;

    /* sRGB EOTF piecewise branches and endpoints. */
    CHECK(near_d(isp_eval_ccm_srgb8_channel_to_linear(0.0), 0.0, 1e-15));
    CHECK(near_d(isp_eval_ccm_srgb8_channel_to_linear(255.0), 1.0, 1e-15));
    CHECK(near_d(isp_eval_ccm_srgb8_channel_to_linear(10.0), 0.003035269835488375, 1e-12));
    CHECK(near_d(isp_eval_ccm_srgb8_channel_to_linear(128.0), 0.21586050011389926, 1e-12));
    /* Continuity around the 0.04045 code-value breakpoint. */
    CHECK(near_d(isp_eval_ccm_srgb8_channel_to_linear(10.0), 10.0 / 255.0 / 12.92, 1e-14));
    CHECK(isp_eval_ccm_srgb8_channel_to_linear(11.0) > 0.003035269835488375);

    /* Fixed sRGB primaries with D65 white point -> CIE Lab. */
    check_lab("white", 255.0, 255.0, 255.0, 100.0, 0.0, 0.0);
    check_lab("black", 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
    check_lab("red", 255.0, 0.0, 0.0, 53.240794, 80.092460, 67.203197);
    check_lab("green", 0.0, 255.0, 0.0, 87.734722, -86.182716, 83.179321);
    check_lab("blue", 0.0, 0.0, 255.0, 32.297011, 79.187520, -107.860162);
    check_lab("gray128", 128.0, 128.0, 128.0, 53.585016, 0.0, 0.0);

    chroma_test.L = 50.0;
    chroma_test.a = 3.0;
    chroma_test.b = 4.0;
    CHECK(near_d(isp_eval_ccm_lab_chroma(&chroma_test), 5.0, 1e-12));

    /* CIEDE2000 worked examples (expected values rounded to 4 decimals). */
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        ccm_lab first;
        ccm_lab second;
        double actual;
        double swapped;

        first.L = cases[i].L1;
        first.a = cases[i].a1;
        first.b = cases[i].b1;
        second.L = cases[i].L2;
        second.a = cases[i].a2;
        second.b = cases[i].b2;
        actual = isp_eval_ccm_delta_e00(&first, &second);
        swapped = isp_eval_ccm_delta_e00(&second, &first);
        ++g_checks;
        if (!near_d(actual, cases[i].expected, 0.0002)) {
            ++g_failures;
            fprintf(stderr, "FAIL de00 case %lu: actual=%.6f expected=%.4f\n", (unsigned long)i, actual,
                    cases[i].expected);
        }
        CHECK(near_d(actual, swapped, 1e-9));
        CHECK(isp_eval_ccm_delta_e00(&first, &first) == 0.0);
    }

    if (g_failures != 0) {
        fprintf(stderr, "ccm color math test: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("ccm color math test: %d checks passed\n", g_checks);
    return 0;
}
