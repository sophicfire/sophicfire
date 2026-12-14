// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39H1 (docs/commands/batch39_plan.md): reading the image before modelling (see ImageSilhouette.h): widths
// across an axis from the image alone, the drawn outline line's width taken off, edges found to a quarter pixel near
// a point, an ellipse held with its centre on an axis, and a circle on a model axis fitted to the image.
#include <algorithm>
#include <array>
#include <cmath>

#include "core/ImageSilhouette.h"

namespace dn {

namespace {

constexpr double kStep = 0.25;  // the local zoom: samples every quarter pixel along a line
constexpr double kTrunc = 4.0;  // fits: a point counts at most as one this far off (pixels)

double lumaOf(std::uint32_t c) { return 0.299 * double((c >> 16) & 0xff) + 0.587 * double((c >> 8) & 0xff) + 0.114 * double(c & 0xff); }

// Nelder-Mead on n parameters from x0 with first steps `step`; the best found.
std::vector<double> minimise(const std::function<double(const std::vector<double>&)>& f, std::vector<double> x0, const std::vector<double>& step,
                             int iterations = 400)
{
    const size_t n = x0.size();
    std::vector<std::vector<double>> s(n + 1, x0);
    for (size_t i = 0; i < n; ++i) s[i + 1][i] += step[i];
    std::vector<double> v(n + 1);
    for (size_t i = 0; i <= n; ++i) v[i] = f(s[i]);
    for (int it = 0; it < iterations; ++it) {
        std::vector<size_t> order(n + 1);
        for (size_t i = 0; i <= n; ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return v[a] < v[b]; });
        std::vector<std::vector<double>> s2;
        std::vector<double> v2;
        for (size_t i : order) s2.push_back(s[i]), v2.push_back(v[i]);
        s = std::move(s2), v = std::move(v2);
        if (std::fabs(v[n] - v[0]) <= 1e-12 * (std::fabs(v[0]) + 1e-12)) break;
        std::vector<double> c(n, 0);
        for (size_t i = 0; i < n; ++i)
            for (size_t k = 0; k < n; ++k) c[k] += s[i][k] / double(n);
        auto along = [&](double t) {
            std::vector<double> p(n);
            for (size_t k = 0; k < n; ++k) p[k] = c[k] + t * (s[n][k] - c[k]);
            return p;
        };
        const std::vector<double> r = along(-1);
        const double fr = f(r);
        if (fr < v[0]) {
            const std::vector<double> e = along(-2);
            const double fe = f(e);
            if (fe < fr) s[n] = e, v[n] = fe;
            else s[n] = r, v[n] = fr;
        } else if (fr < v[n - 1]) {
            s[n] = r, v[n] = fr;
        } else {
            const std::vector<double> k = fr < v[n] ? along(-0.5) : along(0.5);
            const double fk = f(k);
            if (fk < std::min(fr, v[n])) {
                s[n] = k, v[n] = fk;
            } else {
                for (size_t i = 1; i <= n; ++i) {
                    for (size_t q = 0; q < n; ++q) s[i][q] = s[0][q] + 0.5 * (s[i][q] - s[0][q]);
                    v[i] = f(s[i]);
                }
            }
        }
    }
    size_t best = 0;
    for (size_t i = 1; i <= n; ++i)
        if (v[i] < v[best]) best = i;
    return s[best];
}

// A point's distance to an ellipse (Sampson's first-order estimate), signed: outside > 0.
double ellipseDist(const Ellipse2d& e, const ON_2dPoint& p)
{
    const double c = std::cos(e.angle), s = std::sin(e.angle);
    const double dx = p.x - e.cx, dy = p.y - e.cy;
    const double u = dx * c + dy * s, v = -dx * s + dy * c;
    const double a2 = e.a * e.a, b2 = e.b * e.b;
    const double F = u * u / a2 + v * v / b2 - 1;
    const double g = 2 * std::sqrt(u * u / (a2 * a2) + v * v / (b2 * b2));
    if (!(g > 1e-300)) return e.b;
    return F / g;
}

// The points kept: those within max(minKeep, 2.5 x the spread (from the median)) of the fit.
template <class Dist>
std::vector<ON_2dPoint> keepNear(const std::vector<ON_2dPoint>& pts, const Dist& dist, double minKeep)
{
    std::vector<double> d;
    d.reserve(pts.size());
    for (const ON_2dPoint& p : pts) d.push_back(std::fabs(dist(p)));
    if (d.empty()) return {};
    std::vector<double> sorted = d;
    std::nth_element(sorted.begin(), sorted.begin() + long(sorted.size() / 2), sorted.end());
    const double limit = std::max(minKeep, 2.5 * 1.4826 * sorted[sorted.size() / 2]);
    std::vector<ON_2dPoint> keep;
    for (size_t i = 0; i < pts.size(); ++i)
        if (d[i] <= limit) keep.push_back(pts[i]);
    return keep;
}

// Samples of the luminance along p + s dir, s from s0 to s1 every kStep.
std::vector<double> profile(const RgbImage& img, const ON_2dPoint& p, const ON_2dVector& dir, double s0, double s1)
{
    std::vector<double> v;
    for (double s = s0; s <= s1 + 1e-9; s += kStep) v.push_back(lumaAt(img, p.x + s * dir.x, p.y + s * dir.y));
    return v;
}

// A dark run's middle and width: darkness (against the lighter of its two sides, the darker of those) weighted.
DrawnEdge runMiddle(const std::vector<double>& v, double s0, size_t i0, size_t i1)
{
    const size_t pad = size_t(1.25 / kStep);
    const double outside = v[i0 >= pad ? i0 - pad : 0], inside = v[std::min(v.size() - 1, i1 + pad)];
    const double ref = std::min(outside, inside);
    const size_t a = i0 >= size_t(1 / kStep) ? i0 - size_t(1 / kStep) : 0, b = std::min(v.size() - 1, i1 + size_t(1 / kStep));
    double sw = 0, sws = 0, darkest = ref;
    for (size_t i = a; i <= b; ++i) {
        const double w = std::max(0.0, ref - v[i]);
        sw += w, sws += w * (s0 + double(i) * kStep);
        darkest = std::min(darkest, v[i]);
    }
    DrawnEdge e;
    e.line = true;
    e.at = sw > 0 ? sws / sw : s0 + 0.5 * double(i0 + i1) * kStep;
    e.lineWidth = ref - darkest > 1e-9 ? sw * kStep / (ref - darkest) : double(i1 - i0 + 1) * kStep;
    return e;
}

}  // namespace

double lumaAt(const RgbImage& img, double x, double y)
{
    if (img.empty()) return 0;
    const double fx = std::clamp(x - 0.5, 0.0, double(img.width - 1)), fy = std::clamp(y - 0.5, 0.0, double(img.height - 1));
    const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    const int x1 = std::min(x0 + 1, img.width - 1), y1 = std::min(y0 + 1, img.height - 1);
    const double tx = fx - x0, ty = fy - y0;
    const double a = lumaOf(img.at(x0, y0)), b = lumaOf(img.at(x1, y0)), c = lumaOf(img.at(x0, y1)), d = lumaOf(img.at(x1, y1));
    return (a * (1 - tx) + b * tx) * (1 - ty) + (c * (1 - tx) + d * tx) * ty;
}

double backdropLuma(const RgbImage& img) { return lumaOf(imageBackground(img).colour); }

std::optional<DrawnEdge> edgeFromOutside(const RgbImage& img, const ON_2dPoint& from, const ON_2dVector& dir, double maxIn, double backLuma,
                                         double startWithin)
{
    const double s0 = -3;
    const std::vector<double> v = profile(img, from, dir, s0, maxIn + 1.5);
    const double thr = 0.45 * backLuma;
    size_t i = 0;
    while (i < v.size() && v[i] >= thr) ++i;
    if (i >= v.size() || s0 + double(i) * kStep > startWithin) return std::nullopt;
    size_t j = i;
    while (j + 1 < v.size() && v[j + 1] < thr) ++j;
    if (s0 + double(j) * kStep >= maxIn || j + 1 >= v.size()) return std::nullopt;  // dark on: a dark object, no line
    return runMiddle(v, s0, i, j);
}

std::optional<DrawnEdge> snapEdge(const RgbImage& img, const ON_2dPoint& p, const ON_2dVector& dir, double radius, double backLuma)
{
    const double s0 = -radius - 2.5;
    const std::vector<double> v = profile(img, p, dir, s0, radius + 2.5);
    const double thr = 0.45 * backLuma;
    std::optional<DrawnEdge> best;
    // Dark lines (no longer than 8 px, both ends inside the window): the nearest one's middle.
    for (size_t i = 0; i < v.size();) {
        if (v[i] >= thr) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j + 1 < v.size() && v[j + 1] < thr) ++j;
        if (i > 0 && j + 1 < v.size() && double(j - i + 1) * kStep <= 8) {
            const DrawnEdge e = runMiddle(v, s0, i, j);
            if (std::fabs(e.at) <= radius && (!best || std::fabs(e.at) < std::fabs(best->at))) best = e;
        }
        i = j + 1;
    }
    if (best) return best;
    // Else the strongest step (over a pixel), nearer ones preferred, its peak to a fraction of a sample.
    const size_t half = size_t(0.5 / kStep);
    double bestScore = 0;
    size_t at = 0;
    std::vector<double> g(v.size(), 0);
    for (size_t i = half; i + half < v.size(); ++i) g[i] = std::fabs(v[i + half] - v[i - half]);
    for (size_t i = half; i + half < v.size(); ++i) {
        const double s = s0 + double(i) * kStep;
        if (std::fabs(s) > radius) continue;
        const double score = g[i] * (1 - 0.5 * std::fabs(s) / std::max(radius, 1e-9));
        if (score > bestScore) bestScore = score, at = i;
    }
    if (bestScore < 12) return std::nullopt;  // no edge of any contrast near
    double off = 0;
    if (at > 0 && at + 1 < g.size()) {
        const double a = g[at - 1], b = g[at], c = g[at + 1], den = a - 2 * b + c;
        if (std::fabs(den) > 1e-12) off = std::clamp(0.5 * (a - c) / den, -0.5, 0.5);
    }
    DrawnEdge e;
    e.at = s0 + (double(at) + off) * kStep;
    return e;
}

namespace {

// Card 39J1: every edge on p + s dir with s in [lo, hi]: the dark lines (at most 8 px across, both ends inside the
// samples), nearest first; when there is none, the steps in luminance (local peaks of at least minStep over a pixel),
// strongest first (nearer ones preferred).
std::vector<DrawnEdge> edgesOnLine(const RgbImage& img, const ON_2dPoint& p, const ON_2dVector& dir, double lo, double hi, double backLuma,
                                   double minStep = 12)
{
    std::vector<DrawnEdge> out;
    if (hi < lo) return out;
    const double s0 = lo - 2.5;
    const std::vector<double> v = profile(img, p, dir, s0, hi + 2.5);
    const double thr = 0.45 * backLuma;
    for (size_t i = 0; i < v.size();) {
        if (v[i] >= thr) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j + 1 < v.size() && v[j + 1] < thr) ++j;
        if (i > 0 && j + 1 < v.size() && double(j - i + 1) * kStep <= 8) {
            const DrawnEdge e = runMiddle(v, s0, i, j);
            if (e.at >= lo && e.at <= hi) out.push_back(e);
        }
        i = j + 1;
    }
    if (!out.empty()) {
        std::sort(out.begin(), out.end(), [](const DrawnEdge& a, const DrawnEdge& b) { return std::fabs(a.at) < std::fabs(b.at); });
        return out;
    }
    const size_t half = size_t(0.5 / kStep);
    std::vector<double> g(v.size(), 0);
    for (size_t i = half; i + half < v.size(); ++i) g[i] = std::fabs(v[i + half] - v[i - half]);
    const double reach = std::max({std::fabs(lo), std::fabs(hi), 1e-9});
    std::vector<std::pair<double, DrawnEdge>> steps;
    for (size_t i = half + 1; i + half + 1 < v.size(); ++i) {
        const double s = s0 + double(i) * kStep;
        if (s < lo || s > hi || g[i] < minStep || g[i] < g[i - 1] || g[i] < g[i + 1]) continue;
        if (g[i] == g[i - 1] && i > half + 1 && g[i - 1] >= g[i - 2]) continue;  // a flat top counted once
        double off = 0;
        const double a = g[i - 1], b = g[i], c = g[i + 1], den = a - 2 * b + c;
        if (std::fabs(den) > 1e-12) off = std::clamp(0.5 * (a - c) / den, -0.5, 0.5);
        DrawnEdge e;
        e.at = s0 + (double(i) + off) * kStep;
        steps.emplace_back(g[i] * (1 - 0.5 * std::fabs(s) / reach), e);
    }
    std::sort(steps.begin(), steps.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& st : steps) out.push_back(st.second);
    return out;
}

}  // namespace

SnapAcross snapEdgeAcross(const RgbImage& img, const ON_2dPoint& p, const ON_2dPoint& other, double radius, double maxTiltDeg, double side)
{
    SnapAcross r;
    ON_2dVector dir(other.x - p.x, other.y - p.y);
    const double len = dir.Length();
    if (!dir.Unitize() || radius <= 0 || img.empty()) {
        r.why = "no direction to look along";
        return r;
    }
    const double backLuma = backdropLuma(img);
    const std::vector<BackdropColour> backdrop = backdropColours(img);
    auto isObject = [&](double x, double y) {
        const int ix = std::clamp(int(std::floor(x)), 0, img.width - 1), iy = std::clamp(int(std::floor(y)), 0, img.height - 1);
        return backdropDistance(backdrop, img.at(ix, iy)) > 9;
    };
    const bool middleObject = isObject(0.5 * (p.x + other.x), 0.5 * (p.y + other.y));
    const ON_2dVector n(-dir.y, dir.x);
    const double lo = -radius, hi = std::min(radius, 0.45 * len);
    const std::vector<DrawnEdge> found = edgesOnLine(img, p, dir, lo, hi, backLuma);
    if (found.empty()) {
        r.why = "no edge on the segment's line within " + std::to_string(int(std::lround(radius))) + " px outside the end or " +
                std::to_string(int(std::lround(std::max(0.0, hi)))) + " px in";
        return r;
    }
    // Beside the line the same edge is looked for as far as a slant of 75 deg puts it (so a slanted one is found and told
    // as slanted); it is taken only up to maxTiltDeg.
    const double tolS = side * std::tan(75 * ON_PI / 180) + 0.75;
    double worstTilt = 0;
    int along = 0, alone = 0, elsewhere = 0;
    struct Ok {
        DrawnEdge e;
        double tilt;
        bool outline;
    };
    std::vector<Ok> ok;
    for (const DrawnEdge& e : found) {
        // The same kind of edge on the two lines beside the segment's, near the same place: the edge's slant.
        std::optional<double> at[2];
        for (int k = 0; k < 2; ++k) {
            const double off = k == 0 ? side : -side;
            const ON_2dPoint q(p.x + off * n.x, p.y + off * n.y);
            for (const DrawnEdge& b : edgesOnLine(img, q, dir, e.at - tolS - 1.5, e.at + tolS + 1.5, backLuma, 7)) {
                if (b.line != e.line || std::fabs(b.at - e.at) > tolS) continue;
                if (!at[k] || std::fabs(b.at - e.at) < std::fabs(*at[k] - e.at)) at[k] = b.at;
            }
        }
        if (!at[0] || !at[1]) {
            ++alone;
            continue;
        }
        const double tilt = std::atan(std::fabs(*at[0] - *at[1]) / (2 * side)) * 180 / ON_PI;
        if (tilt > maxTiltDeg) {
            ++along, worstTilt = std::max(worstTilt, tilt);
            continue;
        }
        // What it bounds: on its inner side (toward the other end) what the segment's middle lies on.
        const double half = 0.5 * e.lineWidth + 1.5;
        const bool in = isObject(p.x + (e.at + half) * dir.x, p.y + (e.at + half) * dir.y);
        const bool out = isObject(p.x + (e.at - half) * dir.x, p.y + (e.at - half) * dir.y);
        if (in != middleObject) {
            ++elsewhere;
            continue;
        }
        ok.push_back({e, tilt, out != in});
    }
    // The outline (where what the middle lies on ends) before a line inside it; else the first (nearest / strongest).
    const Ok* best = nullptr;
    for (const Ok& o : ok)
        if (o.outline) {
            best = &o;
            break;
        }
    if (!best && !ok.empty()) best = &ok.front();
    r.rejected = along + alone + elsewhere + int(ok.size()) - (best ? 1 : 0);
    if (best) {
        r.edge = best->e;
        r.tiltDeg = best->tilt;
        r.outline = best->outline;
        return r;
    }
    std::string why;
    if (along) why = std::to_string(along) + " edge" + (along == 1 ? "" : "s") + " there slanted along the segment (up to " +
                     std::to_string(int(std::lround(worstTilt))) + " deg from square)";
    if (alone) why += std::string(why.empty() ? "" : "; ") + std::to_string(alone) + " mark" + (alone == 1 ? "" : "s") +
                      " there not found beside the segment (a dot, a crossing line's end)";
    if (elsewhere) why += std::string(why.empty() ? "" : "; ") + std::to_string(elsewhere) + " edge" + (elsewhere == 1 ? "" : "s") +
                          " bounding something else (not what the segment's middle lies on)";
    r.why = why + ": no edge crossing it, not snapped";
    return r;
}

std::pair<double, double> maskExtentAlong(const ObjectMask& m, const ON_2dPoint& base, const ON_2dVector& dir)
{
    double lo = 1e300, hi = -1e300;
    if (m.empty()) return {0, 0};
    const double half = 0.5 * (std::fabs(dir.x) + std::fabs(dir.y));
    const int x0 = std::max(0, int(m.box.left)), x1 = std::min(m.width - 1, int(m.box.right)), y0 = std::max(0, int(m.box.top)),
              y1 = std::min(m.height - 1, int(m.box.bottom));
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            if (!m.at(x, y)) continue;
            const double t = (x + 0.5 - base.x) * dir.x + (y + 0.5 - base.y) * dir.y;
            lo = std::min(lo, t - half), hi = std::max(hi, t + half);
        }
    return {lo, hi};
}

std::vector<ImageWidth> widthsAcross(const RgbImage& img, const ObjectMask& m, const ON_2dPoint& base, const ON_2dVector& dir0,
                                     const std::vector<double>& at, double backLuma, bool lineCorrect)
{
    std::vector<ImageWidth> out;
    ON_2dVector dir = dir0;
    if (!dir.Unitize()) return out;
    const ON_2dVector n(-dir.y, dir.x);
    const double L = std::hypot(double(m.width), double(m.height)) + 2;
    for (double s : at) {
        ImageWidth w;
        w.at = s;
        const ON_2dPoint P(base.x + s * dir.x, base.y + s * dir.y);
        const ON_2dPoint A(P.x - L * n.x, P.y - L * n.y), B(P.x + L * n.x, P.y + L * n.y);
        const std::vector<Span> runs = mergeSpans(maskSpans(m, A, B, 1.0), 3.0);
        if (runs.empty()) {
            out.push_back(w);
            continue;
        }
        w.found = true;
        w.pieces = int(runs.size());
        double from = runs.front().from, to = runs.back().to;
        w.rawWidth = to - from;
        double errL = 0.75, errR = 0.75;
        if (lineCorrect) {
            const double maxIn = std::min(10.0, 0.45 * w.rawWidth);
            const ON_2dPoint eL(A.x + from * n.x, A.y + from * n.y), eR(A.x + to * n.x, A.y + to * n.y);
            if (const auto e = edgeFromOutside(img, eL, n, maxIn, backLuma)) {
                from += e->at, w.lineLeft = e->lineWidth;
                errL = std::max(0.25, 0.2 * e->lineWidth);
            }
            if (const auto e = edgeFromOutside(img, eR, ON_2dVector(-n.x, -n.y), maxIn, backLuma)) {
                to -= e->at, w.lineRight = e->lineWidth;
                errR = std::max(0.25, 0.2 * e->lineWidth);
            }
        }
        w.width = to - from;
        w.err = std::hypot(errL, errR);
        w.left = ON_2dPoint(A.x + from * n.x, A.y + from * n.y);
        w.right = ON_2dPoint(A.x + to * n.x, A.y + to * n.y);
        w.centreOff = 0.5 * (from + to) - L;
        out.push_back(w);
    }
    return out;
}

std::optional<Ellipse2d> fitEllipseCentreOn(const std::vector<ON_2dPoint>& pts, const ON_2dPoint& p0, const ON_2dVector& dir0, double* along,
                                            double* rms, int* used, double seedMiddle)
{
    ON_2dVector dir = dir0;
    if (pts.size() < 5 || !dir.Unitize()) return std::nullopt;
    std::optional<Ellipse2d> seed = fitEllipseRobust(pts, nullptr, nullptr, 1.0, seedMiddle);
    Ellipse2d e;
    if (seed) {
        e = *seed;
    } else {
        double mx = 0, my = 0;
        for (const ON_2dPoint& p : pts) mx += p.x, my += p.y;
        e.cx = mx / double(pts.size()), e.cy = my / double(pts.size());
        double r = 0;
        for (const ON_2dPoint& p : pts) r += std::hypot(p.x - e.cx, p.y - e.cy);
        e.a = e.b = std::max(1.0, r / double(pts.size()));
    }
    double s = (e.cx - p0.x) * dir.x + (e.cy - p0.y) * dir.y;
    auto make = [&](const std::vector<double>& x) {
        Ellipse2d f;
        f.cx = p0.x + x[0] * dir.x, f.cy = p0.y + x[0] * dir.y;
        f.a = std::fabs(x[1]), f.b = std::fabs(x[2]), f.angle = x[3];
        return f;
    };
    auto truncated = [&](const Ellipse2d& f, const std::vector<ON_2dPoint>& q) {
        double c = 0;
        for (const ON_2dPoint& p : q) {
            const double d = ellipseDist(f, p);
            c += std::min(d * d, kTrunc * kTrunc);
        }
        return c;
    };
    // The start: the free fit's, or the best of a coarse search with the long axis square to the axis line (a level
    // circle about a vertical axis), each point counting at most kTrunc off: the curve most points lie on wins, not
    // a compromise with a body's shoulders or straight sides.
    std::vector<double> x{s, e.a, e.b, e.angle};
    {
        std::vector<ON_2dPoint> few;
        for (size_t i = 0; i < pts.size(); i += pts.size() / 150 + 1) few.push_back(pts[i]);
        double tmin = 1e300, tmax = -1e300, umax = 0;
        for (const ON_2dPoint& p : pts) {
            const double t = (p.x - p0.x) * dir.x + (p.y - p0.y) * dir.y, u = -(p.x - p0.x) * dir.y + (p.y - p0.y) * dir.x;
            tmin = std::min(tmin, t), tmax = std::max(tmax, t), umax = std::max(umax, std::fabs(u));
        }
        const double span = std::max(tmax - tmin, umax);
        const double level = std::atan2(dir.x, -dir.y);  // the direction square to the axis
        double best = truncated(make(x), few);
        for (int i = 0; i <= 40; ++i)
            for (int j = 1; j <= 20; ++j)
                for (int k = 1; k <= 10; ++k) {
                    const double si = tmin - span + (tmax - tmin + 2 * span) * i / 40.0, a = 1.2 * umax * j / 20.0, b = a * k / 10.0;
                    const std::vector<double> q{si, a, b, level};
                    const double c = truncated(make(q), few);
                    if (c < best) best = c, x = q;
                }
    }
    std::vector<ON_2dPoint> keep = pts;
    for (int round = 0; round < 6; ++round) {
        auto cost = [&](const std::vector<double>& q) {
            const Ellipse2d f = make(q);
            if (f.a < 1e-6 || f.b < 1e-6) return 1e300;
            double c = 0;
            for (const ON_2dPoint& p : keep) {
                const double d = ellipseDist(f, p);
                c += std::min(d * d, kTrunc * kTrunc);  // truncated: a point far off (another curve) pulls no further
            }
            return c;
        };
        const double sc = std::max(1.0, 0.05 * std::max(std::fabs(x[1]), std::fabs(x[2])));
        x = minimise(cost, x, {sc, sc, sc, 0.05}, 600);
        x = minimise(cost, x, {0.2 * sc, 0.2 * sc, 0.2 * sc, 0.01}, 600);  // restarted: Nelder-Mead stalls
        const Ellipse2d f = make(x);
        std::vector<ON_2dPoint> next = keepNear(pts, [&](const ON_2dPoint& p) { return ellipseDist(f, p); }, 1.0);
        if (next.size() < 6 || next.size() == keep.size()) break;
        keep = std::move(next);
    }
    Ellipse2d f = make(x);
    double c = 0;
    for (const ON_2dPoint& p : keep) c += ellipseDist(f, p) * ellipseDist(f, p);
    if (f.b > f.a) std::swap(f.a, f.b), f.angle += ON_PI / 2;
    f.angle = std::remainder(f.angle, ON_PI);
    if (along) *along = x[0];
    if (rms) *rms = std::sqrt(c / double(std::max<size_t>(1, keep.size())));
    if (used) *used = int(keep.size());
    return f;
}

std::optional<AxisCircle> fitCircleOnAxis(const std::vector<ON_2dPoint>& pts0, const std::function<ON_2dPoint(const ON_3dPoint&)>& project,
                                          const ON_3dPoint& origin, const ON_3dVector& axis0, std::optional<double> h0, double r0, double seedMiddle)
{
    ON_3dVector axis = axis0;
    if (pts0.size() < 5 || !axis.Unitize()) return std::nullopt;
    ON_3dVector u;
    u.PerpendicularTo(axis);
    u.Unitize();
    const ON_3dVector v = ON_CrossProduct(axis, u);
    // At most 600 points, evenly taken.
    std::vector<ON_2dPoint> pts;
    const size_t stride = pts0.size() / 600 + 1;
    for (size_t i = 0; i < pts0.size(); i += stride) pts.push_back(pts0[i]);
    auto finite = [](const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    // Image pixels per model unit at a point, along a direction (a step small enough to be local).
    auto pxPer = [&](const ON_3dPoint& P, const ON_3dVector& d) {
        double step = 1;
        for (int k = 0; k < 12; ++k) {
            const ON_2dPoint a = project(P), b = project(P + step * d);
            if (!finite(a) || !finite(b)) return 0.0;
            const double px = a.DistanceTo(b);
            if (px > 40) step /= px / 4;
            else if (px < 0.05) step *= 20;
            else return px / step;
        }
        return 0.0;
    };
    const auto seed = fitEllipseRobust(pts, nullptr, nullptr, 1.0, seedMiddle);
    double h = h0.value_or(0), r = r0;
    if (!h0 || !(r0 > 0)) {
        ON_2dPoint c;
        double a = 0;
        if (seed) c = ON_2dPoint(seed->cx, seed->cy), a = seed->a;
        else {
            for (const ON_2dPoint& p : pts) c.x += p.x / double(pts.size()), c.y += p.y / double(pts.size());
            for (const ON_2dPoint& p : pts) a = std::max(a, p.DistanceTo(c));
        }
        if (!h0) {
            const double perAxis = pxPer(origin, axis);
            if (!(perAxis > 0)) return std::nullopt;
            const ON_2dPoint o = project(origin);
            const double reach = 3 * (o.DistanceTo(c) + a + 10) / perAxis;
            double best = 1e300;
            for (int i = 0; i <= 800; ++i) {
                const double t = -reach + 2 * reach * i / 800.0;
                const ON_2dPoint q = project(origin + t * axis);
                if (!finite(q)) continue;
                const double d = q.DistanceTo(c);
                if (d < best) best = d, h = t;
            }
        }
        if (!(r0 > 0)) {
            const ON_3dPoint P = origin + h * axis;
            const double per = std::max(pxPer(P, u), pxPer(P, v));
            if (!(per > 0)) return std::nullopt;
            r = a / per;
        }
    }
    auto polyline = [&](double hh, double rr, int samples = 96) {
        std::vector<ON_2dPoint> poly;
        poly.reserve(size_t(samples) + 1);
        const ON_3dPoint C = origin + hh * axis;
        for (int i = 0; i <= samples; ++i) {
            const double t = 2 * ON_PI * i / samples;
            poly.push_back(project(C + rr * (std::cos(t) * u + std::sin(t) * v)));
        }
        return poly;
    };
    auto distTo = [&](const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p) {
        double best = 1e300;
        for (size_t i = 0; i + 1 < poly.size(); ++i) {
            const ON_2dPoint& a = poly[i];
            const ON_2dPoint& b = poly[i + 1];
            if (!finite(a) || !finite(b)) continue;
            const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
            const double t = l2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0, 1.0) : 0;
            best = std::min(best, std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy));
        }
        return best;
    };
    std::vector<ON_2dPoint> keep = pts;
    std::vector<double> x{h, r};
    // A coarse search round the start (each point counting at most kTrunc off: the curve most points lie on wins, not a
    // compromise with a body's shoulders), unless both were given.
    if (!h0 || !(r0 > 0)) {
        std::vector<ON_2dPoint> few;
        for (size_t i = 0; i < pts.size(); i += pts.size() / 100 + 1) few.push_back(pts[i]);
        auto coarse = [&](double hh, double rr) {
            const auto poly = polyline(hh, rr, 48);
            double c = 0;
            for (const ON_2dPoint& p : few) {
                const double d = distTo(poly, p);
                c += std::min(d * d, kTrunc * kTrunc);
            }
            return c;
        };
        double best = coarse(h, r);
        const double H = 2 * std::max(r, 1e-9), R = 2.5 * std::max(r, 1e-9);
        for (int i = 0; i <= 60; ++i)
            for (int j = 1; j <= 30; ++j) {
                const double hh = h - H + 2 * H * i / 60.0, rr = R * j / 30.0;
                const double c = coarse(hh, rr);
                if (c < best) best = c, x = {hh, rr};
            }
    }
    for (int round = 0; round < 6; ++round) {
        auto cost = [&](const std::vector<double>& q) {
            if (!(q[1] > 0)) return 1e300;
            const auto poly = polyline(q[0], q[1]);
            double c = 0;
            for (const ON_2dPoint& p : keep) {
                const double d = distTo(poly, p);
                c += std::min(d * d, kTrunc * kTrunc);  // truncated: a point far off (another curve) pulls no further
            }
            return c;
        };
        const double sc = std::max(1e-9, 0.05 * x[1]);
        x = minimise(cost, x, {sc, sc}, 300);
        x = minimise(cost, x, {0.2 * sc, 0.2 * sc}, 300);
        const auto poly = polyline(x[0], x[1]);
        std::vector<ON_2dPoint> next = keepNear(pts, [&](const ON_2dPoint& p) { return distTo(poly, p); }, 1.0);
        if (next.size() < 5 || next.size() == keep.size()) break;
        keep = std::move(next);
    }
    const auto poly = polyline(x[0], x[1]);
    double c = 0;
    for (const ON_2dPoint& p : keep) c += distTo(poly, p) * distTo(poly, p);
    AxisCircle out;
    out.h = x[0], out.r = x[1], out.used = int(keep.size());
    out.rms = std::sqrt(c / double(std::max<size_t>(1, keep.size())));
    return out;
}

}  // namespace dn
