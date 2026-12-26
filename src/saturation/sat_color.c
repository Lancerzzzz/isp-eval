#include "sat_color.h"

static double sat_clamp_channel(double value8)
{
    if (!(value8 > 0.0)) {
        return 0.0;
    }
    if (value8 > 255.0) {
        return 255.0;
    }
    return value8;
}

static double sat_max3(double a, double b, double c)
{
    double m = a > b ? a : b;

    return m > c ? m : c;
}

static double sat_min3(double a, double b, double c)
{
    double m = a < b ? a : b;

    return m < c ? m : c;
}

double isp_eval_sat_rgb8_chroma(double r8, double g8, double b8)
{
    double r = sat_clamp_channel(r8) / 255.0;
    double g = sat_clamp_channel(g8) / 255.0;
    double b = sat_clamp_channel(b8) / 255.0;

    return sat_max3(r, g, b) - sat_min3(r, g, b);
}

void isp_eval_sat_rgb8_to_hsv(double r8, double g8, double b8, sat_color_value *out)
{
    double r;
    double g;
    double b;
    double mx;
    double mn;
    double delta;

    if (out == 0) {
        return;
    }
    r = sat_clamp_channel(r8) / 255.0;
    g = sat_clamp_channel(g8) / 255.0;
    b = sat_clamp_channel(b8) / 255.0;
    mx = sat_max3(r, g, b);
    mn = sat_min3(r, g, b);
    delta = mx - mn;

    out->v = mx;
    out->c = delta;
    out->s = (mx > 0.0) ? (delta / mx) : 0.0;
    out->h = 0.0;
    if (delta > 0.0) {
        double h;
        if (mx == r) {
            h = 60.0 * ((g - b) / delta);
            if (h < 0.0) {
                h += 360.0;
            }
        } else if (mx == g) {
            h = 60.0 * (((b - r) / delta) + 2.0);
        } else {
            h = 60.0 * (((r - g) / delta) + 4.0);
        }
        if (h >= 360.0) {
            h -= 360.0;
        }
        if (h < 0.0) {
            h += 360.0;
        }
        out->h = h;
    }
}

double isp_eval_sat_hue_distance_deg(double hue_a, double hue_b)
{
    double diff = hue_a - hue_b;

    while (diff > 180.0) {
        diff -= 360.0;
    }
    while (diff < -180.0) {
        diff += 360.0;
    }
    return diff < 0.0 ? -diff : diff;
}
