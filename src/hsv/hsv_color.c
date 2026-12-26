#include "hsv_color.h"

static double hsv_clamp_channel(double value8)
{
    if (!(value8 > 0.0)) {
        return 0.0;
    }
    if (value8 > 255.0) {
        return 255.0;
    }
    return value8;
}

static double hsv_max3(double a, double b, double c)
{
    double m = a > b ? a : b;

    return m > c ? m : c;
}

static double hsv_min3(double a, double b, double c)
{
    double m = a < b ? a : b;

    return m < c ? m : c;
}

double isp_eval_hsv_rgb8_chroma(double r8, double g8, double b8)
{
    double r = hsv_clamp_channel(r8) / 255.0;
    double g = hsv_clamp_channel(g8) / 255.0;
    double b = hsv_clamp_channel(b8) / 255.0;

    return hsv_max3(r, g, b) - hsv_min3(r, g, b);
}

void isp_eval_hsv_rgb8_to_hsv(double r8, double g8, double b8, hsv_color_value *out)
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
    r = hsv_clamp_channel(r8) / 255.0;
    g = hsv_clamp_channel(g8) / 255.0;
    b = hsv_clamp_channel(b8) / 255.0;
    mx = hsv_max3(r, g, b);
    mn = hsv_min3(r, g, b);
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

double isp_eval_hsv_hue_distance_deg(double hue_a, double hue_b)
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
