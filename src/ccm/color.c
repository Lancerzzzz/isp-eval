#include "ccm_color.h"

#define CCM_PI 3.14159265358979323846
#define CCM_DEG_TO_RAD (CCM_PI / 180.0)
#define CCM_WHITE_X 0.95047
#define CCM_WHITE_Y 1.00000
#define CCM_WHITE_Z 1.08883
#define CCM_POW25_7 6103515625.0 /* 25^7 */

static double ccm_abs(double v)
{
    return v < 0.0 ? -v : v;
}

/*
 * Square root via Newton iteration. The input domain here is bounded
 * (Lab chroma squares <= ~2e4), but the loop still converges for tiny
 * positive values because of the generous iteration cap.
 */
static double ccm_sqrt(double x)
{
    double g;
    int i;

    if (!(x > 0.0)) {
        return 0.0;
    }
    g = x >= 1.0 ? x : 0.5 * (x + 1.0);
    for (i = 0; i < 96; ++i) {
        double next = 0.5 * (g + x / g);
        if (!(next > 0.0) || next == g) {
            break;
        }
        g = next;
    }
    return g;
}

/* x^2.4 = x^2 * (x^2)^(1/5), evaluated with Newton's fifth-root iteration. */
static double ccm_pow24(double x)
{
    double u;
    double g;
    int i;

    if (!(x > 0.0)) {
        return 0.0;
    }
    u = x * x;
    g = u > 1.0 ? u : 1.0;
    for (i = 0; i < 80; ++i) {
        double g2 = g * g;
        double next = (4.0 * g + u / (g2 * g2)) / 5.0;
        if (next == g) {
            break;
        }
        g = next;
    }
    return u * g;
}

/* Cube root via Newton iteration (Lab f() branch for t > 0.008856). */
static double ccm_cbrt(double x)
{
    double g;
    int i;

    if (!(x > 0.0)) {
        return 0.0;
    }
    g = x > 1.0 ? x : 1.0;
    for (i = 0; i < 64; ++i) {
        double next = (2.0 * g + x / (g * g)) / 3.0;
        if (next == g) {
            break;
        }
        g = next;
    }
    return g;
}

static double ccm_exp(double x)
{
    double y;
    double sum;
    double term;
    int k = 0;
    int i;

    if (x < -700.0) {
        return 0.0;
    }
    if (x > 700.0) {
        return 1.0e300;
    }
    y = x;
    while (y > 0.5 || y < -0.5) {
        y *= 0.5;
        ++k;
    }
    term = 1.0;
    sum = 1.0;
    for (i = 1; i <= 20; ++i) {
        term *= y / (double)i;
        sum += term;
    }
    for (i = 0; i < k; ++i) {
        sum *= sum;
    }
    return sum;
}

/* atan for |x| <= 1 via half-angle reduction and Taylor series. */
static double ccm_atan_unit(double x)
{
    double mult = 1.0;
    double x2;
    double term;
    double sum;
    int i;

    for (i = 0; i < 6 && x > 0.1; ++i) {
        x = x / (1.0 + ccm_sqrt(1.0 + x * x));
        mult *= 2.0;
    }
    x2 = x * x;
    term = x;
    sum = x;
    for (i = 1; i <= 12; ++i) {
        term *= -x2;
        sum += term / (double)(2 * i + 1);
    }
    return mult * sum;
}

static double ccm_atan_any(double t)
{
    int negative = t < 0.0;
    double v = negative ? -t : t;
    double r;

    if (v > 1.0) {
        r = CCM_PI * 0.5 - ccm_atan_unit(1.0 / v);
    } else {
        r = ccm_atan_unit(v);
    }
    return negative ? -r : r;
}

/* atan2 in degrees, normalised to [0, 360). */
static double ccm_atan2_deg(double y, double x)
{
    double rad;
    double deg;

    if (x > 0.0) {
        rad = ccm_atan_any(y / x);
    } else if (x < 0.0) {
        rad = ccm_atan_any(y / x) + (y >= 0.0 ? CCM_PI : -CCM_PI);
    } else if (y > 0.0) {
        rad = CCM_PI * 0.5;
    } else if (y < 0.0) {
        rad = -CCM_PI * 0.5;
    } else {
        rad = 0.0;
    }
    deg = rad * (180.0 / CCM_PI);
    if (deg < 0.0) {
        deg += 360.0;
    }
    if (deg >= 360.0) {
        deg -= 360.0;
    }
    return deg;
}

static void ccm_sin_cos_rad(double rad, double *sin_out, double *cos_out)
{
    const double half_pi = CCM_PI * 0.5;
    double q = rad / half_pi;
    long n = (long)(q >= 0.0 ? q + 0.5 : q - 0.5);
    double r = rad - (double)n * half_pi;
    double r2 = r * r;
    double sin_r = r * (1.0 - r2 / 6.0 *
                                  (1.0 - r2 / 20.0 *
                                             (1.0 - r2 / 42.0 *
                                                        (1.0 - r2 / 72.0 *
                                                                   (1.0 - r2 / 110.0 *
                                                                              (1.0 - r2 / 156.0 *
                                                                                         (1.0 - r2 / 210.0)))))));
    double cos_r = 1.0 - r2 / 2.0 *
                             (1.0 - r2 / 12.0 *
                                        (1.0 - r2 / 30.0 *
                                                   (1.0 - r2 / 56.0 *
                                                              (1.0 - r2 / 90.0 *
                                                                         (1.0 - r2 / 132.0 *
                                                                                    (1.0 - r2 / 182.0))))));
    long m = ((n % 4) + 4) % 4;

    switch (m) {
    case 0:
        *sin_out = sin_r;
        *cos_out = cos_r;
        break;
    case 1:
        *sin_out = cos_r;
        *cos_out = -sin_r;
        break;
    case 2:
        *sin_out = -sin_r;
        *cos_out = -cos_r;
        break;
    default:
        *sin_out = -cos_r;
        *cos_out = sin_r;
        break;
    }
}

static double ccm_sin_deg(double deg)
{
    double s;
    double c;

    ccm_sin_cos_rad(deg * CCM_DEG_TO_RAD, &s, &c);
    return s;
}

static double ccm_cos_deg(double deg)
{
    double s;
    double c;

    ccm_sin_cos_rad(deg * CCM_DEG_TO_RAD, &s, &c);
    return c;
}

double isp_eval_ccm_srgb8_channel_to_linear(double value8)
{
    double c;

    if (!(value8 > 0.0)) {
        return 0.0;
    }
    if (value8 >= 255.0) {
        return 1.0;
    }
    c = value8 / 255.0;
    if (c <= 0.04045) {
        return c / 12.92;
    }
    return ccm_pow24((c + 0.055) / 1.055);
}

static double lab_f(double t)
{
    const double delta = 6.0 / 29.0;
    const double threshold = delta * delta * delta;

    if (t > threshold) {
        return ccm_cbrt(t);
    }
    return (t / (3.0 * delta * delta)) + (4.0 / 29.0);
}

void isp_eval_ccm_srgb8_to_lab(double r8, double g8, double b8, ccm_lab *out)
{
    double r;
    double g;
    double b;
    double x;
    double y;
    double z;
    double fx;
    double fy;
    double fz;

    if (out == 0) {
        return;
    }
    r = isp_eval_ccm_srgb8_channel_to_linear(r8);
    g = isp_eval_ccm_srgb8_channel_to_linear(g8);
    b = isp_eval_ccm_srgb8_channel_to_linear(b8);
    x = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b;
    y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
    z = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b;

    fx = lab_f(x / CCM_WHITE_X);
    fy = lab_f(y / CCM_WHITE_Y);
    fz = lab_f(z / CCM_WHITE_Z);
    out->L = 116.0 * fy - 16.0;
    out->a = 500.0 * (fx - fy);
    out->b = 200.0 * (fy - fz);
}

double isp_eval_ccm_lab_chroma(const ccm_lab *lab)
{
    if (lab == 0) {
        return 0.0;
    }
    return ccm_sqrt(lab->a * lab->a + lab->b * lab->b);
}

static double ccm_pow7(double x)
{
    double x2 = x * x;
    double x4 = x2 * x2;
    return x4 * x2 * x;
}

double isp_eval_ccm_delta_e00(const ccm_lab *first, const ccm_lab *second)
{
    double L1;
    double a1;
    double b1;
    double L2;
    double a2;
    double b2;
    double C1;
    double C2;
    double Cbar;
    double Cbar7;
    double G;
    double a1p;
    double a2p;
    double C1p;
    double C2p;
    double h1p;
    double h2p;
    double dLp;
    double dCp;
    double dhp_deg;
    double dHp;
    double hbar;
    double T;
    double u;
    double dtheta;
    double Cbarp;
    double Cbarp7;
    double Rc;
    double Lbar;
    double dLbar;
    double Sl;
    double Sc;
    double Sh;
    double tL;
    double tC;
    double tH;
    double Rt;
    double sum;

    if (first == 0 || second == 0) {
        return 0.0;
    }
    L1 = first->L;
    a1 = first->a;
    b1 = first->b;
    L2 = second->L;
    a2 = second->a;
    b2 = second->b;

    C1 = ccm_sqrt(a1 * a1 + b1 * b1);
    C2 = ccm_sqrt(a2 * a2 + b2 * b2);
    Cbar = 0.5 * (C1 + C2);
    Cbar7 = ccm_pow7(Cbar);
    G = 0.5 * (1.0 - ccm_sqrt(Cbar7 / (Cbar7 + CCM_POW25_7)));

    a1p = (1.0 + G) * a1;
    a2p = (1.0 + G) * a2;
    C1p = ccm_sqrt(a1p * a1p + b1 * b1);
    C2p = ccm_sqrt(a2p * a2p + b2 * b2);
    h1p = (C1p == 0.0) ? 0.0 : ccm_atan2_deg(b1, a1p);
    h2p = (C2p == 0.0) ? 0.0 : ccm_atan2_deg(b2, a2p);

    dLp = L2 - L1;
    dCp = C2p - C1p;
    if (C1p * C2p == 0.0) {
        dhp_deg = 0.0;
    } else {
        dhp_deg = h2p - h1p;
        if (dhp_deg > 180.0) {
            dhp_deg -= 360.0;
        } else if (dhp_deg < -180.0) {
            dhp_deg += 360.0;
        }
    }
    dHp = 2.0 * ccm_sqrt(C1p * C2p) * ccm_sin_deg(0.5 * dhp_deg);

    if (C1p * C2p == 0.0) {
        hbar = h1p + h2p;
    } else if (ccm_abs(h1p - h2p) <= 180.0) {
        hbar = 0.5 * (h1p + h2p);
    } else if (h1p + h2p < 360.0) {
        hbar = 0.5 * (h1p + h2p + 360.0);
    } else {
        hbar = 0.5 * (h1p + h2p - 360.0);
    }

    T = 1.0 - 0.17 * ccm_cos_deg(hbar - 30.0) + 0.24 * ccm_cos_deg(2.0 * hbar) +
        0.32 * ccm_cos_deg(3.0 * hbar + 6.0) - 0.20 * ccm_cos_deg(4.0 * hbar - 63.0);

    u = (hbar - 275.0) / 25.0;
    dtheta = 30.0 * ccm_exp(-(u * u));

    Cbarp = 0.5 * (C1p + C2p);
    Cbarp7 = ccm_pow7(Cbarp);
    Rc = 2.0 * ccm_sqrt(Cbarp7 / (Cbarp7 + CCM_POW25_7));

    Lbar = 0.5 * (L1 + L2);
    dLbar = Lbar - 50.0;
    Sl = 1.0 + (0.015 * dLbar * dLbar) / ccm_sqrt(20.0 + dLbar * dLbar);
    Sc = 1.0 + 0.045 * Cbarp;
    Sh = 1.0 + 0.015 * Cbarp * T;
    Rt = -ccm_sin_deg(2.0 * dtheta) * Rc;

    tL = dLp / Sl;
    tC = dCp / Sc;
    tH = dHp / Sh;
    sum = tL * tL + tC * tC + tH * tH + Rt * tC * tH;
    if (sum < 0.0) {
        sum = 0.0;
    }
    return ccm_sqrt(sum);
}
