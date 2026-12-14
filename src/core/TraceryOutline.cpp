// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/TraceryOutline.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>

#include "core/Rebuild.h"
#include "core/Sdf.h"

namespace dn::tracery {

namespace {

constexpr double kPI_ = 3.14159265358979323846;

Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 mul(double k, Vec2 a) { return {k * a.x, k * a.y}; }
double dot2(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double cross2(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double norm2(Vec2 a) { return std::hypot(a.x, a.y); }
Vec2 unit2(Vec2 a)
{
    const double l = norm2(a);
    return l > 0 ? Vec2{a.x / l, a.y / l} : Vec2{0, 0};
}
Vec2 leftOf(Vec2 t) { return {-t.y, t.x}; }

// ---------------------------------------------------------------- the loops

// A loop edge with the bar on its left: at parameter t (an arc: the angle a0 + sg t; a line: the length from p0) and
// depth d into the bar.
struct OEdge {
    bool arc = false;
    Vec2 c;
    double r = 0, a0 = 0, sg = 1, sigma = -1;  // arc: radius r + sigma d at angle a0 + sg t
    Vec2 p0, dir, nb;                          // line: p0 + t dir + d nb
    double len = 0;                            // t at the end (d = 0)

    Vec2 at(double t, double d) const
    {
        if (arc) {
            const double a = a0 + sg * t, R = r + sigma * d;
            return {c.x + R * std::cos(a), c.y + R * std::sin(a)};
        }
        return add(add(p0, mul(t, dir)), mul(d, nb));
    }
    Vec2 tangent(double t) const
    {
        if (!arc) return dir;
        const double a = a0 + sg * t;
        return {-std::sin(a) * sg, std::cos(a) * sg};
    }
    Vec2 inward(double t) const { return arc ? leftOf(tangent(t)) : nb; }
    // the parameter of a point (an arc: the angle unwrapped nearest `ref`)
    double tOf(Vec2 q, double ref) const
    {
        if (!arc) return dot2(sub(q, p0), dir);
        double t = sg * (std::atan2(q.y - c.y, q.x - c.x) - a0);
        while (t - ref > kPI_) t -= 2 * kPI_;
        while (t - ref < -kPI_) t += 2 * kPI_;
        return t;
    }
    double scale() const { return arc ? r : 1.0; }  // lengths per unit of t
};

OEdge edgeOf(const ProductCurve& pc)
{
    OEdge e;
    e.arc = pc.isArc;
    if (pc.isArc) {
        e.c = pc.c;
        e.r = pc.r;
        e.a0 = pc.a0;
        e.sg = pc.sweep < 0 ? -1 : 1;
        e.len = (pc.full && std::fabs(pc.sweep) < 1e-12) ? 2 * kPI_ : std::fabs(pc.sweep);
        // bar on the left of the travel: inside the circle when it turns left (counter-clockwise)
        e.sigma = e.sg > 0 ? -1 : 1;
    } else {
        e.p0 = pc.p0;
        e.len = norm2(sub(pc.p1, pc.p0));
        e.dir = unit2(sub(pc.p1, pc.p0));
        e.nb = leftOf(e.dir);
    }
    return e;
}

ProductCurve reversedCurve(const ProductCurve& c)
{
    ProductCurve r = c;
    if (c.isArc) {
        const double sw = (c.full && std::fabs(c.sweep) < 1e-12) ? 2 * kPI_ : c.sweep;
        r.a0 = c.a0 + sw;
        r.sweep = -sw;
        r.full = false;
    } else
        std::swap(r.p0, r.p1);
    return r;
}

double curveLen(const ProductCurve& c)
{
    if (c.isArc) return c.r * ((c.full && std::fabs(c.sweep) < 1e-12) ? 2 * kPI_ : std::fabs(c.sweep));
    return norm2(sub(c.p1, c.p0));
}

bool inBar(const std::vector<BarLoop>& loops, Vec2 p)
{
    int n = 0;
    for (const BarLoop& l : loops) n += pointInLoop(l, p) ? 1 : 0;
    return n % 2 == 1;
}

// Every loop as OEdges with the bar on the left, arcs cut into pieces of at most 120 degrees (tangent joins).
struct OLoop {
    std::vector<OEdge> edges;
    double area = 0;    // signed, with the bar on the left: > 0 an outer boundary of a bar face
    bool outerEdge = false;  // an outer boundary (the bar inside)
    int face = -1;      // the bar face it bounds
    Vec2 probe;         // a point just inside the bar next to it
};

std::vector<OLoop> prepareLoops(const std::vector<BarLoop>& loops, std::string& why)
{
    std::vector<OLoop> out;
    for (const BarLoop& bl : loops) {
        if (bl.edges.empty()) continue;
        std::vector<ProductCurve> es;
        for (const ProductCurve& c : bl.edges)
            if (curveLen(c) > 1e-12) es.push_back(c);
        if (es.empty()) continue;
        // the bar on the left?
        size_t longest = 0;
        for (size_t i = 0; i < es.size(); ++i)
            if (curveLen(es[i]) > curveLen(es[longest])) longest = i;
        const OEdge e = edgeOf(es[longest]);
        const double step = std::min(1e-5 * (1 + e.scale() * e.len), 0.01 * e.scale() * e.len);
        const Vec2 mid = e.at(e.len / 2, 0);
        const Vec2 left = add(mid, mul(step, e.inward(e.len / 2)));
        const Vec2 right = sub(mid, mul(step, e.inward(e.len / 2)));
        const bool l = inBar(loops, left), r = inBar(loops, right);
        if (l == r) {
            why = "an outline loop has the bar on both sides or neither (it touches another)";
            return {};
        }
        if (!l) {
            std::reverse(es.begin(), es.end());
            for (auto& c : es) c = reversedCurve(c);
        }
        OLoop L;
        for (const ProductCurve& c : es) {
            OEdge oe = edgeOf(c);
            const int n = oe.arc ? std::max(1, int(std::ceil(oe.len / (kPI_ * 2 / 3) - 1e-9))) : 1;
            for (int k = 0; k < n; ++k) {
                OEdge piece = oe;
                if (oe.arc) {
                    piece.a0 = oe.a0 + oe.sg * oe.len * k / n;
                    piece.len = oe.len / n;
                }
                L.edges.push_back(piece);
            }
        }
        // signed area (exact for arcs): ½ ∮ x dy - y dx
        double A = 0;
        for (const OEdge& oe : L.edges) {
            if (oe.arc) {
                const double t0 = oe.a0, t1 = oe.a0 + oe.sg * oe.len;
                A += oe.r * (oe.c.x * (std::sin(t1) - std::sin(t0)) - oe.c.y * (std::cos(t1) - std::cos(t0))) + oe.r * oe.r * (t1 - t0);
            } else {
                const Vec2 a = oe.at(0, 0), b = oe.at(oe.len, 0);
                A += a.x * b.y - a.y * b.x;
            }
        }
        L.area = A / 2;
        L.outerEdge = L.area > 0;
        const OEdge& pe = L.edges[0];
        L.probe = pe.at(pe.len / 2, 0);
        out.push_back(std::move(L));
    }
    // the bar faces: each outer boundary one; a hole belongs to the smallest outer boundary round it
    std::vector<BarLoop> asBar;
    for (const OLoop& L : out) {
        BarLoop b;
        for (const OEdge& e : L.edges) {
            ProductCurve c;
            c.isArc = e.arc;
            if (e.arc) {
                c.c = e.c, c.r = e.r, c.a0 = e.a0, c.sweep = e.sg * e.len;
            } else {
                c.p0 = e.at(0, 0), c.p1 = e.at(e.len, 0);
            }
            b.edges.push_back(c);
        }
        asBar.push_back(std::move(b));
    }
    int faces = 0;
    for (OLoop& L : out)
        if (L.outerEdge) L.face = faces++;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i].outerEdge) continue;
        double best = 1e300;
        for (size_t j = 0; j < out.size(); ++j)
            if (out[j].outerEdge && out[j].area < best && pointInLoop(asBar[j], out[i].probe)) best = out[j].area, out[i].face = out[j].face;
        if (out[i].face < 0) {
            why = "an opening lies in no bar";
            return {};
        }
    }
    return out;
}

// ---------------------------------------------------------------- corners

// Where the offsets of a (ending) and b (starting) at depth d meet: the candidates.
int offsetMeets(const OEdge& a, const OEdge& b, double d, Vec2 out[2])
{
    if (!a.arc && !b.arc) {
        // dot(X, nb) = dot(p0, nb) + d for both
        const double det = cross2(a.nb, b.nb);
        if (std::fabs(det) < 1e-14) return 0;
        const double ca = dot2(a.p0, a.nb) + d, cb = dot2(b.p0, b.nb) + d;
        // X = (ca * perp(b.nb) - cb * perp(a.nb)) / det with perp(v) = (v.y, -v.x)
        out[0] = {(ca * b.nb.y - cb * a.nb.y) / det, (cb * a.nb.x - ca * b.nb.x) / det};
        return 1;
    }
    if (a.arc && b.arc) {
        const double R0 = a.r + a.sigma * d, R1 = b.r + b.sigma * d;
        const Vec2 dc = sub(b.c, a.c);
        const double D = norm2(dc);
        if (!(D > 1e-14) || D > R0 + R1 + 1e-12 * (R0 + R1) || D < std::fabs(R0 - R1) - 1e-12 * (R0 + R1)) {
            // tangent within rounding: one point
            if (D > 1e-14 && (std::fabs(D - R0 - R1) < 1e-9 * (R0 + R1) || std::fabs(D - std::fabs(R0 - R1)) < 1e-9 * (R0 + R1))) {
                const double x = (D * D + R0 * R0 - R1 * R1) / (2 * D);
                out[0] = add(a.c, mul(x / D, dc));
                return 1;
            }
            return 0;
        }
        const double x = (D * D + R0 * R0 - R1 * R1) / (2 * D);
        const double h = std::sqrt(std::max(0.0, R0 * R0 - x * x));
        const Vec2 u = mul(1 / D, dc), n = leftOf(u);
        const Vec2 m = add(a.c, mul(x, u));
        out[0] = add(m, mul(h, n));
        out[1] = sub(m, mul(h, n));
        return 2;
    }
    const OEdge& L = a.arc ? b : a;
    const OEdge& C = a.arc ? a : b;
    const double R = C.r + C.sigma * d;
    const Vec2 q = add(L.p0, mul(d, L.nb));
    const Vec2 f = sub(q, C.c);
    const double B = dot2(f, L.dir), Cc = dot2(f, f) - R * R;
    const double disc = B * B - Cc;
    if (disc < -1e-12 * (R * R + 1)) return 0;
    const double s = std::sqrt(std::max(0.0, disc));
    out[0] = add(q, mul(-B + s, L.dir));
    out[1] = add(q, mul(-B - s, L.dir));
    return 2;
}

struct OCorner {
    bool tangent = false;
    bool lines = false;  // two lines: X = K + d m
    Vec2 K, n, m;        // tangent: K + d n; lines: K + d m
    double turn = 0;     // the turn from a to b (left > 0)
    std::vector<double> ds;  // the track: depths and points
    std::vector<Vec2> xs;
    bool ok = true;
};

// The corner's point at depth d (nearest the track there).
std::optional<Vec2> cornerAt(const OCorner& k, const OEdge& a, const OEdge& b, double d)
{
    if (k.tangent) return add(k.K, mul(d, k.n));
    if (k.lines) return add(k.K, mul(d, k.m));
    if (d <= 0) return k.K;
    // the track's guess
    const auto it = std::upper_bound(k.ds.begin(), k.ds.end(), d);
    Vec2 guess;
    if (it == k.ds.end()) guess = k.xs.back();
    else {
        const size_t i = size_t(it - k.ds.begin());
        if (i == 0) guess = k.xs.front();
        else {
            const double f = (d - k.ds[i - 1]) / (k.ds[i] - k.ds[i - 1]);
            guess = add(mul(1 - f, k.xs[i - 1]), mul(f, k.xs[i]));
        }
    }
    Vec2 c[2];
    const int n = offsetMeets(a, b, d, c);
    if (n == 0) return std::nullopt;
    if (n == 1) return c[0];
    return norm2(sub(c[0], guess)) <= norm2(sub(c[1], guess)) ? c[0] : c[1];
}

// The turn from edge a into edge b (left > 0). At a cusp whether the bar comes to the point (a left turn) or the
// opening does is told by which side of a the edge b runs on just after the point (the turn's own sign is rounding).
double cornerTurn(const OEdge& a, const OEdge& b)
{
    const Vec2 ta = a.tangent(a.len), tb = b.tangent(0);
    double turn = std::atan2(cross2(ta, tb), dot2(ta, tb));
    if (std::fabs(turn) > kPI_ - 1e-6) {
        const double eps = 1e-3 * std::min(a.scale() * a.len, b.scale() * b.len);
        const Vec2 pa = a.at(a.len - eps / a.scale(), 0), pb = b.at(eps / b.scale(), 0);
        turn = cross2(ta, sub(pb, pa)) > 0 ? kPI_ : -kPI_;
    }
    return turn;
}

OCorner makeCorner(const OEdge& a, const OEdge& b, double dMax)
{
    OCorner k;
    k.K = b.at(0, 0);
    k.turn = cornerTurn(a, b);
    if (std::fabs(k.turn) < 1e-7) {
        k.tangent = true;
        k.n = b.inward(0);
        return k;
    }
    if (!a.arc && !b.arc) {
        Vec2 c[2];
        if (offsetMeets(a, b, 1.0, c) != 1) {
            k.ok = false;
            return k;
        }
        // the point at d = 1 less the point at d = 0
        Vec2 c0[2];
        offsetMeets(a, b, 0.0, c0);
        k.lines = true;
        k.m = sub(c[0], c0[0]);
        k.K = c0[0];
        return k;
    }
    // follow the meeting point out from the corner in small steps
    const int N = 96;
    Vec2 prev = k.K;
    k.ds.push_back(0);
    k.xs.push_back(k.K);
    const double len = std::max(a.scale() * a.len, b.scale() * b.len);
    for (int i = 1; i <= N; ++i) {
        const double f = double(i) / N;
        const double d = dMax * f * f;
        Vec2 c[2];
        const int n = offsetMeets(a, b, d, c);
        if (n == 0) {
            k.ok = false;
            return k;
        }
        int pick = 0;
        if (n == 2) {
            if (i == 1) {
                // first step: the edges shrink at a corner the bar turns round (a left turn), grow at the others
                auto fits = [&](Vec2 x) {
                    const double ea = a.tOf(x, a.len) - a.len, eb = b.tOf(x, 0);
                    const double slack = 1e-9 * (1 + len);
                    return k.turn > 0 ? (ea * a.scale() <= slack && eb * b.scale() >= -slack) : (ea * a.scale() >= -slack && eb * b.scale() <= slack);
                };
                const bool f0 = fits(c[0]), f1 = fits(c[1]);
                if (f0 != f1) pick = f0 ? 0 : 1;
                else pick = norm2(sub(c[0], prev)) <= norm2(sub(c[1], prev)) ? 0 : 1;
            } else
                pick = norm2(sub(c[0], prev)) <= norm2(sub(c[1], prev)) ? 0 : 1;
        }
        prev = c[pick];
        k.ds.push_back(d);
        k.xs.push_back(prev);
    }
    return k;
}

// ---------------------------------------------------------------- surfaces

// One loop edge's parameter v on its surfaces: an arc's own NURBS circle (rational quadratic spans), a line's length.
struct EdgeFrame {
    OEdge e;
    double vmin = 0, vmax = 0;
    int spans = 1;
    double alpha = 0;   // an arc's half span angle
    double vScale = 1;  // an arc: v per span (about the span's length, so (u, v) is near even for meshing)
    double vOf(double t) const
    {
        if (!e.arc) return t;
        const double g = t - vmin;
        int k = int(std::floor(g / (2 * alpha)));
        k = std::clamp(k, 0, spans - 1);
        const double psi = g - (2 * k + 1) * alpha;
        const double tau = std::tan(psi / 2) / std::tan(alpha / 2);
        return (k + (1 + tau) / 2) * vScale;
    }
    ON_Interval vDomain() const { return e.arc ? ON_Interval(0, spans * vScale) : ON_Interval(vmin, vmax); }
};

EdgeFrame frameOf(const OEdge& e, double vmin, double vmax)
{
    EdgeFrame f;
    f.e = e;
    f.vmin = vmin, f.vmax = vmax;
    if (e.arc) {
        f.spans = std::max(1, int(std::ceil((vmax - vmin) / (kPI_ / 2) - 1e-9)));
        f.alpha = (vmax - vmin) / (2 * f.spans);
        f.vScale = std::max(e.r * 2 * f.alpha, 1e-9);
    }
    return f;
}

// The surface of one section piece along one edge (exact): u the piece's own parameter, v the frame's.
std::unique_ptr<ON_NurbsSurface> pieceSurface(const EdgeFrame& f, const ON_NurbsCurve& piece)
{
    const OEdge& e = f.e;
    const int nu = piece.CVCount();
    const int ou = piece.Order();
    const int ov = e.arc ? 3 : 2;
    const int nv = e.arc ? 2 * f.spans + 1 : 2;
    auto s = std::make_unique<ON_NurbsSurface>(3, true, ou, ov, nu, nv);
    for (int i = 0; i < piece.KnotCount(); ++i) s->SetKnot(0, i, piece.Knot(i));
    if (e.arc) {
        int ki = 0;
        for (int k = 0; k <= f.spans; ++k) {
            s->SetKnot(1, ki++, k * f.vScale);
            s->SetKnot(1, ki++, k * f.vScale);
        }
    } else {
        s->SetKnot(1, 0, f.vmin);
        s->SetKnot(1, 1, f.vmax);
    }
    for (int i = 0; i < nu; ++i) {
        ON_4dPoint h;
        piece.GetCV(i, h);
        const double w = piece.IsRational() ? h.w : 1.0;
        const double d = h.x / w, z = h.y / w;
        for (int j = 0; j < nv; ++j) {
            double X, Y, W;
            if (e.arc) {
                const double ang = e.a0 + e.sg * (f.vmin + j * f.alpha);
                const bool mid = (j % 2) == 1;
                const double rr = (e.r + e.sigma * d) / (mid ? std::cos(f.alpha) : 1.0);
                X = e.c.x + rr * std::cos(ang);
                Y = e.c.y + rr * std::sin(ang);
                W = w * (mid ? std::cos(f.alpha) : 1.0);
            } else {
                const Vec2 p = e.at(j == 0 ? f.vmin : f.vmax, d);
                X = p.x, Y = p.y, W = w;
            }
            s->SetCV(i, j, ON_4dPoint(X * W, Y * W, z * W, W));
        }
    }
    return s;
}

ON_NurbsCurve to2d(const ON_NurbsCurve& c)
{
    ON_NurbsCurve o(2, c.IsRational(), c.Order(), c.CVCount());
    for (int i = 0; i < c.KnotCount(); ++i) o.SetKnot(i, c.Knot(i));
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_4dPoint h;
        c.GetCV(i, h);
        if (c.IsRational()) o.SetCV(i, ON_4dPoint(h.x, h.y, 0, h.w));
        else o.SetCV(i, ON_3dPoint(h.x, h.y, 0));
    }
    return o;
}

std::unique_ptr<ON_Curve> line2d(ON_2dPoint a, ON_2dPoint b, ON_Interval dom)
{
    auto c = std::make_unique<ON_LineCurve>(ON_2dPoint(a), ON_2dPoint(b));
    c->SetDomain(dom[0], dom[1]);
    return c;
}

// A curve through f(τ), τ in [0, 1], cubic, its knots spread evenly in τ; the ends exactly `a` and `b`. The error at
// points between the samples.
std::unique_ptr<ON_NurbsCurve> fitThrough(const std::function<ON_3dPoint(double)>& f, ON_3dPoint a, ON_3dPoint b, double target, double& err)
{
    std::unique_ptr<ON_NurbsCurve> best;
    double bestErr = 1e300;
    for (int n = 4; n <= 128; n *= 2) {
        std::vector<double> breaks, ts;
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i <= n; ++i) breaks.push_back(double(i) / n);
        const int m = 5 * n;
        for (int i = 0; i <= m; ++i) {
            const double t = double(i) / m;
            ts.push_back(t);
            pts.push_back(f(t));
        }
        pts.front() = a, pts.back() = b;
        auto c = fitCurveToSamplesWithBreaks(ts, pts, breaks, 3);
        if (!c) continue;
        c->SetCV(0, a);
        c->SetCV(c->CVCount() - 1, b);
        double e = 0;
        for (int i = 0; i < m; ++i) {
            const double t = (i + 0.5) / m;
            e = std::max(e, c->PointAt(t).DistanceTo(f(t)));
        }
        if (e < bestErr) bestErr = e, best = std::move(c);
        if (bestErr <= target) break;
    }
    err = bestErr;
    return best;
}

// τ in [0, 1] to a piece's parameter, bunched at both ends (a mitre starting at a cusp runs like √d there).
double uOfTau(const ON_Interval& dom, double tau) { return dom.ParameterAt(0.5 * (1 - std::cos(kPI_ * tau))); }

}  // namespace

// ---------------------------------------------------------------- the section's measures

double OutlineSection::reach() const { return pieces.empty() ? 0 : pieces.back().PointAtEnd().x; }
double OutlineSection::top() const { return pieces.empty() ? 0 : pieces.back().PointAtEnd().y; }
double OutlineSection::widest() const
{
    double w = 0;
    for (const auto& p : pieces) {
        ON_BoundingBox bb = p.BoundingBox();
        w = std::max(w, bb.m_max.x);
    }
    return w;
}

// ---------------------------------------------------------------- the sweep

OutlineSweepResult sweepOutlines(const std::vector<BarLoop>& barLoops, const OutlineSection& section0, const OutlineSection* outerSection,
                                 double tol)
{
    OutlineSweepResult R;
    std::string why;
    std::vector<OLoop> loops = prepareLoops(barLoops, why);
    if (loops.empty()) {
        R.why = why.empty() ? "no outline to sweep" : why;
        return R;
    }
    if (section0.pieces.empty()) {
        R.why = "no section";
        return R;
    }
    const double zTop = section0.top();
    if (outerSection && std::fabs(outerSection->top() - zTop) > 1e-9 * (1 + std::fabs(zTop))) {
        R.why = "the outer edge's section ends at another height";
        return R;
    }
    double scale = 0;
    for (const OLoop& L : loops)
        for (const OEdge& e : L.edges) {
            const Vec2 p = e.at(0, 0);
            scale = std::max({scale, std::fabs(p.x), std::fabs(p.y)});
        }
    scale = std::max(scale, 1.0);
    const double exactTol = 1e-9 * scale;
    const double fitTarget = std::max(0.02 * tol, 1e-7 * scale);

    // ---- per loop: its section, corners, frames, checks
    struct LoopWork {
        const OutlineSection* sec = nullptr;
        std::vector<OCorner> corners;  // corner i: before edge i
        std::vector<EdgeFrame> frames;
        std::vector<double> nodeD, nodeZ;  // the section's nodes
    };
    std::vector<LoopWork> work(loops.size());
    auto sectionSamples = [](const OutlineSection& s) {
        // depths along the section (nodes and points between)
        std::vector<std::pair<int, double>> v;  // piece, u
        for (size_t q = 0; q < s.pieces.size(); ++q) {
            const ON_Interval dom = s.pieces[q].Domain();
            for (int k = 0; k <= 24; ++k) v.push_back({int(q), uOfTau(dom, k / 24.0)});
        }
        return v;
    };
    for (size_t li = 0; li < loops.size(); ++li) {
        OLoop& L = loops[li];
        LoopWork& W = work[li];
        W.sec = (L.outerEdge && outerSection) ? outerSection : &section0;
        const OutlineSection& sec = *W.sec;
        for (size_t q = 0; q < sec.pieces.size(); ++q) {
            const ON_3dPoint a = sec.pieces[q].PointAtStart();
            if (q == 0) W.nodeD.push_back(a.x), W.nodeZ.push_back(a.y);
            const ON_3dPoint b = sec.pieces[q].PointAtEnd();
            W.nodeD.push_back(b.x), W.nodeZ.push_back(b.y);
        }
        const double dMax = sec.widest();
        const size_t n = L.edges.size();
        for (size_t i = 0; i < n; ++i) {
            const OEdge& a = L.edges[(i + n - 1) % n];
            const OEdge& b = L.edges[i];
            OCorner k = makeCorner(a, b, std::max(dMax, 1e-12));
            if (!k.ok) {
                R.why = "the offsets of two outline edges part at a corner";
                R.narrow = true;
                return R;
            }
            if (k.tangent) ++R.smooth;
            else ++R.mitres;
            W.corners.push_back(std::move(k));
        }
        // each edge's range at every depth, and its frame
        const auto samples = sectionSamples(sec);
        for (size_t i = 0; i < n; ++i) {
            const OEdge& e = L.edges[i];
            const OCorner& k0 = W.corners[i];
            const OCorner& k1 = W.corners[(i + 1) % n];
            const OEdge& prev = L.edges[(i + n - 1) % n];
            const OEdge& next = L.edges[(i + 1) % n];
            double vmin = 0, vmax = e.len;
            for (const auto& [q, u] : samples) {
                const double d = sec.pieces[size_t(q)].PointAt(u).x;
                if (e.arc && !(e.r + e.sigma * d > 1e-3 * e.r)) {
                    R.why = "an arc of the outline is smaller than the section is wide";
                    R.narrow = true;
                    return R;
                }
                const auto x0 = cornerAt(k0, prev, e, d), x1 = cornerAt(k1, e, next, d);
                if (!x0 || !x1) {
                    R.why = "the offsets of two outline edges part at a corner";
                    R.narrow = true;
                    return R;
                }
                const double t0 = e.tOf(*x0, 0), t1 = e.tOf(*x1, e.len);
                if (!((t1 - t0) * e.scale() > 1e-6 * scale)) {
                    R.why = "an outline edge is used up by the section";
                    R.narrow = true;
                    return R;
                }
                vmin = std::min(vmin, t0), vmax = std::max(vmax, t1);
            }
            const double margin = 0.02 * (vmax - vmin) + 1e-9;
            vmin -= margin, vmax += margin;
            if (e.arc && vmax - vmin > 2 * kPI_ * 0.98) {
                R.why = "an outline arc runs round more than a whole turn with its mitres";
                R.narrow = true;
                return R;
            }
            W.frames.push_back(frameOf(e, vmin, vmax));
        }
    }
    // ---- the section must not meet itself across a bar: the loops at their widest depth, and at the top, must not
    // cross themselves or each other
    {
        struct Seg {
            Vec2 a, b;
            size_t loop, edge;
        };
        for (int level = 0; level < 2; ++level) {
            std::vector<Seg> segs;
            for (size_t li = 0; li < loops.size(); ++li) {
                const OLoop& L = loops[li];
                const LoopWork& W = work[li];
                const double d = level == 0 ? W.sec->widest() : W.sec->reach();
                const size_t n = L.edges.size();
                for (size_t i = 0; i < n; ++i) {
                    const OEdge& e = L.edges[i];
                    const auto x0 = cornerAt(W.corners[i], L.edges[(i + n - 1) % n], e, d);
                    const auto x1 = cornerAt(W.corners[(i + 1) % n], e, L.edges[(i + 1) % n], d);
                    const double t0 = e.tOf(*x0, 0), t1 = e.tOf(*x1, e.len);
                    const int m = e.arc ? std::max(2, int(std::ceil(std::fabs(t1 - t0) / (kPI_ / 36)))) : 1;
                    Vec2 p = *x0;
                    for (int k = 1; k <= m; ++k) {
                        const Vec2 q = k == m ? *x1 : e.at(t0 + (t1 - t0) * k / m, d);
                        segs.push_back({p, q, li, i});
                        p = q;
                    }
                }
            }
            // crossings (not at shared ends)
            const double eps = 1e-9 * scale;
            std::vector<ON_BoundingBox> boxes;
            for (const Seg& s : segs)
                boxes.push_back(ON_BoundingBox(ON_3dPoint(std::min(s.a.x, s.b.x) - eps, std::min(s.a.y, s.b.y) - eps, 0),
                                               ON_3dPoint(std::max(s.a.x, s.b.x) + eps, std::max(s.a.y, s.b.y) + eps, 0)));
            std::vector<size_t> order(segs.size());
            for (size_t i = 0; i < order.size(); ++i) order[i] = i;
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return boxes[a].m_min.x < boxes[b].m_min.x; });
            for (size_t oi = 0; oi < order.size(); ++oi) {
                const size_t i = order[oi];
                for (size_t oj = oi + 1; oj < order.size(); ++oj) {
                    const size_t j = order[oj];
                    if (boxes[j].m_min.x > boxes[i].m_max.x) break;
                    if (boxes[j].m_min.y > boxes[i].m_max.y || boxes[j].m_max.y < boxes[i].m_min.y) continue;
                    const Seg& s = segs[i];
                    const Seg& t = segs[j];
                    const Vec2 r = sub(s.b, s.a), u = sub(t.b, t.a);
                    const double den = cross2(r, u);
                    if (std::fabs(den) < 1e-30) continue;
                    const Vec2 w = sub(t.a, s.a);
                    const double a = cross2(w, u) / den, b = cross2(w, r) / den;
                    const double ea = eps / std::max(norm2(r), 1e-300), eb = eps / std::max(norm2(u), 1e-300);
                    if (a > ea && a < 1 - ea && b > eb && b < 1 - eb) {
                        R.why = level == 0 ? "the section meets itself across a bar" : "the top meets itself across a bar";
                        R.narrow = true;
                        return R;
                    }
                }
            }
        }
    }

    // ---- the volume (see OutlineSweepResult::volume)
    {
        // an edge's length between its mitres at depth d, and the signed area its offset sweeps about the origin
        auto edgeAt = [&](size_t li, size_t i, double d, double& length, double& areaTerm) {
            const OLoop& L = loops[li];
            const LoopWork& W = work[li];
            const size_t n = L.edges.size();
            const OEdge& e = L.edges[i];
            const auto x0 = cornerAt(W.corners[i], L.edges[(i + n - 1) % n], e, d);
            const auto x1 = cornerAt(W.corners[(i + 1) % n], e, L.edges[(i + 1) % n], d);
            const double t0 = e.tOf(*x0, 0), t1 = e.tOf(*x1, e.len);
            if (e.arc) {
                const double R = e.r + e.sigma * d;
                length = R * (t1 - t0);
                const double p0 = e.a0 + e.sg * t0, p1 = e.a0 + e.sg * t1;
                areaTerm = R * (e.c.x * (std::sin(p1) - std::sin(p0)) - e.c.y * (std::cos(p1) - std::cos(p0))) + R * R * (p1 - p0);
            } else {
                length = t1 - t0;
                areaTerm = x0->x * x1->y - x0->y * x1->x;
            }
        };
        double V = 0, top = 0;
        const int N = 64;  // Simpson over τ (bunched at the ends, where a cusp's mitre runs like √d)
        for (size_t li = 0; li < loops.size(); ++li) {
            const LoopWork& W = work[li];
            for (size_t i = 0; i < loops[li].edges.size(); ++i) {
                double len, at;
                edgeAt(li, i, W.sec->reach(), len, at);
                top += at / 2;
                for (const ON_NurbsCurve& piece : W.sec->pieces) {
                    const ON_Interval dom = piece.Domain();
                    double sum = 0;
                    for (int k = 0; k <= N; ++k) {
                        const double tau = double(k) / N;
                        const double u = uOfTau(dom, tau);
                        const double du = dom.Length() * 0.5 * kPI_ * std::sin(kPI_ * tau);
                        ON_3dPoint p;
                        ON_3dVector dp;
                        piece.Ev1Der(u, p, dp);
                        edgeAt(li, i, p.x, len, at);
                        const double f = p.y * dp.x * du * len;
                        sum += f * (k == 0 || k == N ? 1 : (k % 2 ? 4 : 2));
                    }
                    V += sum / (3.0 * N);
                }
            }
        }
        R.topArea = top;
        R.volume = V + zTop * top;
    }

    // ---- the polysurface
    auto b = std::make_unique<ON_Brep>();
    // vertices: [loop][corner][node]
    std::vector<std::vector<std::vector<int>>> V(loops.size());
    std::vector<std::vector<std::vector<Vec2>>> VP(loops.size());
    for (size_t li = 0; li < loops.size(); ++li) {
        const OLoop& L = loops[li];
        const LoopWork& W = work[li];
        const size_t n = L.edges.size();
        V[li].resize(n);
        VP[li].resize(n);
        for (size_t i = 0; i < n; ++i)
            for (size_t j = 0; j < W.nodeD.size(); ++j) {
                const auto x = cornerAt(W.corners[i], L.edges[(i + n - 1) % n], L.edges[i], W.nodeD[j]);
                VP[li][i].push_back(*x);
                V[li][i].push_back(b->NewVertex(ON_3dPoint(x->x, x->y, W.nodeZ[j]), 0.0).m_vertex_index);
            }
    }
    // surfaces: [loop][edge][piece]
    std::vector<std::vector<std::vector<int>>> S(loops.size());
    std::vector<std::vector<std::vector<const ON_NurbsSurface*>>> SP(loops.size());
    for (size_t li = 0; li < loops.size(); ++li) {
        const LoopWork& W = work[li];
        for (size_t i = 0; i < W.frames.size(); ++i) {
            S[li].emplace_back();
            SP[li].emplace_back();
            for (const ON_NurbsCurve& piece : W.sec->pieces) {
                auto s = pieceSurface(W.frames[i], piece);
                SP[li].back().push_back(s.get());
                S[li].back().push_back(b->AddSurface(s.release()));
            }
        }
    }
    // the parameters of a corner's point on an edge's frame
    auto vAt = [&](size_t li, size_t i, bool end, Vec2 x) {
        const EdgeFrame& f = work[li].frames[i];
        return f.vOf(f.e.tOf(x, end ? f.e.len : 0));
    };
    // edges along each loop edge at every node (bottom, between pieces, top): [loop][edge][node]
    std::vector<std::vector<std::vector<int>>> E(loops.size());
    std::vector<std::vector<std::vector<std::pair<double, double>>>> EV(loops.size());  // their v range
    std::vector<std::vector<std::vector<int>>> EC(loops.size());                          // their 3D curve index
    for (size_t li = 0; li < loops.size(); ++li) {
        const LoopWork& W = work[li];
        const size_t n = loops[li].edges.size();
        E[li].resize(n), EV[li].resize(n), EC[li].resize(n);
        for (size_t i = 0; i < n; ++i) {
            const size_t i1 = (i + 1) % n;
            for (size_t j = 0; j < W.nodeD.size(); ++j) {
                const double va = vAt(li, i, false, VP[li][i][j]), vb = vAt(li, i, true, VP[li][i1][j]);
                const size_t q = j < W.sec->pieces.size() ? j : j - 1;
                const double u = j < W.sec->pieces.size() ? W.sec->pieces[q].Domain()[0] : W.sec->pieces[q].Domain()[1];
                ON_Curve* iso = SP[li][i][q]->IsoCurve(1, u);
                auto* nc = ON_NurbsCurve::Cast(iso);
                if (!nc) {
                    delete iso;
                    R.why = "an edge of the sweep could not be made";
                    return R;
                }
                nc->Trim(ON_Interval(va, vb));
                const int ci = b->AddEdgeCurve(nc);
                ON_BrepEdge& be = b->NewEdge(b->m_V[V[li][i][j]], b->m_V[V[li][i1][j]], ci);
                be.m_tolerance = exactTol;
                E[li][i].push_back(be.m_edge_index);
                EV[li][i].push_back({va, vb});
                EC[li][i].push_back(ci);
            }
        }
    }
    // mitre edges: [loop][corner][piece], with each side's trim curve (the end of edge i-1, the start of edge i)
    struct Mitre {
        int edge = -1;
        std::unique_ptr<ON_Curve> before, after;  // trims on edge i-1's and edge i's faces
    };
    std::vector<std::vector<std::vector<Mitre>>> M(loops.size());
    for (size_t li = 0; li < loops.size(); ++li) {
        const OLoop& L = loops[li];
        const LoopWork& W = work[li];
        const size_t n = L.edges.size();
        M[li].resize(n);
        for (size_t i = 0; i < n; ++i) {
            const size_t ip = (i + n - 1) % n;
            const OCorner& k = W.corners[i];
            for (size_t q = 0; q < W.sec->pieces.size(); ++q) {
                const ON_NurbsCurve& piece = W.sec->pieces[q];
                const ON_Interval dom = piece.Domain();
                Mitre mt;
                const ON_3dPoint A = b->m_V[V[li][i][q]].point, B = b->m_V[V[li][i][q + 1]].point;
                std::unique_ptr<ON_NurbsCurve> c3;
                double tolE = exactTol;
                const ON_NurbsSurface* sb = SP[li][ip][q];
                const ON_NurbsSurface* sa = SP[li][i][q];
                if (k.tangent || k.lines) {
                    // exact: the piece set up in the plane of the corner
                    const Vec2 m = k.tangent ? k.n : k.m;
                    ON_Xform x(ON_Xform::IdentityTransformation);
                    x.m_xform[0][0] = m.x, x.m_xform[0][1] = 0, x.m_xform[0][2] = 0, x.m_xform[0][3] = k.K.x;
                    x.m_xform[1][0] = m.y, x.m_xform[1][1] = 0, x.m_xform[1][2] = 0, x.m_xform[1][3] = k.K.y;
                    x.m_xform[2][0] = 0, x.m_xform[2][1] = 1, x.m_xform[2][2] = 0, x.m_xform[2][3] = 0;
                    c3 = std::make_unique<ON_NurbsCurve>(piece);
                    c3->Transform(x);
                    c3->SetDomain(0, 1);
                }
                // the parameter along a fitted mitre: its length (the 3D curve and both trims alike), so it never stalls
                // at an end (a mesher sampling it would bunch its points there); found through the piece's parameter
                // bunched at its ends, where the mitre runs like √d
                std::vector<double> sTab, tauTab;
                if (!k.lines && !k.tangent) {
                    const int NT = 512;
                    ON_3dPoint prevP;
                    double acc = 0;
                    for (int j = 0; j <= NT; ++j) {
                        const double tau = double(j) / NT;
                        const ON_3dPoint p = piece.PointAt(uOfTau(dom, tau));
                        const auto x = cornerAt(k, L.edges[ip], L.edges[i], p.x);
                        const ON_3dPoint P(x->x, x->y, p.y);
                        if (j > 0) acc += P.DistanceTo(prevP);
                        prevP = P;
                        sTab.push_back(acc);
                        tauTab.push_back(tau);
                    }
                    if (acc > 0)
                        for (double& s : sTab) s /= acc;
                    else
                        sTab = tauTab;
                }
                auto uMap = [&](double s) {
                    if (k.lines || sTab.empty()) return dom.ParameterAt(s);
                    const auto it = std::lower_bound(sTab.begin(), sTab.end(), s);
                    size_t j = size_t(it - sTab.begin());
                    j = std::clamp<size_t>(j, 1, sTab.size() - 1);
                    const double f = sTab[j] > sTab[j - 1] ? (s - sTab[j - 1]) / (sTab[j] - sTab[j - 1]) : 0;
                    return uOfTau(dom, tauTab[j - 1] + std::clamp(f, 0.0, 1.0) * (tauTab[j] - tauTab[j - 1]));
                };
                auto truth = [&](double tau) {
                    const ON_3dPoint p = piece.PointAt(uMap(tau));
                    const auto x = cornerAt(k, L.edges[ip], L.edges[i], p.x);
                    return ON_3dPoint(x->x, x->y, p.y);
                };
                if (!c3) {
                    double err = 0;
                    c3 = fitThrough(truth, A, B, fitTarget, err);
                    if (!c3) {
                        R.why = "a mitre could not be fitted";
                        return R;
                    }
                    tolE = std::max(tolE, err);
                }
                // the trims: on each side's surface, (u, v) of the mitre's points
                for (int side = 0; side < 2; ++side) {
                    const size_t ei = side == 0 ? ip : i;
                    const bool end = side == 0;
                    const ON_NurbsSurface* srf = side == 0 ? sb : sa;
                    std::unique_ptr<ON_Curve> c2;
                    if (k.tangent) {
                        const double v = work[li].frames[ei].vOf(end ? work[li].frames[ei].e.len : 0);
                        c2 = line2d(ON_2dPoint(dom[0], v), ON_2dPoint(dom[1], v), ON_Interval(0, 1));
                    } else {
                        auto uv = [&](double tau) {
                            const double u = uMap(tau);
                            const ON_3dPoint p = piece.PointAt(u);
                            const auto x = cornerAt(k, L.edges[ip], L.edges[i], p.x);
                            return ON_3dPoint(u, vAt(li, ei, end, *x), 0);
                        };
                        double err = 0;
                        // within the same distance on the surface as the edge (v runs at about the radius times the
                        // span's angle on an arc, one on a line); u runs at the section's own speed
                        const EdgeFrame& fr = work[li].frames[ei];
                        const double speedV = fr.e.arc ? (fr.e.r + W.sec->widest()) / fr.e.r : 1.0;
                        const double speedU = std::max(piece.BoundingBox().Diagonal().Length() / std::max(dom.Length(), 1e-300), 1e-12);
                        auto f2 = fitThrough(uv, uv(0), uv(1), 0.5 * fitTarget / std::max(speedV, speedU), err);
                        if (!f2) {
                            R.why = "a mitre's trim could not be fitted";
                            return R;
                        }
                        c2 = std::make_unique<ON_NurbsCurve>(to2d(*f2));
                    }
                    // how far the trim on the surface strays from the edge
                    double dev = 0;
                    for (int s = 0; s <= 32; ++s) {
                        const double t = s / 32.0;
                        const ON_3dPoint uvp = c2->PointAt(c2->Domain().ParameterAt(t));
                        dev = std::max(dev, srf->PointAt(uvp.x, uvp.y).DistanceTo(c3->PointAt(c3->Domain().ParameterAt(t))));
                    }
                    tolE = std::max(tolE, dev);
                    (side == 0 ? mt.before : mt.after) = std::move(c2);
                }
                R.fitError = std::max(R.fitError, tolE);
                const int ci = b->AddEdgeCurve(c3.release());
                ON_BrepEdge& be = b->NewEdge(b->m_V[V[li][i][q]], b->m_V[V[li][i][q + 1]], ci);
                be.m_tolerance = std::max(tolE * 1.5, exactTol);
                mt.edge = be.m_edge_index;
                M[li][i].push_back(std::move(mt));
            }
        }
    }
    auto addTrim = [&](int edge, bool rev, int loop, std::unique_ptr<ON_Curve> c2) {
        const int c2i = b->AddTrimCurve(c2.release());
        ON_BrepTrim& t = b->NewTrim(b->m_E[edge], rev, b->m_L[loop], c2i);
        t.m_type = ON_BrepTrim::mated;
        t.m_tolerance[0] = t.m_tolerance[1] = 0;
    };
    // ---- the moulding faces
    for (size_t li = 0; li < loops.size(); ++li) {
        const LoopWork& W = work[li];
        const size_t n = loops[li].edges.size();
        for (size_t i = 0; i < n; ++i) {
            const size_t i1 = (i + 1) % n;
            for (size_t q = 0; q < W.sec->pieces.size(); ++q) {
                const ON_NurbsCurve& piece = W.sec->pieces[q];
                const ON_Interval dom = piece.Domain();
                ON_BrepFace& f = b->NewFace(S[li][i][q]);
                const int fi = f.m_face_index;
                // outward: the section's left (back towards the opening and up)
                const double um = dom.ParameterAt(0.5);
                ON_3dVector tq = piece.TangentAt(um);
                const EdgeFrame& fr = W.frames[i];
                const double vm = 0.5 * (EV[li][i][q].first + EV[li][i][q].second);
                ON_3dPoint P;
                ON_3dVector Su, Sv;
                SP[li][i][q]->Ev1Der(um, vm, P, Su, Sv);
                const double tm = fr.e.len / 2;
                const Vec2 nb = fr.e.inward(tm);
                const ON_3dVector out(-tq.y * nb.x, -tq.y * nb.y, tq.x);
                b->m_F[fi].m_bRev = ON_CrossProduct(Su, Sv) * out < 0;
                const int lp = b->NewLoop(ON_BrepLoop::outer, b->m_F[fi]).m_loop_index;
                // (ua, vS) -> (ub, vS) along the start mitre, -> (ub, vE) along the top, -> (ua, vE) back down the end
                // mitre, -> (ua, vS) along the bottom
                addTrim(M[li][i][q].edge, false, lp, std::move(M[li][i][q].after));
                {
                    const auto [va, vb] = EV[li][i][q + 1];
                    addTrim(E[li][i][q + 1], false, lp, line2d(ON_2dPoint(dom[1], va), ON_2dPoint(dom[1], vb), ON_Interval(va, vb)));
                }
                {
                    // the end mitre's trim was made from the bottom up: here it runs down, against its edge
                    std::unique_ptr<ON_Curve> c2 = std::move(M[li][i1][q].before);
                    c2->Reverse();
                    addTrim(M[li][i1][q].edge, true, lp, std::move(c2));
                }
                {
                    const auto [va, vb] = EV[li][i][q];
                    addTrim(E[li][i][q], true, lp, line2d(ON_2dPoint(dom[0], vb), ON_2dPoint(dom[0], va), ON_Interval(va, vb)));
                }
                ++R.faces;
            }
        }
    }
    // ---- the flat bottom and top: one face each per bar face
    int nFaces = 0;
    for (const OLoop& L : loops) nFaces = std::max(nFaces, L.face + 1);
    for (int level = 0; level < 2; ++level) {
        for (int face = 0; face < nFaces; ++face) {
            // extents
            ON_BoundingBox bb;
            for (size_t li = 0; li < loops.size(); ++li)
                if (loops[li].face == face)
                    for (size_t i = 0; i < loops[li].edges.size(); ++i) {
                        const int j = level == 0 ? 0 : int(work[li].nodeD.size()) - 1;
                        const ON_Curve* c = b->m_C3[EC[li][i][size_t(j)]];
                        bb.Union(c->BoundingBox());
                    }
            if (!bb.IsValid()) continue;
            const double z = level == 0 ? work[0].nodeZ.front() : zTop;
            const double pad = 1e-3 * (bb.Diagonal().Length() + 1);
            ON_Plane pl(ON_3dPoint(0, 0, z), ON_3dVector::ZAxis);
            auto* ps = new ON_PlaneSurface(pl);
            ps->SetExtents(0, ON_Interval(bb.m_min.x - pad, bb.m_max.x + pad), true);
            ps->SetExtents(1, ON_Interval(bb.m_min.y - pad, bb.m_max.y + pad), true);
            const int si = b->AddSurface(ps);
            ON_BrepFace& f = b->NewFace(si);
            const int fi = f.m_face_index;
            b->m_F[fi].m_bRev = level == 0;  // the bottom faces down
            // the outer boundary first
            for (int pass = 0; pass < 2; ++pass)
                for (size_t li = 0; li < loops.size(); ++li) {
                    if (loops[li].face != face || loops[li].outerEdge != (pass == 0)) continue;
                    const int lp = b->NewLoop(pass == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, b->m_F[fi]).m_loop_index;
                    const size_t j = level == 0 ? 0 : work[li].nodeD.size() - 1;
                    for (size_t i = 0; i < loops[li].edges.size(); ++i) {
                        const ON_NurbsCurve* c3 = ON_NurbsCurve::Cast(b->m_C3[EC[li][i][j]]);
                        auto c2 = std::make_unique<ON_NurbsCurve>(to2d(*c3));
                        addTrim(E[li][i][j], false, lp, std::move(c2));
                    }
                }
            ++R.faces;
        }
    }
    for (int vi = 0; vi < b->m_V.Count(); ++vi) {
        double t = 0;
        ON_BrepVertex& v = b->m_V[vi];
        for (int k = 0; k < v.m_ei.Count(); ++k) t = std::max(t, b->m_E[v.m_ei[k]].m_tolerance);
        v.m_tolerance = t;
    }
    b->SetTrimIsoFlags();
    b->SetTrimTypeFlags(false);
    for (int fi = 0; fi < b->m_F.Count(); ++fi) b->SetTrimBoundingBoxes(b->m_F[fi], true);
    R.loops = int(loops.size());
    R.edges = b->m_E.Count();
    ON_wString log;
    ON_TextLog tl(log);
    if (!b->IsValid(&tl)) {
        ON_String s(log);
        std::string text = s.Array() ? s.Array() : "";
        R.why = "the swept outline is not a valid polysurface" + (text.empty() ? std::string() : ": " + text.substr(0, 300));
        return R;
    }
    R.brep = std::move(b);
    return R;
}

// ---------------------------------------------------------------- the field

struct OutlineField::Impl {
    std::vector<OEdge> edges;
    std::vector<int> outerOf;  // per edge: 1 when on an outer edge (its own section)
    std::vector<int> prevOf, nextOf;  // per edge: its neighbours in its loop
    std::vector<int> convexAtStart;   // per edge: the bar turns round the corner at its start
    std::vector<std::vector<ON_2dPoint>> section, outerSection;  // closed polygons in (d, z)
    double zTop = 0, reach = 0, cover = 0;
    // buckets
    double x0 = 0, y0 = 0, cell = 1;
    int nx = 1, ny = 1;
    std::vector<std::vector<int>> at;
    bool good = false;
};

namespace {

std::vector<ON_2dPoint> sectionPolygon(const OutlineSection& s, double far)
{
    std::vector<ON_2dPoint> p;
    for (const ON_NurbsCurve& c : s.pieces) {
        const int n = c.IsLinear(1e-12) ? 1 : 32;
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint q = c.PointAt(c.Domain().ParameterAt(double(i) / n));
            p.push_back(ON_2dPoint(q.x, q.y));
        }
    }
    const ON_3dPoint e = s.pieces.back().PointAtEnd();
    p.push_back(ON_2dPoint(e.x, e.y));
    p.push_back(ON_2dPoint(far, e.y));
    p.push_back(ON_2dPoint(far, 0));
    const ON_3dPoint st = s.pieces.front().PointAtStart();
    if (st.y > 0) p.push_back(ON_2dPoint(st.x, 0));
    return p;
}

// The distance from a point to an edge (d = 0) and the nearest parameter.
double edgeDistance(const OEdge& e, Vec2 p, double& t)
{
    if (e.arc) {
        const double a = std::atan2(p.y - e.c.y, p.x - e.c.x);
        double tt = e.sg * (a - e.a0);
        while (tt < 0) tt += 2 * kPI_;
        while (tt >= 2 * kPI_) tt -= 2 * kPI_;
        if (tt <= e.len) {
            t = tt;
            return std::fabs(norm2(sub(p, e.c)) - e.r);
        }
        const double d0 = norm2(sub(p, e.at(0, 0))), d1 = norm2(sub(p, e.at(e.len, 0)));
        t = d0 <= d1 ? 0 : e.len;
        return std::min(d0, d1);
    }
    t = std::clamp(dot2(sub(p, e.p0), e.dir), 0.0, e.len);
    return norm2(sub(p, e.at(t, 0)));
}

}  // namespace

OutlineField::OutlineField(const std::vector<BarLoop>& loops0, const OutlineSection& section, const OutlineSection* outerSection, double deepest)
    : m(std::make_unique<Impl>())
{
    std::string why;
    std::vector<OLoop> loops = prepareLoops(loops0, why);
    if (loops.empty() || section.pieces.empty()) return;
    m->zTop = section.top();
    m->reach = std::max(section.widest(), outerSection ? outerSection->widest() : 0.0);
    // the section's polygon runs on flat at the top far past any point of the bar (deeper than the region is wide)
    ON_BoundingBox ext;
    for (const OLoop& L : loops)
        for (const OEdge& e : L.edges) {
            const Vec2 p = e.at(0, 0);
            ext.Set(ON_3dPoint(p.x, p.y, 0), true);
            if (e.arc) ext.Set(ON_3dPoint(e.c.x + e.r, e.c.y + e.r, 0), true), ext.Set(ON_3dPoint(e.c.x - e.r, e.c.y - e.r, 0), true);
        }
    const double far = 4 * m->reach + 2 * ext.Diagonal().Length() + 1;
    m->section = {sectionPolygon(section, far)};
    if (outerSection && !outerSection->pieces.empty()) m->outerSection = {sectionPolygon(*outerSection, far)};
    ON_BoundingBox all;
    for (const OLoop& L : loops) {
        const int first = int(m->edges.size()), n = int(L.edges.size());
        for (int i = 0; i < n; ++i) {
            m->edges.push_back(L.edges[size_t(i)]);
            m->outerOf.push_back(L.outerEdge && outerSection ? 1 : 0);
            m->prevOf.push_back(first + (i + n - 1) % n);
            m->nextOf.push_back(first + (i + 1) % n);
            m->convexAtStart.push_back(cornerTurn(L.edges[size_t((i + n - 1) % n)], L.edges[size_t(i)]) > 0 ? 1 : 0);
        }
    }
    std::vector<ON_BoundingBox> boxes;
    const double reach = std::max(2 * m->reach + m->zTop, 1.5 * deepest) + 1e-9;
    m->cover = reach;  // every edge within this of a point is in the point's bucket
    for (const OEdge& e : m->edges) {
        ON_BoundingBox bb;
        const int k = e.arc ? 16 : 1;
        for (int i = 0; i <= k; ++i) {
            const Vec2 p = e.at(e.len * i / k, 0);
            bb.Set(ON_3dPoint(p.x, p.y, 0), true);
        }
        bb.m_min -= ON_3dVector(reach, reach, 0);
        bb.m_max += ON_3dVector(reach, reach, 0);
        boxes.push_back(bb);
        all.Union(bb);
    }
    m->x0 = all.m_min.x, m->y0 = all.m_min.y;
    m->cell = std::max(0.25 * reach, std::max(all.m_max.x - all.m_min.x, all.m_max.y - all.m_min.y) / 200);
    m->nx = std::max(1, int(std::ceil((all.m_max.x - all.m_min.x) / m->cell)) + 1);
    m->ny = std::max(1, int(std::ceil((all.m_max.y - all.m_min.y) / m->cell)) + 1);
    m->at.assign(size_t(m->nx * m->ny), {});
    for (size_t i = 0; i < boxes.size(); ++i) {
        const int i0 = std::clamp(int((boxes[i].m_min.x - m->x0) / m->cell), 0, m->nx - 1), i1 = std::clamp(int((boxes[i].m_max.x - m->x0) / m->cell), 0, m->nx - 1);
        const int j0 = std::clamp(int((boxes[i].m_min.y - m->y0) / m->cell), 0, m->ny - 1), j1 = std::clamp(int((boxes[i].m_max.y - m->y0) / m->cell), 0, m->ny - 1);
        for (int a = i0; a <= i1; ++a)
            for (int c = j0; c <= j1; ++c) m->at[size_t(a * m->ny + c)].push_back(int(i));
    }
    m->good = true;
}

OutlineField::~OutlineField() = default;
double OutlineField::top() const { return m->zTop; }
bool OutlineField::ok() const { return m->good; }

double OutlineField::operator()(double x, double y, double z) const
{
    const double far = 2 * m->reach + m->zTop + 1;
    if (!m->good) return far;
    const int a = int(std::floor((x - m->x0) / m->cell)), c = int(std::floor((y - m->y0) / m->cell));
    if (a < 0 || c < 0 || a >= m->nx || c >= m->ny) return far;
    const Vec2 p{x, y};
    // the nearest edge, and whether p is in the bar (on the edge's left; at a corner, by both edges)
    double best = 1e300, bestT = 0;
    int bi = -1;
    for (int i : m->at[size_t(a * m->ny + c)]) {
        double t;
        const double d = edgeDistance(m->edges[size_t(i)], p, t);
        if (d < best - 1e-15) best = d, bestT = t, bi = i;
    }
    // nothing in the bucket within its cover: the true nearest edge may lie elsewhere, but farther than any point of the
    // bar lies from its edges: outside
    if (bi < 0 || best > m->cover) return far;
    const OEdge& e = m->edges[size_t(bi)];
    const Vec2 q = e.at(bestT, 0);
    const Vec2 w = sub(p, q);
    double side = dot2(w, e.inward(bestT));
    const double tiny = 1e-12 * (1 + std::fabs(x) + std::fabs(y));
    if ((bestT <= tiny || bestT >= e.len - tiny) && norm2(w) > 0) {
        // at an end: the other edge there decides as well (a corner the bar turns round: in when in front of both;
        // else in when in front of either)
        const int other = bestT <= tiny ? m->prevOf[size_t(bi)] : m->nextOf[size_t(bi)];
        if (other >= 0 && other < int(m->edges.size())) {
            const OEdge& o = m->edges[size_t(other)];
            const double to = bestT <= tiny ? o.len : 0;
            if (norm2(sub(o.at(to, 0), q)) < 1e-9 * (1 + norm2(q))) {
                const double so = dot2(w, o.inward(to));
                const bool convex = m->convexAtStart[size_t(bestT <= tiny ? bi : other)] != 0;
                bool in = convex ? (side > 0 && so > 0) : (side > 0 || so > 0);
                const double wl = norm2(w);
                if (std::fabs(side) < 1e-9 * wl && std::fabs(so) < 1e-9 * wl) {
                    // straight out of a cusp's point: the bar lies behind the point (its own spike), or round it
                    const Vec2 ta = bestT <= tiny ? o.tangent(o.len) : e.tangent(e.len);
                    in = convex ? dot2(w, ta) < 0 : dot2(w, ta) > 0;
                }
                side = in ? std::max(std::fabs(side), 1e-300) : -std::max(std::fabs(side), 1e-300);
            }
        }
    }
    const double D = side >= 0 ? best : -best;
    const auto& poly = (m->outerOf[size_t(bi)] && !m->outerSection.empty()) ? m->outerSection : m->section;
    return sdfLoops2D(poly, ON_2dPoint(D, z));
}

}  // namespace dn::tracery
