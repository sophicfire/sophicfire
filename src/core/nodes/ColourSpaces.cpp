// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Colour spaces (ColourSpaces.h). sRGB primaries and the D65 white point; the usual published matrices and curves.
#include "core/nodes/ColourSpaces.h"

#include <algorithm>
#include <cmath>

namespace dn::nodes::colours {

namespace {

double clamp01(double v) { return std::isfinite(v) ? std::clamp(v, 0.0, 1.0) : 0.0; }

double wrap01(double h)
{
    if (!std::isfinite(h)) return 0;
    h = std::fmod(h, 1.0);
    return h < 0 ? h + 1 : h;
}

// sRGB gamma: encoded (screen) <-> linear light.
double toLinear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double toEncoded(double c) { return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(std::max(c, 0.0), 1 / 2.4) - 0.055; }

// D65 white (Y = 1).
constexpr double kXn = 0.95047, kYn = 1.0, kZn = 1.08883;

double labF(double t)
{
    constexpr double d = 6.0 / 29.0;
    return t > d * d * d ? std::cbrt(t) : t / (3 * d * d) + 4.0 / 29.0;
}
double labFInv(double t)
{
    constexpr double d = 6.0 / 29.0;
    return t > d ? t * t * t : 3 * d * d * (t - 4.0 / 29.0);
}

}  // namespace

ON_Color make(const RGB& rgb, double alpha)
{
    auto ch = [](double v) { return int(std::lround(clamp01(v) * 255)); };
    ON_Color c(ch(rgb[0]), ch(rgb[1]), ch(rgb[2]));
    c.SetAlpha(255 - ch(alpha));  // openNURBS keeps transparency
    return c;
}

RGB rgbOf(const ON_Color& c) { return {c.Red() / 255.0, c.Green() / 255.0, c.Blue() / 255.0}; }

double alphaOf(const ON_Color& c) { return (255 - c.Alpha()) / 255.0; }

RGB fromHSV(double h, double s, double v)
{
    h = wrap01(h) * 6;
    s = clamp01(s), v = clamp01(v);
    const int i = int(std::floor(h)) % 6;
    const double f = h - std::floor(h);
    const double p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i) {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
    }
}

RGB fromHSL(double h, double s, double l)
{
    s = clamp01(s), l = clamp01(l);
    const double v = l + s * std::min(l, 1 - l);
    const double sv = v > 0 ? 2 * (1 - l / v) : 0;
    return fromHSV(h, sv, v);
}

std::array<double, 3> toHSV(const RGB& c)
{
    const double mx = std::max({c[0], c[1], c[2]}), mn = std::min({c[0], c[1], c[2]}), d = mx - mn;
    double h = 0;
    if (d > 0) {
        if (mx == c[0]) h = (c[1] - c[2]) / d;
        else if (mx == c[1]) h = 2 + (c[2] - c[0]) / d;
        else h = 4 + (c[0] - c[1]) / d;
        h = wrap01(h / 6);
    }
    return {h, mx > 0 ? d / mx : 0, mx};
}

std::array<double, 3> toHSL(const RGB& c)
{
    const auto hsv = toHSV(c);
    const double l = hsv[2] * (1 - hsv[1] / 2);
    const double s = l > 0 && l < 1 ? (hsv[2] - l) / std::min(l, 1 - l) : 0;
    return {hsv[0], s, l};
}

RGB fromCMYK(double c, double m, double y, double k)
{
    c = clamp01(c), m = clamp01(m), y = clamp01(y), k = clamp01(k);
    return {(1 - c) * (1 - k), (1 - m) * (1 - k), (1 - y) * (1 - k)};
}

RGB fromXYZ(double x, double y, double z)
{
    const double r = 3.2404542 * x - 1.5371385 * y - 0.4985314 * z;
    const double g = -0.9692660 * x + 1.8760108 * y + 0.0415560 * z;
    const double b = 0.0556434 * x - 0.2040259 * y + 1.0572252 * z;
    return {toEncoded(r), toEncoded(g), toEncoded(b)};
}

std::array<double, 3> toXYZ(const RGB& c)
{
    const double r = toLinear(c[0]), g = toLinear(c[1]), b = toLinear(c[2]);
    return {0.4124564 * r + 0.3575761 * g + 0.1804375 * b, 0.2126729 * r + 0.7151522 * g + 0.0721750 * b,
            0.0193339 * r + 0.1191920 * g + 0.9503041 * b};
}

RGB fromLab(double l, double a, double b)
{
    const double fy = (l + 16) / 116, fx = fy + a / 500, fz = fy - b / 200;
    return fromXYZ(kXn * labFInv(fx), kYn * labFInv(fy), kZn * labFInv(fz));
}

std::array<double, 3> toLab(const RGB& c)
{
    const auto xyz = toXYZ(c);
    const double fx = labF(xyz[0] / kXn), fy = labF(xyz[1] / kYn), fz = labF(xyz[2] / kZn);
    return {116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)};
}

RGB fromLCH(double l, double c, double h)
{
    const double a = wrap01(h) * 2 * ON_PI;
    return fromLab(l, c * std::cos(a), c * std::sin(a));
}

ON_Color gradientAt(const std::vector<std::pair<double, ON_Color>>& stops, double t)
{
    if (stops.empty()) return ON_Color(0, 0, 0);
    if (!(t > stops.front().first)) return stops.front().second;
    if (!(t < stops.back().first)) return stops.back().second;
    for (size_t i = 1; i < stops.size(); ++i) {
        if (t > stops[i].first) continue;
        const auto& [t0, c0] = stops[i - 1];
        const auto& [t1, c1] = stops[i];
        const double s = t1 > t0 ? (t - t0) / (t1 - t0) : 1;
        const RGB a = rgbOf(c0), b = rgbOf(c1);
        return make({a[0] + (b[0] - a[0]) * s, a[1] + (b[1] - a[1]) * s, a[2] + (b[2] - a[2]) * s},
                     alphaOf(c0) + (alphaOf(c1) - alphaOf(c0)) * s);
    }
    return stops.back().second;
}

}  // namespace dn::nodes::colours
