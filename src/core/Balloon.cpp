// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Balloon.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "core/Document.h"
#include "core/History.h"
#include "core/PrimitiveShape.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDSweep.h"

namespace dn {

namespace {

const wchar_t* const kKind = L"DNURBS.Balloon";               // "tube" or "sphere"
const wchar_t* const kRadius = L"DNURBS.Balloon.Radius";
const wchar_t* const kClosed = L"DNURBS.Balloon.Closed";
const wchar_t* const kCaps = L"DNURBS.Balloon.Caps";          // "11": start, end
const wchar_t* const kCurve = L"DNURBS.Balloon.Curve";        // the centerline's kind
const wchar_t* const kThrough = L"DNURBS.Balloon.Through";
const wchar_t* const kPath = L"DNURBS.Balloon.Path";
const wchar_t* const kCenter = L"DNURBS.Balloon.Center";
const wchar_t* const kCenterline = L"DNURBS.BalloonCenterline";  // on a centerline: its kind
const wchar_t* const kMaterial = L"DNURBS.Balloon.Material";

constexpr double kPi = 3.14159265358979323846;

std::string narrow(const ON_wString& w)
{
    const ON_String s(w);
    return std::string(static_cast<const char*>(s));
}
ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }

std::string userString(const ON_Object& o, const wchar_t* key)
{
    ON_wString v;
    return o.GetUserString(key, v) ? narrow(v) : std::string();
}

std::string pointsText(const std::vector<ON_3dPoint>& pts)
{
    std::string out;
    char b[96];
    for (const ON_3dPoint& p : pts) {
        std::snprintf(b, sizeof b, "%s%.10g,%.10g,%.10g", out.empty() ? "" : ";", p.x, p.y, p.z);
        out += b;
    }
    return out;
}
std::vector<ON_3dPoint> pointsOf(const std::string& text)
{
    std::vector<ON_3dPoint> out;
    std::stringstream ss(text);
    std::string item;
    while (std::getline(ss, item, ';')) {
        double x = 0, y = 0, z = 0;
        if (std::sscanf(item.c_str(), "%lf,%lf,%lf", &x, &y, &z) == 3) out.emplace_back(x, y, z);
    }
    return out;
}

// ---- Catmull-Rom pieces as Bezier pieces

// The Hermite tangents of the piece from x1 to x2 (with x0 before, x3 after), for a piece run over [0, 1].
void pieceTangents(const ON_3dPoint& x0, const ON_3dPoint& x1, const ON_3dPoint& x2, const ON_3dPoint& x3, BalloonCurve kind,
                   ON_3dVector& t1, ON_3dVector& t2)
{
    if (kind == BalloonCurve::CatmullRom) {
        t1 = 0.5 * (x2 - x0);
        t2 = 0.5 * (x3 - x1);
        return;
    }
    // Non-uniform: the knot steps the distances to the power 0.5 (centripetal) or 1 (chordal); the Barry-Goldman
    // tangents, scaled to the piece's own [0, 1].
    const double pw = kind == BalloonCurve::Centripetal ? 0.5 : 1.0;
    double d0 = std::pow(x0.DistanceTo(x1), pw), d1 = std::pow(x1.DistanceTo(x2), pw), d2 = std::pow(x2.DistanceTo(x3), pw);
    if (d1 < 1e-4) d1 = 1.0;
    if (d0 < 1e-4) d0 = d1;
    if (d2 < 1e-4) d2 = d1;
    t1 = ((x1 - x0) / d0 - (x2 - x0) / (d0 + d1) + (x2 - x1) / d1) * d1;
    t2 = ((x2 - x1) / d1 - (x3 - x1) / (d1 + d2) + (x3 - x2) / d2) * d1;
}

// Douglas-Peucker on an open polyline, the ends kept.
std::vector<ON_3dPoint> simplified(const std::vector<ON_3dPoint>& pts, double eps)
{
    if (pts.size() <= 2) return pts;
    std::vector<char> keep(pts.size(), 0);
    keep.front() = keep.back() = 1;
    std::vector<std::pair<size_t, size_t>> stack{{0, pts.size() - 1}};
    while (!stack.empty()) {
        auto [a, b] = stack.back();
        stack.pop_back();
        if (b <= a + 1) continue;
        double worst = -1;
        size_t at = a;
        const ON_Line seg(pts[a], pts[b]);
        for (size_t i = a + 1; i < b; ++i) {
            double t = 0;
            seg.ClosestPointTo(pts[i], &t);
            t = std::clamp(t, 0.0, 1.0);
            const double d = pts[i].DistanceTo(seg.PointAt(t));
            if (d > worst) worst = d, at = i;
        }
        if (worst > eps) {
            keep[at] = 1;
            stack.push_back({a, at});
            stack.push_back({at, b});
        }
    }
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < pts.size(); ++i)
        if (keep[i]) out.push_back(pts[i]);
    return out;
}

// Points closer than `minDistance` to the last kept one dropped (the last point kept as the end).
std::vector<ON_3dPoint> deduped(const std::vector<ON_3dPoint>& pts, double minDistance)
{
    if (pts.empty()) return {};
    std::vector<ON_3dPoint> out{pts.front()};
    for (size_t i = 1; i < pts.size(); ++i)
        if (pts[i].DistanceTo(out.back()) > minDistance) out.push_back(pts[i]);
    if (out.size() == 1 && pts.size() > 1) out.push_back(pts.back());
    return out;
}

// v turned by the least rotation that takes the unit vector a to b (they are not opposite).
ON_3dVector turned(const ON_3dVector& v, const ON_3dVector& a, const ON_3dVector& b)
{
    const ON_3dVector h = a + b;
    const double hh = h * h;
    if (hh < 1e-12) return v;
    // Two reflections: across a, then across the bisector.
    const ON_3dVector w = v - 2 * (v * a) * a;
    return w - (2 / hh) * (w * h) * h;
}

ON_3dVector anyPerpendicular(const ON_3dVector& t)
{
    // The axis least along the tangent, made square to it (so a tube in the XY plane has its seam up).
    ON_3dVector a = std::abs(t.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::XAxis;
    ON_3dVector n = a - (a * t) * t;
    if (!n.Unitize()) n.PerpendicularTo(t), n.Unitize();
    return n;
}

}  // namespace

// ---------------------------------------------------------------- centerlines

const char* balloonCurveName(BalloonCurve c)
{
    return c == BalloonCurve::Centripetal ? "Centripetal" : c == BalloonCurve::Chordal ? "Chordal" : "CatmullRom";
}

std::optional<BalloonCurve> balloonCurveNamed(const std::string& name)
{
    std::string n;
    for (char ch : name)
        if (std::isalnum(static_cast<unsigned char>(ch))) n += char(std::tolower(static_cast<unsigned char>(ch)));
    if (n.empty()) return std::nullopt;
    auto starts = [&](const char* w) { return std::string(w).rfind(n, 0) == 0; };
    if (starts("catmullrom") || n == "uniform") return BalloonCurve::CatmullRom;
    if (starts("centripetal")) return BalloonCurve::Centripetal;
    if (starts("chordal")) return BalloonCurve::Chordal;
    return std::nullopt;
}

std::unique_ptr<ON_NurbsCurve> balloonCenterline(const std::vector<ON_3dPoint>& in, bool closed, BalloonCurve kind)
{
    std::vector<ON_3dPoint> pts = deduped(in, 1e-12);
    if (closed && pts.size() > 3 && pts.front().DistanceTo(pts.back()) < 1e-12) pts.pop_back();
    const int n = int(pts.size());
    if (n < 2 || (closed && n < 3)) return nullptr;
    const int pieces = closed ? n : n - 1;
    auto at = [&](int i) -> ON_3dPoint {
        if (closed) return pts[size_t(((i % n) + n) % n)];
        if (i < 0) return pts[0] + (pts[0] - pts[1]);  // the ends continued straight
        if (i >= n) return pts[size_t(n - 1)] + (pts[size_t(n - 1)] - pts[size_t(n - 2)]);
        return pts[size_t(i)];
    };
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, 3 * pieces + 1);
    for (int i = 0; i < pieces; ++i) {
        const ON_3dPoint x0 = at(i - 1), x1 = at(i), x2 = at(i + 1), x3 = at(i + 2);
        ON_3dVector t1, t2;
        pieceTangents(x0, x1, x2, x3, kind, t1, t2);
        c->SetCV(3 * i, x1);
        c->SetCV(3 * i + 1, x1 + t1 / 3.0);
        c->SetCV(3 * i + 2, x2 - t2 / 3.0);
    }
    c->SetCV(3 * pieces, closed ? pts[0] : pts[size_t(n - 1)]);
    // Knots 0,0,0, 1,1,1, ..., pieces,pieces,pieces: each piece a Bezier over [i, i+1].
    for (int k = 0; k < c->KnotCount(); ++k) c->SetKnot(k, double(k / 3));
    c->SetUserString(kCenterline, wide(balloonCurveName(kind)));
    return c;
}

std::optional<BalloonCurve> balloonCurveOf(const ON_Curve& c)
{
    const std::string v = userString(c, kCenterline);
    return v.empty() ? std::nullopt : balloonCurveNamed(v);
}

std::vector<ON_3dPoint> balloonThroughPoints(const ON_Curve& c, double radius)
{
    const bool closed = c.IsClosed() != 0;
    if (const auto* nc = ON_NurbsCurve::Cast(&c); nc && balloonCurveOf(c) && nc->Order() == 4 && !nc->IsRational() &&
                                                  (nc->CVCount() - 1) % 3 == 0 && nc->CVCount() >= 4) {
        // Still in its pieces (knots in threes): the points between them.
        bool pieces = true;
        for (int k = 0; k + 2 < nc->KnotCount() && pieces; k += 3)
            pieces = nc->Knot(k) == nc->Knot(k + 1) && nc->Knot(k) == nc->Knot(k + 2);
        if (pieces) {
            std::vector<ON_3dPoint> out;
            for (int i = 0; i < nc->CVCount(); i += 3) {
                ON_3dPoint p;
                nc->GetCV(i, p);
                out.push_back(p);
            }
            if (closed && out.size() > 3) out.pop_back();
            return out;
        }
    }
    // Any other curve: sampled, thinned within a small part of the radius.
    const BalloonPath path = balloonPath(c);
    const double r = std::max(radius, 1e-9);
    std::vector<ON_3dPoint> pts;
    const int n = std::clamp(int(std::ceil(path.length() / (0.3 * r))) + 1, 8, 400);
    for (int i = 0; i <= n; ++i) pts.push_back(path.pointAt(path.length() * i / n));
    pts = deduped(simplified(pts, 0.035 * r), 0.018 * r);
    if (closed && pts.size() > 3 && pts.front().DistanceTo(pts.back()) < 0.05 * r) pts.pop_back();
    return pts;
}

// ---------------------------------------------------------------- paths

BalloonPath balloonPath(const std::vector<ON_3dPoint>& polyline, bool closed)
{
    BalloonPath p;
    p.closed = closed;
    p.pts = polyline;
    if (closed && !p.pts.empty() && p.pts.front().DistanceTo(p.pts.back()) > 0) p.pts.push_back(p.pts.front());
    p.at.assign(p.pts.size(), 0.0);
    for (size_t i = 1; i < p.pts.size(); ++i) p.at[i] = p.at[i - 1] + p.pts[i].DistanceTo(p.pts[i - 1]);
    return p;
}

BalloonPath balloonPath(const ON_Curve& c)
{
    // Even in each span's parameter, finely enough that the polyline's length is the curve's to well under 0.1 %.
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> sv(size_t(spans) + 1);
    c.GetSpanVector(sv.data());
    const int per = std::max(24, 192 / spans);
    std::vector<ON_3dPoint> pts;
    for (int s = 0; s < spans; ++s)
        for (int k = 0; k < per; ++k) pts.push_back(c.PointAt(sv[size_t(s)] + (sv[size_t(s) + 1] - sv[size_t(s)]) * k / per));
    pts.push_back(c.PointAtEnd());
    const bool closed = c.IsClosed() != 0;
    if (closed) pts.back() = pts.front();
    BalloonPath p = balloonPath(pts, false);
    p.closed = closed;
    return p;
}

ON_3dPoint BalloonPath::pointAt(double s) const
{
    if (pts.empty()) return ON_3dPoint::UnsetPoint;
    const double L = length();
    if (closed && L > 0) s = std::fmod(std::fmod(s, L) + L, L);
    s = std::clamp(s, 0.0, L);
    const auto it = std::upper_bound(at.begin(), at.end(), s);
    if (it == at.end()) return pts.back();
    const size_t i = size_t(std::max<std::ptrdiff_t>(1, it - at.begin()));
    const double a = at[i - 1], b = at[i];
    const double t = b > a ? (s - a) / (b - a) : 0;
    return pts[i - 1] + t * (pts[i] - pts[i - 1]);
}

ON_3dVector BalloonPath::tangentAt(double s) const
{
    const double L = length();
    const double h = std::max(L * 1e-3, 1e-9);
    double a = s - h, b = s + h;
    if (!closed) a = std::max(0.0, a), b = std::min(L, b);
    ON_3dVector t = pointAt(b) - pointAt(a);
    if (!t.Unitize() && pts.size() > 1) {
        t = pts.back() - pts.front();
        t.Unitize();
    }
    return t;
}

double BalloonPath::nearest(const ON_3dPoint& p, double* distance) const
{
    double best = 1e300, along = 0;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const ON_Line seg(pts[i], pts[i + 1]);
        double t = 0;
        if (!seg.ClosestPointTo(p, &t)) t = 0;
        t = std::clamp(t, 0.0, 1.0);
        const double d = p.DistanceTo(seg.PointAt(t));
        if (d < best) best = d, along = at[i] + t * (at[i + 1] - at[i]);
    }
    if (distance) *distance = pts.size() == 1 ? p.DistanceTo(pts[0]) : best;
    return along;
}

// ---------------------------------------------------------------- rings along a path

BalloonRings balloonRings(const BalloonPath& path, double radius, double step)
{
    BalloonRings out;
    out.closed = path.closed;
    std::vector<ON_3dPoint> p;
    for (const ON_3dPoint& q : path.pts)
        if (p.empty() || q.DistanceTo(p.back()) > 1e-9 * radius) p.push_back(q);
    if (p.size() < 2 || !(radius > 0) || !(step > 0)) return out;
    if (!path.closed) {
        // A centerline that hardly leaves one straight piece (a jitter, or out and back again) beside its radius is that
        // piece: following its turns would only fold the surface over itself.
        ON_3dPoint a = p.front(), b = a;
        for (int pass = 0; pass < 3; ++pass) {  // the farthest pair, near enough
            for (const ON_3dPoint& q : p)
                if (q.DistanceTo(a) > b.DistanceTo(a)) b = q;
            std::swap(a, b);
        }
        if (p.front().DistanceTo(b) < p.front().DistanceTo(a)) std::swap(a, b);
        double off = 0;
        const ON_Line chord(a, b);
        for (const ON_3dPoint& q : p) off = std::max(off, q.DistanceTo(chord.ClosestPointTo(q)));
        if (off < 0.12 * radius) p = {a, b};
    }
    // The path followed finely: along it, and turning on the spot at a corner. `u` counts the way of the tube's outer
    // side, the length and the radius times the turning, so rings even in u are even where the surface is widest.
    struct Knot {
        double u;
        ON_3dPoint p;
        ON_3dVector t, n;
    };
    std::vector<Knot> k;
    const size_t segs = p.size() - 1;
    std::vector<ON_3dVector> d(segs);
    for (size_t i = 0; i < segs; ++i) d[i] = p[i + 1] - p[i], d[i].Unitize();
    auto angle = [](const ON_3dVector& a, const ON_3dVector& b) { return std::atan2(ON_CrossProduct(a, b).Length(), a * b); };
    auto push = [&](const ON_3dPoint& at, const ON_3dVector& t) {
        if (k.empty()) {
            k.push_back({0, at, t, anyPerpendicular(t)});
            return;
        }
        const Knot& e = k.back();
        k.push_back({e.u + at.DistanceTo(e.p) + radius * angle(e.t, t), at, t, turned(e.n, e.t, t)});
    };
    constexpr double kCorner = 20 * kPi / 180, kTurn = 5 * kPi / 180;
    auto vertex = [&](const ON_3dPoint& at, const ON_3dVector& in, const ON_3dVector& back) {
        const double a = angle(in, back);
        if (a < kCorner) {
            ON_3dVector t = in + back;
            t.Unitize();
            push(at, t);
            return;
        }
        ON_3dVector side = back - (back * in) * in;  // the turn's plane
        if (!side.Unitize()) side = anyPerpendicular(in);
        const int n = int(std::ceil(a / kTurn));
        for (int i = 0; i <= n; ++i) push(at, std::cos(a * i / n) * in + std::sin(a * i / n) * side);
    };
    // An open end's tangent carries on the turning next to it.
    auto endTangent = [&](const ON_3dVector& own, const ON_3dVector& next) {
        if (angle(own, next) >= kCorner) return own;
        ON_3dVector m = own + next;
        m.Unitize();
        return 2 * (own * m) * own - m;
    };
    if (path.closed) {
        // From the middle of the turn at the seam round to it again.
        ON_3dVector t = d[segs - 1] + d[0];
        const bool smooth = angle(d[segs - 1], d[0]) < kCorner && t.Unitize();
        push(p[0], smooth ? t : d[0]);
        for (size_t i = 1; i < segs; ++i) vertex(p[i], d[i - 1], d[i]);
        if (smooth) push(p[segs], t);
        else vertex(p[segs], d[segs - 1], d[0]);
    } else {
        push(p[0], segs > 1 ? endTangent(d[0], d[1]) : d[0]);
        for (size_t i = 1; i < segs; ++i) vertex(p[i], d[i - 1], d[i]);
        push(p[segs], segs > 1 ? endTangent(d[segs - 1], d[segs - 2]) : d[segs - 1]);
    }
    const double U = k.back().u;
    out.way = U;
    const int steps = std::clamp(int(std::ceil(U / (step * radius) - 1e-9)), path.closed ? 4 : 1, 1200);
    // A closed one: the twist left at the end spread evenly, so its last ring meets its first.
    double twist = 0;
    if (path.closed) {
        const ON_3dVector b0 = ON_CrossProduct(k[0].t, k[0].n);
        twist = std::atan2(k.back().n * b0, k.back().n * k[0].n);
    }
    size_t at = 0;
    auto ringAt = [&](double u) {
        while (at + 2 < k.size() && k[at + 1].u < u) ++at;
        const Knot &a = k[at], &b = k[at + 1];
        const double f = b.u > a.u ? std::clamp((u - a.u) / (b.u - a.u), 0.0, 1.0) : 0;
        BalloonRing g;
        g.center = a.p + f * (b.p - a.p);
        g.t = (1 - f) * a.t + f * b.t;
        if (!g.t.Unitize()) g.t = a.t;
        g.n = (1 - f) * a.n + f * b.n;
        g.n = g.n - (g.n * g.t) * g.t;
        if (!g.n.Unitize()) g.n = anyPerpendicular(g.t);
        if (twist != 0) {
            const double w = -twist * u / U;
            g.n = std::cos(w) * g.n + std::sin(w) * ON_CrossProduct(g.t, g.n);
        }
        return g;
    };
    for (int i = 0; i < (path.closed ? steps : steps + 1); ++i) out.rings.push_back(ringAt(U * i / steps));
    at = 0;
    out.middle = ringAt(0.5 * U);
    return out;
}

// ---------------------------------------------------------------- the tube

BalloonTubeMade balloonTube(const ON_Curve& centerline, const BalloonTubeOptions& o, double tol)
{
    BalloonTubeMade m;
    const double r = o.radius;
    if (!(r > 0)) {
        m.error = "The radius must be more than 0.";
        return m;
    }
    const BalloonPath path = balloonPath(centerline);
    const double L = path.length();
    const bool closed = path.closed;
    if (!(L > 1e-9) || (closed && L < 2 * r)) {
        m.error = "The centerline is too short for a tube of this radius.";
        return m;
    }
    // Rings about 0.9 radius apart along the tube's outer side (the user's tool: segments by length).
    const BalloonRings along = balloonRings(path, r, 0.9);
    if (along.rings.empty()) {
        m.error = "The centerline is too short for a tube of this radius.";
        return m;
    }
    // A centerline under half a radius long: its two end rings would lie nearly on each other, and a smooth surface through
    // both folds between them. One ring does: in the middle, or at the end left open.
    const bool oneRing = !closed && along.way < 0.5 * r && (o.capStart || o.capEnd);
    SubDNet net;
    // A ring round `centre`, its points raised along d on the sphere there: the even ones by upEven, the odd by upOdd.
    auto ring = [&](const ON_3dPoint& centre, const ON_3dVector& n, const ON_3dVector& b, const ON_3dVector& d = ON_3dVector::ZeroVector,
                    double upEven = 0, double upOdd = 0) {
        const int base = int(net.pts.size());
        for (int j = 0; j < kBalloonSides; ++j) {
            const double a = 2 * kPi * j / kBalloonSides, up = j % 2 ? upOdd : upEven;
            net.pts.push_back(centre + r * (std::cos(up) * (std::cos(a) * n + std::sin(a) * b) + std::sin(up) * d));
        }
        return base;
    };
    auto band = [&](int a, int b) {
        for (int j = 0; j < kBalloonSides; ++j) {
            const int j1 = (j + 1) % kBalloonSides;
            net.faces.push_back({a + j, a + j1, b + j1, b + j});
        }
    };
    std::vector<int> rings;
    auto body = [&](const BalloonRing& g) { rings.push_back(ring(g.center, g.n, ON_CrossProduct(g.t, g.n))); };
    if (oneRing) body(!o.capStart ? along.rings.front() : !o.capEnd ? along.rings.back() : along.middle);
    else
        for (const BalloonRing& g : along.rings) body(g);
    for (size_t k = 0; k + 1 < rings.size(); ++k) band(rings[k], rings[k + 1]);
    if (closed) band(rings.back(), rings.front());
    // A round cap: two rings up the half sphere and four faces over the top. The rings are evenly spread (30 degrees, then
    // 55 at the four corners of the top and 59 between them, where three faces and four meet): crowded towards the pole,
    // as they were (45 and 72), the surface swells and dips between them and the highlights show it.
    auto cap = [&](int end) {
        const BalloonRing& g = end == 0 ? along.rings.front() : along.rings.back();
        const ON_3dVector d = end == 0 ? -g.t : g.t;
        const ON_3dVector n = g.n, b = ON_CrossProduct(g.t, g.n);
        const double deg = kPi / 180;
        const int r1 = ring(g.center, n, b, d, 30 * deg, 30 * deg);
        const int r2 = ring(g.center, n, b, d, 55 * deg, 59 * deg);
        const int pole = int(net.pts.size());
        net.pts.push_back(g.center + r * d);
        band(end == 0 ? rings.front() : rings.back(), r1);
        band(r1, r2);
        const int q = r2;
        net.faces.push_back({q + 0, q + 1, pole, q + 7});
        net.faces.push_back({q + 1, q + 2, q + 3, pole});
        net.faces.push_back({pole, q + 3, q + 4, q + 5});
        net.faces.push_back({q + 7, pole, q + 5, q + 6});
    };
    if (!closed) {
        if (o.capStart) cap(0);
        if (o.capEnd) cap(1);
    }
    orientFaces(net);
    // Faces turned out (the signed volume of a closed tube positive; an open-ended one by its first face).
    double vol = 0;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dPoint ctr = net.center(int(f));
        const auto& fv = net.faces[f];
        for (size_t i = 0; i < fv.size(); ++i) {
            const ON_3dVector a = net.pts[size_t(fv[i])] - ctr, b2 = net.pts[size_t(fv[(i + 1) % fv.size()])] - ctr;
            vol += ON_CrossProduct(a, b2) * ON_3dVector(ctr);
        }
    }
    bool watertight = closed || (o.capStart && o.capEnd);
    if (!watertight && !net.faces.empty()) {
        // Open ends: the first band face should face away from its ring's centre.
        const ON_3dVector out = net.center(0) - along.rings[0].center;
        vol = out * net.normal(0);
    }
    if (vol < 0)
        for (auto& f : net.faces) std::reverse(f.begin(), f.end());
    std::string why;
    auto subd = subdOfNetFitted(net, true, &why);
    if (!subd) {
        m.error = why.empty() ? "The tube's SubD could not be made." : why;
        return m;
    }
    m.rings = int(rings.size());
    m.controlPoints = int(net.pts.size());
    // The mark: what BalloonBreak, BalloonJoin and the snapping read.
    BalloonInfo info;
    info.radius = r;
    info.closed = closed;
    info.capStart = o.capStart;
    info.capEnd = o.capEnd;
    info.kind = balloonCurveOf(centerline).value_or(BalloonCurve::Centripetal);
    info.through = balloonThroughPoints(centerline, r);
    const int keep = std::clamp(int(std::ceil(L / (0.25 * r))), 8, 400);
    for (int i = 0; i <= keep; ++i) info.path.push_back(path.pointAt(L * i / keep));
    if (closed) info.path.back() = info.path.front();
    if (o.nurbs) {
        auto brep = subdToBrep(*subd, tol, nullptr, &why);
        if (!brep) {
            m.error = why.empty() ? "The tube could not be made into NURBS." : why;
            return m;
        }
        markBalloon(*brep, info);
        m.geometry = std::move(brep);
    } else {
        markBalloon(*subd, info);
        m.geometry = std::move(subd);
    }
    return m;
}

// ---------------------------------------------------------------- marks

// The transforms the geometry went through since its strings were written (openNURBS keeps them with user data).
static ON_Xform markXform(const ON_Geometry& g)
{
    const ON_UserStringList* s = ON_UserStringList::FromObject(&g);
    return s && s->m_userdata_xform.IsValid() ? s->m_userdata_xform : ON_Xform::IdentityTransformation;
}

std::optional<BalloonInfo> balloonInfo(const ON_Geometry& g)
{
    const std::string kind = userString(g, kKind);
    if (kind != "tube" && kind != "sphere") return std::nullopt;
    BalloonInfo info;
    info.sphere = kind == "sphere";
    info.radius = std::atof(userString(g, kRadius).c_str());
    if (!(info.radius > 0)) return std::nullopt;
    // Moved, turned or scaled since it was marked: the strings stay as written, their user data keeps the transform.
    const ON_Xform moved = markXform(g);
    const bool still = moved.IsIdentity();
    if (!still) info.radius *= std::cbrt(std::abs(moved.Determinant()));
    if (!(info.radius > 0)) return std::nullopt;
    if (info.sphere) {
        const auto c = pointsOf(userString(g, kCenter));
        if (c.empty()) return std::nullopt;
        info.center = still ? c[0] : moved * c[0];
        return info;
    }
    info.closed = userString(g, kClosed) == "1";
    const std::string caps = userString(g, kCaps);
    info.capStart = caps.size() < 1 || caps[0] == '1';
    info.capEnd = caps.size() < 2 || caps[1] == '1';
    info.kind = balloonCurveNamed(userString(g, kCurve)).value_or(BalloonCurve::CatmullRom);
    info.through = pointsOf(userString(g, kThrough));
    info.path = pointsOf(userString(g, kPath));
    if (info.path.empty()) return std::nullopt;
    if (!still) {
        for (ON_3dPoint& p : info.through) p = moved * p;
        for (ON_3dPoint& p : info.path) p = moved * p;
    }
    return info;
}

void markBalloon(ON_Geometry& g, const BalloonInfo& info)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.12g", info.radius);
    g.SetUserString(kKind, info.sphere ? L"sphere" : L"tube");
    // The points written are where they are now.
    if (ON_UserStringList* s = ON_UserStringList::FromObject(&g)) s->m_userdata_xform = ON_Xform::IdentityTransformation;
    g.SetUserString(kRadius, wide(b));
    if (info.sphere) {
        g.SetUserString(kCenter, wide(pointsText({info.center})));
        return;
    }
    g.SetUserString(kClosed, info.closed ? L"1" : L"0");
    g.SetUserString(kCaps, wide(std::string(info.capStart ? "1" : "0") + (info.capEnd ? "1" : "0")));
    g.SetUserString(kCurve, wide(balloonCurveName(info.kind)));
    g.SetUserString(kThrough, wide(pointsText(info.through)));
    g.SetUserString(kPath, wide(pointsText(info.path)));
}

// ---------------------------------------------------------------- snapping

namespace {

struct Shape {
    ObjectId id = 0;
    BalloonInfo info;
    ON_BoundingBox box;
};

Shape shapeOf(ObjectId id, BalloonInfo info)
{
    Shape s;
    s.id = id;
    s.info = std::move(info);
    if (s.info.sphere) {
        s.box.Set(s.info.center, false);
    } else {
        for (const ON_3dPoint& p : s.info.path) s.box.Set(p, s.box.IsValid());
    }
    const double r = s.info.radius;
    s.box.m_min -= ON_3dVector(r, r, r);
    s.box.m_max += ON_3dVector(r, r, r);
    return s;
}

std::vector<Shape> shapesOf(const Document& doc)
{
    std::vector<Shape> out;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o)) continue;
        auto info = balloonInfo(*o.geometry);
        if (!info) continue;
        Shape s;
        s.id = o.id;
        s.info = std::move(*info);
        if (s.info.sphere) {
            s.box.Set(s.info.center, false);
        } else {
            for (const ON_3dPoint& p : s.info.path) s.box.Set(p, s.box.IsValid());
        }
        const double r = s.info.radius;
        s.box.m_min -= ON_3dVector(r, r, r);
        s.box.m_max += ON_3dVector(r, r, r);
        out.push_back(std::move(s));
    }
    return out;
}

// Distance from p to the shape's surface (negative inside), and the nearest point of its core (centre or centerline).
double shapeDistance(const Shape& s, const ON_3dPoint& p, ON_3dPoint* core)
{
    if (s.info.sphere) {
        if (core) *core = s.info.center;
        return p.DistanceTo(s.info.center) - s.info.radius;
    }
    double best = 1e300;
    ON_3dPoint near = s.info.path.front();
    const auto& pts = s.info.path;
    if (pts.size() == 1) best = p.DistanceTo(pts[0]);
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const ON_Line seg(pts[i], pts[i + 1]);
        double t = 0;
        if (!seg.ClosestPointTo(p, &t)) t = 0;
        t = std::clamp(t, 0.0, 1.0);
        const ON_3dPoint q = seg.PointAt(t);
        const double d = p.DistanceTo(q);
        if (d < best) best = d, near = q;
    }
    if (core) *core = near;
    return best - s.info.radius;
}

std::optional<BalloonHit> rayHitShapes(const std::vector<Shape>& shapes, const ON_Line& ray, double offset);

}  // namespace

std::optional<BalloonHit> balloonRayHit(const Document& doc, const ON_Line& ray, double offset)
{
    return rayHitShapes(shapesOf(doc), ray, offset);
}

std::optional<BalloonHit> balloonRayHit(const std::vector<BalloonShape>& balloons, const ON_Line& ray, double offset)
{
    std::vector<Shape> shapes;
    for (const BalloonShape& b : balloons)
        if (b.info.sphere || !b.info.path.empty()) shapes.push_back(shapeOf(b.id, b.info));
    return rayHitShapes(shapes, ray, offset);
}

namespace {

std::optional<BalloonHit> rayHitShapes(const std::vector<Shape>& shapes, const ON_Line& ray, double offset)
{
    if (shapes.empty()) return std::nullopt;
    ON_3dVector dir = ray.Direction();
    if (!dir.Unitize()) return std::nullopt;
    ON_BoundingBox all;
    double rmin = 1e300;
    for (const Shape& s : shapes) all.Union(s.box), rmin = std::min(rmin, s.info.radius);
    // The part of the ray inside the box round all balloons.
    double t0 = 0, t1 = std::max(ray.Length(), all.Diagonal().Length() + ray.from.DistanceTo(all.Center()) * 2);
    for (int a = 0; a < 3; ++a) {
        const double o = ray.from[a], d = dir[a];
        if (std::abs(d) < 1e-15) {
            if (o < all.m_min[a] || o > all.m_max[a]) return std::nullopt;
            continue;
        }
        double ta = (all.m_min[a] - o) / d, tb = (all.m_max[a] - o) / d;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta), t1 = std::min(t1, tb);
    }
    if (t0 > t1) return std::nullopt;
    const double eps = std::max(1e-7, 1e-5 * rmin);
    double t = t0;
    for (int step = 0; step < 4000 && t <= t1 + eps; ++step) {
        const ON_3dPoint p = ray.from + t * dir;
        double d = 1e300;
        const Shape* hit = nullptr;
        for (const Shape& s : shapes) {
            // A box test first: its distance is a bound from below.
            const ON_3dPoint q(std::clamp(p.x, s.box.m_min.x, s.box.m_max.x), std::clamp(p.y, s.box.m_min.y, s.box.m_max.y),
                               std::clamp(p.z, s.box.m_min.z, s.box.m_max.z));
            if (p.DistanceTo(q) >= d) continue;
            const double ds = shapeDistance(s, p, nullptr);
            if (ds < d) d = ds, hit = &s;
        }
        if (!hit) break;
        if (d < eps) {
            ON_3dPoint core;
            shapeDistance(*hit, p, &core);
            ON_3dVector n = p - core;
            if (!n.Unitize()) n = -dir;
            BalloonHit h;
            h.id = hit->id;
            h.normal = n;
            h.point = core + hit->info.radius * n + offset * n;
            h.distance = t;
            return h;
        }
        t += std::max(d, eps);
    }
    return std::nullopt;
}

}  // namespace

std::optional<BalloonNear> balloonTubeNear(const Document& doc, const ON_3dPoint& p, double within)
{
    std::optional<BalloonNear> best;
    for (const Shape& s : shapesOf(doc)) {
        if (s.info.sphere) continue;
        const double d = shapeDistance(s, p, nullptr);
        if (std::abs(d) > within && d > 0) continue;
        if (best && std::abs(d) >= std::abs(best->distance)) continue;
        const BalloonPath path = balloonPath(s.info.path, false);
        BalloonNear n;
        n.id = s.id;
        n.distance = d;
        n.along = path.nearest(p);
        best = n;
    }
    return best;
}

// ---------------------------------------------------------------- break, join, rebuild

std::vector<std::vector<ON_3dPoint>> balloonBreak(const ON_Curve& centerline, double radius, double at, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return std::vector<std::vector<ON_3dPoint>>{};
    };
    const BalloonPath path = balloonPath(centerline);
    const double L = path.length(), r = radius;
    if (!(r > 0) || !(L > 0)) return fail("This tube cannot be broken.");
    const size_t through = balloonThroughPoints(centerline, r).size();
    // A piece from length a to b (b > a; a closed one may run past its end): sampled, thinned, its ends exact.
    auto piece = [&](double a, double b) {
        const double len = b - a;
        const int n = std::clamp(int(std::ceil(len / std::max(0.38 * r, 1e-9))) + int(through) * 3, 8, 140);
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < n; ++i) pts.push_back(path.pointAt(a + len * i / (n - 1)));
        pts = deduped(simplified(pts, std::max(0.035 * r, len * 0.002)), 0.018 * r);
        pts.front() = path.pointAt(a);
        pts.back() = path.pointAt(b);
        if (pts.size() < 2 || pts.front().DistanceTo(pts.back()) < 1e-9 * std::max(1.0, L)) pts.clear();
        return pts;
    };
    if (path.closed) {
        const double section = L - 2 * r;
        if (section <= 2.2 * r) return fail("The loop is too short to break: it needs more than 4.2 radii round.");
        auto p = piece(at + r, at + r + section);
        if (p.empty()) return fail("The loop could not be broken there.");
        return {p};
    }
    // Open: one radius cut off on each side, so the new round ends touch where the cut was.
    const double margin = r + 0.0015 * L;
    if (L <= 2 * margin) return fail("The tube is too short to break: it needs to be longer than 2 radii.");
    at = std::clamp(at, margin, L - margin);
    std::vector<std::vector<ON_3dPoint>> out;
    auto left = piece(0, at - r), right = piece(at + r, L);
    if (left.empty() || right.empty()) return fail("Too near an end to break there.");
    out.push_back(std::move(left));
    out.push_back(std::move(right));
    return out;
}

bool balloonRadiiMatch(double a, double b) { return std::abs(a - b) <= 0.02 * std::min(a, b) + 1e-12; }

namespace {

struct Oriented {
    std::vector<ON_3dPoint> pts;
    ON_3dVector tanStart, tanEnd;
    bool capStart = true, capEnd = true;
};

Oriented oriented(const BalloonInfo& t, bool reverse)
{
    Oriented o;
    o.pts = t.through;
    o.capStart = reverse ? t.capEnd : t.capStart;
    o.capEnd = reverse ? t.capStart : t.capEnd;
    if (reverse) std::reverse(o.pts.begin(), o.pts.end());
    const size_t n = o.pts.size();
    o.tanStart = o.pts[1] - o.pts[0];
    o.tanEnd = o.pts[n - 1] - o.pts[n - 2];
    o.tanStart.Unitize();
    o.tanEnd.Unitize();
    return o;
}

std::vector<ON_3dPoint> straightBridge(const ON_3dPoint& a, const ON_3dPoint& b, double r)
{
    const double d = a.DistanceTo(b);
    if (d <= 0.02 * r) return {};
    const int segs = std::clamp(int(std::ceil(d / (1.1 * r))), 2, 8);
    std::vector<ON_3dPoint> out;
    for (int i = 1; i < segs; ++i) out.push_back(a + (b - a) * (double(i) / segs));
    return out;
}

// A cubic from a to b leaving a along ta and coming into b along tb (turned towards the straight way when they point
// back), its handles about a third of the gap (at least a radius).
std::vector<ON_3dPoint> tangentBridge(const ON_3dPoint& a, const ON_3dPoint& b, ON_3dVector ta, ON_3dVector tb, double r)
{
    const double d = a.DistanceTo(b);
    if (d <= 0.02 * r) return {};
    ON_3dVector dir = b - a;
    dir.Unitize();
    if (!ta.Unitize()) ta = dir;
    if (!tb.Unitize()) tb = dir;
    if (ta * dir < -0.25) ta = 0.18 * ta + 0.82 * dir, ta.Unitize();
    if (tb * dir < -0.25) tb = 0.18 * tb + 0.82 * dir, tb.Unitize();
    const double handle = std::max(1.15 * r, std::min(0.58 * d, 0.36 * d + 0.45 * r));
    const ON_3dPoint c1 = a + handle * ta, c2 = b - handle * tb;
    const int segs = std::clamp(int(std::ceil(d / (0.8 * r))) + 1, 4, 12);
    std::vector<ON_3dPoint> out;
    for (int i = 1; i < segs; ++i) {
        const double t = double(i) / segs, u = 1 - t;
        out.push_back(ON_3dPoint(u * u * u * ON_3dVector(a) + 3 * u * u * t * ON_3dVector(c1) + 3 * u * t * t * ON_3dVector(c2) +
                                 t * t * t * ON_3dVector(b)));
    }
    return out;
}

std::vector<ON_3dPoint> merged(const std::vector<ON_3dPoint>& head, const std::vector<ON_3dPoint>& bridge,
                               const std::vector<ON_3dPoint>& tail, double r, bool closed)
{
    const double near = std::max(1e-9, 0.04 * r);
    std::vector<ON_3dPoint> pts = head;
    auto push = [&](const ON_3dPoint& p) {
        if (pts.empty() || pts.back().DistanceTo(p) > near) pts.push_back(p);
    };
    for (const ON_3dPoint& p : bridge) push(p);
    for (const ON_3dPoint& p : tail) push(p);
    pts = deduped(pts, near);
    if (closed && pts.size() > 3 && pts.front().DistanceTo(pts.back()) <= near) pts.pop_back();
    return pts;
}

}  // namespace

std::optional<BalloonJoined> balloonJoin(const BalloonInfo& a, const BalloonInfo& b, BalloonBridge bridge, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return std::optional<BalloonJoined>{};
    };
    if (a.sphere || b.sphere || a.closed || b.closed || a.through.size() < 2 || b.through.size() < 2)
        return fail("BalloonJoin joins open balloon tubes.");
    if (!balloonRadiiMatch(a.radius, b.radius)) return fail("The two tubes' radii differ by more than 2 %.");
    // The ends nearest each other: either tube may be turned round.
    double best = 1e300;
    Oriented A, B;
    for (int k = 0; k < 4; ++k) {
        Oriented oa = oriented(a, k & 2), ob = oriented(b, k & 1);
        const double d = oa.pts.back().DistanceTo(ob.pts.front());
        if (d < best) best = d, A = std::move(oa), B = std::move(ob);
    }
    BalloonJoined j;
    j.radius = 0.5 * (a.radius + b.radius);
    j.gap = best;
    const auto br = bridge == BalloonBridge::Tangent ? tangentBridge(A.pts.back(), B.pts.front(), A.tanEnd, B.tanStart, j.radius)
                                                     : straightBridge(A.pts.back(), B.pts.front(), j.radius);
    j.points = merged(A.pts, br, B.pts, j.radius, false);
    if (j.points.size() < 2) return fail("The tubes could not be joined.");
    j.kind = bridge == BalloonBridge::Tangent || a.kind != b.kind ? BalloonCurve::Centripetal : a.kind;
    j.capStart = A.capStart;
    j.capEnd = B.capEnd;
    return j;
}

std::optional<BalloonJoined> balloonClose(const BalloonInfo& a, BalloonBridge bridge, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return std::optional<BalloonJoined>{};
    };
    if (a.sphere || a.closed || a.through.size() < 2) return fail("Only an open balloon tube can be closed into a loop.");
    const Oriented A = oriented(a, false);
    BalloonJoined j;
    j.radius = a.radius;
    j.closed = true;
    j.gap = A.pts.back().DistanceTo(A.pts.front());
    const auto br = bridge == BalloonBridge::Tangent ? tangentBridge(A.pts.back(), A.pts.front(), A.tanEnd, A.tanStart, j.radius)
                                                     : straightBridge(A.pts.back(), A.pts.front(), j.radius);
    j.points = merged(A.pts, br, {}, j.radius, true);
    if (j.points.size() < 3) return fail("The tube is too short to close into a loop.");
    j.kind = bridge == BalloonBridge::Tangent ? BalloonCurve::Centripetal : a.kind;
    return j;
}

std::vector<ON_3dPoint> balloonRebuild(const ON_Curve& centerline, int count)
{
    const BalloonPath path = balloonPath(centerline);
    const bool closed = path.closed;
    count = std::clamp(count, closed ? 3 : 2, 128);
    std::vector<ON_3dPoint> out;
    const double L = path.length();
    for (int i = 0; i < count; ++i) out.push_back(path.pointAt(closed ? L * i / count : L * i / (count - 1)));
    return out;
}

// ---------------------------------------------------------------- in the document

namespace {

std::vector<std::unique_ptr<ON_Geometry>> balloonTubeAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                           double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    const auto* c = parents.empty() ? nullptr : ON_Curve::Cast(parents[0]);
    if (!c) {
        why = "The balloon tube's centerline is not a curve.";
        out.push_back(nullptr);
        return out;
    }
    BalloonTubeOptions o;
    o.radius = r.value("radius", 0.18);
    o.capStart = r.value("capStart", 1) != 0;
    o.capEnd = r.value("capEnd", 1) != 0;
    o.nurbs = r.value("nurbs", 0) != 0;
    BalloonTubeMade m = balloonTube(*c, o, tol);
    if (!m.geometry) why = m.error;
    out.push_back(std::move(m.geometry));
    return out;
}

void recordTube(Document& doc, ObjectId tube, ObjectId curve, const BalloonTubeOptions& o)
{
    HistoryRecord h;
    h.command = "BalloonTube";
    h.values = {{"radius", o.radius}, {"capStart", o.capStart ? 1.0 : 0.0}, {"capEnd", o.capEnd ? 1.0 : 0.0},
                {"nurbs", o.nurbs ? 1.0 : 0.0}};
    HistorySettings& hs = historySettings();
    const bool was = hs.record;
    hs.record = true;
    recordHistory(doc, {tube}, {curve}, h);
    hs.record = was;
}

}  // namespace

BalloonAdded addBalloonTube(Document& doc, const std::vector<ON_3dPoint>& pts, bool closed, BalloonCurve kind,
                            const BalloonTubeOptions& o, int layer, std::string* why)
{
    BalloonAdded added;
    auto curve = balloonCenterline(pts, closed, kind);
    if (!curve) {
        if (why) *why = closed ? "A loop needs at least 3 points." : "A tube needs at least 2 points.";
        return added;
    }
    BalloonTubeMade m = balloonTube(*curve, o, doc.absoluteTolerance());
    if (!m.geometry) {
        if (why) *why = m.error;
        return added;
    }
    added.curve = doc.add(*curve, layer);
    added.tube = doc.add(*m.geometry, layer);
    added.controlPoints = m.controlPoints;
    if (!added.curve || !added.tube) {
        if (why) *why = "The tube could not be added.";
        return added;
    }
    // History: the tube follows its centerline (always recorded: the card keeps the centerline with the tube).
    recordTube(doc, added.tube, added.curve, o);
    return added;
}

bool replaceBalloonTube(Document& doc, ObjectId tube, const ON_Curve* centerline, const BalloonTubeOptions& o, std::string* why)
{
    const ObjectId own = balloonCenterlineOf(doc, tube);
    std::unique_ptr<ON_Curve> line(centerline ? centerline->DuplicateCurve() : balloonCenterlineCurve(doc, tube).release());
    if (!doc.find(tube) || !line) {
        if (why) *why = "The tube's centerline could not be made.";
        return false;
    }
    BalloonTubeMade m = balloonTube(*line, o, doc.absoluteTolerance());
    if (!m.geometry) {
        if (why) *why = m.error;
        return false;
    }
    if (own && centerline && !doc.replace(own, *line)) return false;
    if (!doc.replace(tube, *m.geometry)) return false;
    if (own) recordTube(doc, tube, own, o);
    return true;
}

ObjectId balloonCenterlineOf(const Document& doc, ObjectId tube)
{
    const Object* o = doc.find(tube);
    const HistoryRecord* r = o ? historyOf(*o) : nullptr;
    if (!r || r->command != "BalloonTube" || r->parents.empty()) return 0;
    const Object* p = doc.findUuid(r->parents[0]);
    return p && ON_Curve::Cast(p->geometry.get()) ? p->id : 0;
}

ObjectId balloonTubeOf(const Document& doc, ObjectId centerline)
{
    for (ObjectId id : childrenOf(doc, {centerline})) {
        const Object* o = doc.find(id);
        const HistoryRecord* r = o ? historyOf(*o) : nullptr;
        if (r && r->command == "BalloonTube") return id;
    }
    return 0;
}

std::unique_ptr<ON_Curve> balloonCenterlineCurve(const Document& doc, ObjectId tube)
{
    if (const ObjectId c = balloonCenterlineOf(doc, tube))
        if (const auto* curve = ON_Curve::Cast(doc.find(c)->geometry.get()))
            return std::unique_ptr<ON_Curve>(curve->DuplicateCurve());
    const Object* o = doc.find(tube);
    if (!o || !o->geometry) return nullptr;
    const auto info = balloonInfo(*o->geometry);
    if (!info || info->sphere) return nullptr;
    if (info->through.size() >= 2) return balloonCenterline(info->through, info->closed, info->kind);
    return nullptr;
}

// ---------------------------------------------------------------- DONG BALLOON LAB scenes

namespace {

// Just enough JSON for the scene files: objects, arrays, numbers, strings, true / false / null.
struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> a;
    std::vector<std::pair<std::string, Json>> o;
    const Json* get(const char* key) const
    {
        for (const auto& [k, v] : o)
            if (k == key) return &v;
        return nullptr;
    }
};

struct JsonReader {
    const std::string& t;
    size_t i = 0;
    std::string error;
    void space()
    {
        while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
    }
    bool fail(const char* w)
    {
        if (error.empty()) error = std::string(w) + " at character " + std::to_string(i);
        return false;
    }
    bool string(std::string& out)
    {
        if (i >= t.size() || t[i] != '"') return fail("a string expected");
        ++i;
        while (i < t.size() && t[i] != '"') {
            char c = t[i++];
            if (c == '\\' && i < t.size()) {
                const char e = t[i++];
                if (e == 'n') c = '\n';
                else if (e == 't') c = '\t';
                else if (e == 'u' && i + 4 <= t.size()) {
                    const unsigned cp = unsigned(std::strtoul(t.substr(i, 4).c_str(), nullptr, 16));
                    i += 4;
                    // UTF-8 (pairs of surrogates are rare in these files: kept as they come).
                    if (cp < 0x80) out += char(cp);
                    else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
                    else out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
                    continue;
                } else c = e;
            }
            out += c;
        }
        if (i >= t.size()) return fail("an unfinished string");
        ++i;
        return true;
    }
    bool value(Json& v, int depth = 0)
    {
        if (depth > 64) return fail("too deep");
        space();
        if (i >= t.size()) return fail("a value expected");
        const char c = t[i];
        if (c == '{') {
            v.type = Json::Type::Object;
            ++i;
            space();
            if (i < t.size() && t[i] == '}') return ++i, true;
            for (;;) {
                space();
                std::string k;
                if (!string(k)) return false;
                space();
                if (i >= t.size() || t[i] != ':') return fail("':' expected");
                ++i;
                Json item;
                if (!value(item, depth + 1)) return false;
                v.o.emplace_back(std::move(k), std::move(item));
                space();
                if (i < t.size() && t[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < t.size() && t[i] == '}') return ++i, true;
                return fail("',' or '}' expected");
            }
        }
        if (c == '[') {
            v.type = Json::Type::Array;
            ++i;
            space();
            if (i < t.size() && t[i] == ']') return ++i, true;
            for (;;) {
                Json item;
                if (!value(item, depth + 1)) return false;
                v.a.push_back(std::move(item));
                space();
                if (i < t.size() && t[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < t.size() && t[i] == ']') return ++i, true;
                return fail("',' or ']' expected");
            }
        }
        if (c == '"') {
            v.type = Json::Type::String;
            return string(v.s);
        }
        if (t.compare(i, 4, "true") == 0) return v.type = Json::Type::Bool, v.b = true, i += 4, true;
        if (t.compare(i, 5, "false") == 0) return v.type = Json::Type::Bool, v.b = false, i += 5, true;
        if (t.compare(i, 4, "null") == 0) return v.type = Json::Type::Null, i += 4, true;
        char* end = nullptr;
        const double n = std::strtod(t.c_str() + i, &end);
        if (end == t.c_str() + i) return fail("a value expected");
        v.type = Json::Type::Number;
        v.n = n;
        i = size_t(end - t.c_str());
        return true;
    }
};

std::optional<ON_3dPoint> pointOf(const Json* j)
{
    if (!j || j->type != Json::Type::Array || j->a.size() < 3) return std::nullopt;
    for (size_t k = 0; k < 3; ++k)
        if (j->a[k].type != Json::Type::Number) return std::nullopt;
    // The tool's y is up; DNURBS's z is: (x, y, z) -> (x, -z, y), a turn about x keeping the handedness.
    return ON_3dPoint(j->a[0].n, -j->a[2].n, j->a[1].n);
}

ON_Color colourOf(const std::string& hex)
{
    std::string h = hex;
    if (!h.empty() && h[0] == '#') h.erase(0, 1);
    if (h.size() == 3) h = std::string{h[0], h[0], h[1], h[1], h[2], h[2]};
    if (h.size() != 6) return ON_Color::UnsetColor;
    char* end = nullptr;
    const unsigned long v = std::strtoul(h.c_str(), &end, 16);
    if (end != h.c_str() + 6) return ON_Color::UnsetColor;
    return ON_Color(int((v >> 16) & 0xFF), int((v >> 8) & 0xFF), int(v & 0xFF));
}

}  // namespace

bool readDongBalloons(const std::string& text, std::vector<DongBalloon>& out, std::string& why, std::vector<std::string>* taken)
{
    JsonReader r{text, 0, {}};
    Json root;
    if (!r.value(root)) {
        why = "Not JSON: " + r.error + ".";
        return false;
    }
    const Json* list = root.type == Json::Type::Array ? &root : root.get("balloons");
    if (!list || list->type != Json::Type::Array) {
        why = "There is no list of balloons in it.";
        return false;
    }
    if (taken)
        if (const Json* t = root.type == Json::Type::Object ? root.get("taken") : nullptr; t && t->type == Json::Type::Array)
            for (const Json& v : t->a)
                if (v.type == Json::Type::String) taken->push_back(v.s);
    int skipped = 0;
    for (const Json& item : list->a) {
        const Json* type = item.get("type");
        if (!type || type->type != Json::Type::String || (type->s != "tube" && type->s != "sphere")) {
            ++skipped;
            continue;
        }
        DongBalloon b;
        b.sphere = type->s == "sphere";
        if (const Json* v = item.get("id"); v && v->type == Json::Type::String) b.id = v->s;
        if (const Json* v = item.get("radius"); v && v->type == Json::Type::Number && v->n > 0) b.radius = v->n;
        if (const Json* v = item.get("hidden"); v && v->type == Json::Type::Bool) b.hidden = v->b;
        if (const Json* v = item.get("color"); v && v->type == Json::Type::String) b.color = colourOf(v->s);
        if (const Json* v = item.get("material"); v && v->type == Json::Type::String) b.material = v->s;
        if (const Json* v = item.get("source"); v && v->type == Json::Type::String) b.source = v->s;
        if (b.sphere) {
            const auto c = pointOf(item.get("center"));
            if (!c) {
                ++skipped;
                continue;
            }
            b.center = *c;
        } else {
            const Json* pts = item.get("points");
            if (pts && pts->type == Json::Type::Array)
                for (const Json& p : pts->a)
                    if (const auto q = pointOf(&p)) b.points.push_back(*q);
            if (const Json* v = item.get("closed"); v && v->type == Json::Type::Bool) b.closed = v->b;
            if (const Json* v = item.get("curveType"); v && v->type == Json::Type::String)
                b.kind = balloonCurveNamed(v->s).value_or(BalloonCurve::CatmullRom);
            if (const Json* v = item.get("capStart"); v && v->type == Json::Type::Bool) b.capStart = v->b;
            if (const Json* v = item.get("capEnd"); v && v->type == Json::Type::Bool) b.capEnd = v->b;
            if (b.points.size() < (b.closed ? 3u : 2u)) {
                ++skipped;
                continue;
            }
        }
        out.push_back(std::move(b));
    }
    if (out.empty() && !(taken && !taken->empty())) {
        why = skipped ? "None of its balloons could be read." : "It has no balloons.";
        return false;
    }
    return true;
}

std::string writeDongBalloons(const std::vector<DongBalloon>& balloons, const std::vector<std::string>& taken)
{
    auto num = [](double v) {
        char b[40];
        std::snprintf(b, sizeof b, "%.10g", std::abs(v) < 1e-12 ? 0.0 : v);
        return std::string(b);
    };
    // DNURBS's z up back to the file's y up: (x, y, z) -> (x, z, -y).
    auto pt = [&](const ON_3dPoint& p) { return "[" + num(p.x) + ", " + num(p.z) + ", " + num(-p.y) + "]"; };
    auto str = [](const std::string& s) {
        std::string o = "\"";
        for (char c : s) {
            if (c == '"' || c == '\\') o += '\\';
            if (static_cast<unsigned char>(c) < 0x20) continue;
            o += c;
        }
        return o + "\"";
    };
    auto kindName = [](BalloonCurve k) { return k == BalloonCurve::Centripetal ? "centripetal" : k == BalloonCurve::Chordal ? "chordal" : "catmullrom"; };
    std::string out = "{\n  \"app\": \"Dong Balloon Lab\",\n  \"version\": \"2.6\",\n  \"source\": \"DNURBS BalloonLab\",\n";
    if (!taken.empty()) {
        out += "  \"taken\": [";
        for (size_t i = 0; i < taken.size(); ++i) out += (i ? ", " : "") + str(taken[i]);
        out += "],\n";
    }
    out += "  \"balloons\": [";
    int t = 0, s = 0;
    for (size_t i = 0; i < balloons.size(); ++i) {
        const DongBalloon& b = balloons[i];
        out += i ? ",\n    {" : "\n    {";
        const std::string id = !b.id.empty() ? b.id : (b.sphere ? "s" + std::to_string(++s) : "t" + std::to_string(++t));
        out += "\"id\": " + str(id) + ", \"type\": \"" + (b.sphere ? "sphere" : "tube") + "\"";
        if (b.sphere) out += ", \"center\": " + pt(b.center);
        else {
            out += ", \"points\": [";
            for (size_t k = 0; k < b.points.size(); ++k) out += (k ? ", " : "") + pt(b.points[k]);
            out += "], \"closed\": " + std::string(b.closed ? "true" : "false") + ", \"curveType\": \"" + kindName(b.kind) + "\"";
            out += ", \"capStart\": " + std::string(b.capStart ? "true" : "false") + ", \"capEnd\": " + (b.capEnd ? "true" : "false");
        }
        out += ", \"radius\": " + num(b.radius);
        if (b.color != ON_Color::UnsetColor) {
            char c[16];
            std::snprintf(c, sizeof c, "#%02x%02x%02x", b.color.Red(), b.color.Green(), b.color.Blue());
            out += ", \"color\": \"" + std::string(c) + "\"";
        }
        if (!b.material.empty()) out += ", \"material\": " + str(b.material);
        if (!b.source.empty()) out += ", \"source\": " + str(b.source);
        out += ", \"hidden\": " + std::string(b.hidden ? "true" : "false") + "}";
    }
    return out + "\n  ]\n}\n";
}

std::string joinedDongBalloons(const std::string& a, const std::string& b)
{
    std::vector<DongBalloon> all, more;
    std::vector<std::string> taken, takenMore;
    std::string why;
    if (!readDongBalloons(a, all, why, &taken)) return b;
    if (!readDongBalloons(b, more, why, &takenMore)) return a;
    all.insert(all.end(), more.begin(), more.end());
    for (std::string& t : takenMore)
        if (std::find(taken.begin(), taken.end(), t) == taken.end()) taken.push_back(std::move(t));
    return writeDongBalloons(all, taken);
}

bool looksLikeDongBalloons(const std::string& text)
{
    // The tool's own export, or a list of tubes and spheres.
    const auto first = text.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
    if (first == std::string::npos || (text[first] != '{' && text[first] != '[')) return false;
    return text.find("\"balloons\"") != std::string::npos ||
           (text.find("\"type\"") != std::string::npos && (text.find("\"tube\"") != std::string::npos || text.find("\"sphere\"") != std::string::npos));
}

bool importDongBalloons(Document& doc, const std::string& path, std::vector<ObjectId>& ids, std::string& report)
{
    const std::string file = std::filesystem::path(path).filename().string();
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) {
        report = "Could not open " + file + ".";
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    std::vector<DongBalloon> balloons;
    std::string why;
    if (!readDongBalloons(ss.str(), balloons, why)) {
        report = "Could not read " + file + " as a DONG BALLOON LAB scene: " + why;
        return false;
    }
    int tubes = 0, spheres = 0, failed = 0;
    for (const DongBalloon& b : balloons) {
        std::vector<ObjectId> made;
        if (b.sphere) {
            const ObjectId id = addBalloonSphere(doc, b.center, b.radius);
            if (!id) {
                ++failed;
                continue;
            }
            if (!b.material.empty())
                if (const Object* t = doc.find(id)) {
                    auto g = std::unique_ptr<ON_Geometry>(t->geometry->Duplicate());
                    g->SetUserString(kMaterial, wide(b.material));
                    doc.replace(id, *g);
                }
            made.push_back(id), ++spheres;
        } else {
            BalloonTubeOptions o;
            o.radius = b.radius;
            o.capStart = b.capStart;
            o.capEnd = b.capEnd;
            const BalloonAdded a = addBalloonTube(doc, b.points, b.closed, b.kind, o);
            if (!a.tube) {
                ++failed;
                continue;
            }
            if (!b.material.empty())
                if (const Object* t = doc.find(a.tube)) {
                    auto g = std::unique_ptr<ON_Geometry>(t->geometry->Duplicate());
                    g->SetUserString(kMaterial, wide(b.material));
                    doc.replace(a.tube, *g);
                }
            made = {a.curve, a.tube};
            ++tubes;
        }
        for (ObjectId id : made) {
            if (!b.id.empty()) doc.setObjectName(id, b.id);
            if (b.color != ON_Color::UnsetColor) doc.setObjectColor(id, b.color);
            if (b.hidden) doc.setState(id, true, false);
            ids.push_back(id);
        }
    }
    report = "Imported " + file + " (DONG BALLOON LAB): " + std::to_string(tubes) + (tubes == 1 ? " tube" : " tubes") +
             " (each with its centerline), " + std::to_string(spheres) + (spheres == 1 ? " sphere" : " spheres") + ".";
    if (failed) report += " " + std::to_string(failed) + " could not be made.";
    return tubes + spheres > 0;
}

// ---------------------------------------------------------------- the Balloon panel's edits

std::optional<BalloonInfo> balloonCurrentInfo(const Document& doc, ObjectId balloon)
{
    const Object* o = doc.find(balloon);
    if (!o || !o->geometry) return std::nullopt;
    auto info = balloonInfo(*o->geometry);
    if (!info || info->sphere) return info;
    if (const ObjectId c = balloonCenterlineOf(doc, balloon))
        if (const auto* curve = ON_Curve::Cast(doc.find(c)->geometry.get())) {
            info->through = balloonThroughPoints(*curve, info->radius);
            info->closed = curve->IsClosed() != 0;
            if (const auto k = balloonCurveOf(*curve)) info->kind = *k;
        }
    return info;
}

std::unique_ptr<ON_Geometry> balloonSphere(const ON_3dPoint& center, double radius)
{
    if (!center.IsValid() || !(radius > 0)) return nullptr;
    PrimitiveShape shape;
    shape.kind = PrimitiveShape::Kind::Sphere;
    shape.circle = ON_Circle(ON_Plane(center, ON_3dVector::ZAxis), radius);
    auto s = subdForShape(shape, SubDFaceCounts{});
    if (!s) return nullptr;
    BalloonInfo info;
    info.sphere = true;
    info.radius = radius;
    info.center = center;
    markBalloon(*s, info);
    return s;
}

ObjectId addBalloonSphere(Document& doc, const ON_3dPoint& center, double radius, int layer)
{
    const auto s = balloonSphere(center, radius);
    return s ? doc.add(*s, layer) : 0;
}

std::vector<ObjectId> balloonsAmong(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        ObjectId b = 0;
        if (balloonInfo(*o->geometry)) b = id;
        else if (ON_Curve::Cast(o->geometry.get())) b = balloonTubeOf(doc, id);
        if (b && std::find(out.begin(), out.end(), b) == out.end()) out.push_back(b);
    }
    return out;
}

namespace {

// The new balloon (and its centerline) dressed as the old one: colour, material.
void dressCopy(Document& doc, const std::vector<ObjectId>& made, const Object& like, const ON_Color& color)
{
    const std::string material = like.geometry ? userString(*like.geometry, kMaterial) : std::string();
    for (ObjectId id : made) {
        if (!id) continue;
        if (color != ON_Color::UnsetColor) doc.setObjectColor(id, color);
    }
    if (!material.empty() && !made.empty())
        if (const Object* t = doc.find(made.back())) {
            auto g = std::unique_ptr<ON_Geometry>(t->geometry->Duplicate());
            g->SetUserString(kMaterial, wide(material));
            doc.replace(made.back(), *g);
        }
}

// A balloon made again from (blended) parts: a tube's points or a sphere's centre, with `like`'s layer and caps.
ObjectId addLike(Document& doc, const Object& like, const BalloonInfo& info, const ON_Color& color, std::string* why)
{
    if (info.sphere) {
        const ObjectId id = addBalloonSphere(doc, info.center, info.radius, like.layer);
        if (!id) {
            if (why) *why = "The sphere could not be made.";
            return 0;
        }
        dressCopy(doc, {id}, like, color);
        return id;
    }
    BalloonTubeOptions o;
    o.radius = info.radius;
    o.capStart = info.capStart;
    o.capEnd = info.capEnd;
    o.nurbs = ON_Brep::Cast(like.geometry.get()) != nullptr;
    const BalloonAdded a = addBalloonTube(doc, info.through, info.closed, info.kind, o, like.layer, why);
    if (!a.tube) return 0;
    dressCopy(doc, {a.curve, a.tube}, like, color);
    return a.tube;
}

}  // namespace

ObjectId balloonCopy(Document& doc, ObjectId balloon, const ON_Xform& x, std::string* why)
{
    const Object* like = doc.find(balloon);
    auto info = balloonCurrentInfo(doc, balloon);
    if (!like || !info) {
        if (why) *why = "Not a balloon.";
        return 0;
    }
    if (info->sphere) info->center = x * info->center;
    for (ON_3dPoint& p : info->through) p = x * p;
    const Object keep = *like;  // `like` may move as objects are added
    return addLike(doc, keep, *info, keep.color, why);
}

std::vector<ObjectId> balloonArrayLinear(Document& doc, const std::vector<ObjectId>& balloons, const ON_3dVector& step, int count)
{
    std::vector<ObjectId> out;
    count = std::clamp(count, 2, 64);
    for (int i = 1; i < count; ++i)
        for (ObjectId b : balloons)
            if (const ObjectId id = balloonCopy(doc, b, ON_Xform::TranslationTransformation(double(i) * step))) out.push_back(id);
    return out;
}

std::vector<ObjectId> balloonArrayPolar(Document& doc, const std::vector<ObjectId>& balloons, const ON_Line& axis, int count)
{
    std::vector<ObjectId> out;
    count = std::clamp(count, 2, 64);
    const ON_3dVector dir = axis.Direction();
    if (dir.IsTiny()) return out;
    for (int i = 1; i < count; ++i) {
        ON_Xform r;
        r.Rotation(2 * kPi * i / count, dir, axis.from);
        for (ObjectId b : balloons)
            if (const ObjectId id = balloonCopy(doc, b, r)) out.push_back(id);
    }
    return out;
}

// ---------------------------------------------------------------- symmetry

std::string balloonSymmetryName(int axes)
{
    std::string s;
    for (int a = 0; a < 3; ++a)
        if (axes & (1 << a)) s += char('X' + a);
    return s.empty() ? "None" : s;
}

std::optional<int> balloonSymmetryOf(const std::string& text)
{
    std::string t;
    for (char c : text) t += char(std::tolower(static_cast<unsigned char>(c)));
    if (t == "off" || t == "none" || t == "no") return 0;
    if (t == "on" || t == "yes") return std::max(1, balloonSettings().symmetryLast);
    int axes = 0;
    for (char c : t) {
        if (c < 'x' || c > 'z') return std::nullopt;
        axes |= 1 << (c - 'x');
    }
    return axes ? std::optional<int>(axes) : std::nullopt;
}

int balloonSymmetryNext(int axes) { return axes == 0 ? 1 : axes == 1 ? 2 : axes == 2 ? 4 : 0; }

std::vector<ON_Xform> balloonSymmetryImages(int axes, const ON_3dPoint& center)
{
    std::vector<ON_Xform> out;
    for (int m = 1; m < 8; ++m) {
        if ((m & axes) != m) continue;
        ON_Xform x = ON_Xform::IdentityTransformation;
        for (int a = 0; a < 3; ++a)
            if (m & (1 << a)) x.m_xform[a][a] = -1, x.m_xform[a][3] = 2 * center[a];
        out.push_back(x);
    }
    return out;
}

std::vector<int> balloonImageOrder(const std::vector<ON_3dPoint>& a, const ON_Xform& image, const std::vector<ON_3dPoint>& b, bool closed,
                                   double tol, double* off)
{
    const int n = int(a.size());
    if (n == 0 || a.size() != b.size()) return {};
    std::vector<ON_3dPoint> want;
    for (const ON_3dPoint& p : a) want.push_back(image * p);
    std::vector<int> best;
    double bestOff = tol;
    for (int turn : {1, -1})
        for (int from = 0; from < (closed ? n : 1); ++from) {
            const int s = closed ? from : turn > 0 ? 0 : n - 1;
            double d = 0;
            for (int k = 0; k < n && d <= bestOff; ++k) d = std::max(d, want[size_t(k)].DistanceTo(b[size_t(((s + turn * k) % n + n) % n)]));
            if (d > bestOff || (!best.empty() && d >= bestOff)) continue;
            bestOff = d;
            best.resize(size_t(n));
            for (int k = 0; k < n; ++k) best[size_t(k)] = ((s + turn * k) % n + n) % n;
        }
    if (off && !best.empty()) *off = bestOff;
    return best;
}

ON_3dPoint balloonOntoSymmetry(ON_3dPoint p, int axes, const ON_3dPoint& center, double tol)
{
    for (int a = 0; a < 3; ++a)
        if ((axes & (1 << a)) && std::abs(p[a] - center[a]) <= tol) p[a] = center[a];
    return p;
}

std::vector<ObjectId> balloonMirror(Document& doc, const std::vector<ObjectId>& balloons, const ON_Plane& plane)
{
    std::vector<ObjectId> out;
    const ON_Xform m = ON_Xform::MirrorTransformation(plane.plane_equation);
    for (ObjectId b : balloons)
        if (const ObjectId id = balloonCopy(doc, b, m)) out.push_back(id);
    return out;
}

std::vector<std::vector<ON_3dPoint>> balloonTweenPoints(const ON_Curve& a, const ON_Curve& b, bool closed, int count)
{
    std::vector<std::vector<ON_3dPoint>> out;
    count = std::clamp(count, 1, 32);
    // Enough samples for the busier of the two (twice its points, 6 to 48).
    const int na = int(balloonThroughPoints(a, 1e-3).size()), nb = int(balloonThroughPoints(b, 1e-3).size());
    const int n = std::clamp(2 * std::max(na, nb), closed ? 6 : 4, 48);
    std::vector<ON_3dPoint> pa = balloonRebuild(a, n), pb = balloonRebuild(b, n);
    if (pa.size() != pb.size() || pa.empty()) return out;
    const size_t m = pa.size();
    // Lined up: b turned round (and, closed, its start moved) to lie closest to a.
    auto cost = [&](bool reverse, size_t shift) {
        double c = 0;
        for (size_t i = 0; i < m; ++i) {
            const size_t j = reverse ? (shift + m - i) % m : (shift + i) % m;
            c += pa[i].DistanceToSquared(pb[j]);
        }
        return c;
    };
    bool bestReverse = false;
    size_t bestShift = 0;
    double best = cost(false, 0);
    if (closed) {
        for (int r = 0; r < 2; ++r)
            for (size_t s = 0; s < m; ++s)
                if (const double c = cost(r == 1, s); c < best) best = c, bestReverse = r == 1, bestShift = s;
    } else if (pa.front().DistanceTo(pb.back()) + pa.back().DistanceTo(pb.front()) <
               pa.front().DistanceTo(pb.front()) + pa.back().DistanceTo(pb.back())) {
        std::reverse(pb.begin(), pb.end());
    }
    if (closed) {
        std::vector<ON_3dPoint> q(m);
        for (size_t i = 0; i < m; ++i) q[i] = pb[bestReverse ? (bestShift + m - i) % m : (bestShift + i) % m];
        pb = q;
    }
    for (int k = 1; k <= count; ++k) {
        const double t = double(k) / (count + 1);
        std::vector<ON_3dPoint> row(m);
        for (size_t i = 0; i < m; ++i) row[i] = (1 - t) * pa[i] + t * pb[i];
        out.push_back(std::move(row));
    }
    return out;
}

std::vector<ObjectId> balloonTween(Document& doc, ObjectId a, ObjectId b, int count, std::string* why)
{
    std::vector<ObjectId> out;
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return out;
    };
    const auto ia = balloonCurrentInfo(doc, a), ib = balloonCurrentInfo(doc, b);
    if (!ia || !ib || a == b) return fail("Select two balloons.");
    if (ia->sphere != ib->sphere) return fail("Tween takes two tubes or two spheres.");
    if (!ia->sphere && ia->closed != ib->closed) return fail("Both tubes must be open, or both loops.");
    const Object la = *doc.find(a), lb = *doc.find(b);
    count = std::clamp(count, 1, 32);
    auto blend = [](const ON_Color& p, const ON_Color& q, double t) {
        if (p == ON_Color::UnsetColor) return q;
        if (q == ON_Color::UnsetColor) return p;
        return ON_Color(int(std::lround((1 - t) * p.Red() + t * q.Red())), int(std::lround((1 - t) * p.Green() + t * q.Green())),
                        int(std::lround((1 - t) * p.Blue() + t * q.Blue())));
    };
    std::vector<std::vector<ON_3dPoint>> rows;
    if (!ia->sphere) {
        const auto ca = balloonCenterlineCurve(doc, a), cb = balloonCenterlineCurve(doc, b);
        if (!ca || !cb) return fail("A tube's centerline could not be made.");
        rows = balloonTweenPoints(*ca, *cb, ia->closed, count);
        if (int(rows.size()) != count) return fail("The tubes could not be blended.");
    }
    for (int k = 1; k <= count; ++k) {
        const double t = double(k) / (count + 1);
        BalloonInfo info = *ia;
        info.radius = (1 - t) * ia->radius + t * ib->radius;
        if (info.sphere) info.center = (1 - t) * ia->center + t * ib->center;
        else info.through = rows[size_t(k - 1)];
        info.capStart = ia->capStart || ib->capStart;
        info.capEnd = ia->capEnd || ib->capEnd;
        if (const ObjectId id = addLike(doc, t <= 0.5 ? la : lb, info, blend(la.color, lb.color, t), why)) out.push_back(id);
    }
    return out;
}

int balloonSetColor(Document& doc, const std::vector<ObjectId>& balloons, const ON_Color& color)
{
    int n = 0;
    for (ObjectId b : balloons) {
        if (!doc.find(b)) continue;
        doc.setObjectColor(b, color);
        if (const ObjectId c = balloonCenterlineOf(doc, b)) doc.setObjectColor(c, color);
        ++n;
    }
    return n;
}

BalloonSettings& balloonSettings()
{
    static BalloonSettings s;
    return s;
}

const std::vector<ON_Color>& balloonSwatches()
{
    // Latex-balloon colours: teal, red, orange, yellow, lime, green, sky, blue, violet, pink, white, black.
    static const std::vector<ON_Color> s = {
        ON_Color(33, 143, 134), ON_Color(214, 40, 57),  ON_Color(242, 120, 40), ON_Color(247, 200, 46),
        ON_Color(160, 210, 60), ON_Color(46, 160, 80),  ON_Color(80, 180, 230), ON_Color(40, 80, 200),
        ON_Color(130, 70, 190), ON_Color(240, 120, 170), ON_Color(244, 242, 236), ON_Color(30, 30, 34)};
    return s;
}

ON_3dVector balloonAxis(int axis) { return axis == 1 ? ON_3dVector::YAxis : axis == 2 ? ON_3dVector::ZAxis : ON_3dVector::XAxis; }

}  // namespace dn

DN_HISTORY("BalloonTube", dn::balloonTubeAgain)
