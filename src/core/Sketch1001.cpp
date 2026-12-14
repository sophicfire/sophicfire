// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch architectural tools, geometry side (docs/commands/sketch_1001_*.md; see Sketch1001.h).

#include "core/Sketch1001.h"

#include "core/CountLimit.h"
#include "core/arch/Roof.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace dn::s1001 {

namespace {

// A point of a section (x along, y up or out).
struct Pt2 {
    double x = 0, y = 0;
    Pt2() = default;
    Pt2(double a, double b) : x(a), y(b) {}
};

bool fail(std::string* why, const char* text)
{
    if (why) *why = text;
    return false;
}
ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}
ON_3dPoint P(const ON_3dPoint& o, const ON_3dVector& x, const ON_3dVector& y, double a, double b) { return o + a * x + b * y; }
std::vector<ON_3dPoint> moved(std::vector<ON_3dPoint> pts, const ON_3dVector& v)
{
    for (auto& p : pts) p = p + v;
    return pts;
}
// A face's loops as points (outer first).
std::vector<std::vector<ON_3dPoint>> loopPoints(const SketchModel& m, int f)
{
    std::vector<std::vector<ON_3dPoint>> out;
    for (const auto& loop : m.faceLoops(f)) {
        out.emplace_back();
        for (int v : loop) out.back().push_back(m.point(v));
    }
    return out;
}
bool faceOk(const SketchModel& m, int f) { return f >= 0 && f < int(m.faces().size()) && m.faces()[size_t(f)].alive; }
// Whether every edge of face f is used by it alone (a face standing free, not part of a solid).
bool freeFace(const SketchModel& m, int f)
{
    for (const auto& loop : m.faceLoops(f))
        for (size_t i = 0; i < loop.size(); ++i) {
            const int e = m.findEdge(loop[i], loop[(i + 1) % loop.size()]);
            if (e >= 0 && m.facesOfEdge(e).size() > 1) return false;
        }
    return true;
}
// Signed area of a loop about a normal.
double areaAbout(const std::vector<ON_3dPoint>& loop, const ON_3dVector& n) { return 0.5 * (loopNormal(loop) * n); }

// A rectangular face's frame: origin a corner, x its most level side, y up the face; false when it is no rectangle.
bool rectFrame(const SketchModel& m, int f, ON_3dPoint& O, ON_3dVector& ex, ON_3dVector& ey, double& lx, double& ly)
{
    if (!faceOk(m, f) || !m.faces()[size_t(f)].holes.empty()) return false;
    std::vector<ON_3dPoint> pts = facePoints(m, f);
    if (pts.size() != 4) return false;
    const ON_3dVector n = m.faces()[size_t(f)].normal;
    for (size_t i = 0; i < 4; ++i) {
        const ON_3dVector a = unit(pts[(i + 1) % 4] - pts[i]), b = unit(pts[(i + 2) % 4] - pts[(i + 1) % 4]);
        if (std::abs(a * b) > 1e-6) return false;
    }
    // The most level side's direction.
    size_t k = 0;
    double best = 2;
    for (size_t i = 0; i < 4; ++i) {
        const double z = std::abs(unit(pts[(i + 1) % 4] - pts[i]).z);
        if (z < best - 1e-9) best = z, k = i;
    }
    ex = unit(pts[(k + 1) % 4] - pts[k]);
    ey = unit(ON_CrossProduct(n, ex));
    if (ey.z < -1e-9 || (std::abs(ey.z) <= 1e-9 && ey * ON_3dVector::YAxis < 0 && std::abs(n.z) > 0.999)) {
        ex = -ex;
        ey = -ey;
    }
    // The corner lowest in both.
    O = pts[0];
    for (const auto& p : pts)
        if ((p - pts[0]) * ex + (p - pts[0]) * ey < (O - pts[0]) * ex + (O - pts[0]) * ey - 1e-12) O = p;
    lx = ly = 0;
    for (const auto& p : pts) {
        lx = std::max(lx, (p - O) * ex);
        ly = std::max(ly, (p - O) * ey);
    }
    return lx > 0 && ly > 0;
}

// The normal offset (along the face's normal) where a part `depth` deep starts for a location.
double locStart(Location loc, double depth)
{
    switch (loc) {
    case Location::Front: return 0;
    case Location::Middle: return -depth / 2;
    case Location::Back: return -depth;
    }
    return 0;
}

}  // namespace

// ---------------------------------------------------------------- spreading

std::vector<double> spreadPositions(double L, Spread spread, int count, Arrange arrange, double distance, From from,
                                    double maxLength)
{
    std::vector<double> out;
    const double eps = 1e-9 * std::max(1.0, L);
    if (L <= 0) return out;
    if (spread == Spread::MaxLength) {
        if (maxLength <= 0) return out;
        count = std::max(1, int(std::ceil(L / maxLength - 1e-9)));
        spread = Spread::Count;
        arrange = Arrange::Ends;
    }
    if (spread == Spread::Count) {
        count = std::max(1, count);
        if (arrange == Arrange::Ends)
            for (int k = 0; k <= count; ++k) out.push_back(L * k / count);
        else
            for (int k = 0; k < count; ++k) out.push_back(L * (k + 0.5) / count);
        return out;
    }
    if (distance <= 0) return out;
    if (from == From::Start) {
        for (int k = 0; k * distance <= L + eps; ++k) out.push_back(std::min(L, k * distance));
        return out;
    }
    const double mid = L / 2, off = from == From::Middle ? 0 : distance / 2;
    for (int k = 0;; ++k) {
        const double d = off + k * distance;
        if (d > mid + eps) break;
        out.push_back(mid - d);
        if (d > eps) out.push_back(mid + d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

double polylineLength(const std::vector<ON_3dPoint>& pts, bool horizontal)
{
    double s = 0;
    for (size_t i = 1; i < pts.size(); ++i) {
        ON_3dVector d = pts[i] - pts[i - 1];
        if (horizontal) d.z = 0;
        s += d.Length();
    }
    return s;
}

ON_3dPoint pointAlong(const std::vector<ON_3dPoint>& pts, double s, bool horizontal)
{
    if (pts.empty()) return ON_3dPoint::UnsetPoint;
    for (size_t i = 1; i < pts.size(); ++i) {
        ON_3dVector d = pts[i] - pts[i - 1];
        if (horizontal) d.z = 0;
        const double l = d.Length();
        if (s <= l || i + 1 == pts.size()) return l > 0 ? pts[i - 1] + (std::min(s, l) / l) * (pts[i] - pts[i - 1]) : pts[i];
        s -= l;
    }
    return pts.back();
}

// ---------------------------------------------------------------- frames and polygons

ON_Plane levelFrame(const ON_3dPoint& origin, const ON_3dVector& normal)
{
    const ON_3dVector n = unit(normal);
    ON_3dVector x = std::abs(n.z) > 0.999 ? ON_3dVector::XAxis : unit(ON_CrossProduct(ON_3dVector::ZAxis, n));
    x = unit(x - (x * n) * n);
    const ON_3dVector y = unit(ON_CrossProduct(n, x));
    ON_Plane pl(origin, x, y);
    pl.zaxis = n;
    pl.UpdateEquation();
    return pl;
}

ON_Plane faceFrame(const SketchModel& m, int f)
{
    const auto& F = m.faces()[size_t(f)];
    return levelFrame(m.point(F.outer.front()), F.normal);
}

ON_3dVector loopNormal(const std::vector<ON_3dPoint>& loop)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < loop.size(); ++i) {
        const ON_3dPoint& a = loop[i];
        const ON_3dPoint& b = loop[(i + 1) % loop.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

std::vector<ON_3dPoint> facePoints(const SketchModel& m, int f)
{
    std::vector<ON_3dPoint> out;
    for (int v : m.faces()[size_t(f)].outer) out.push_back(m.point(v));
    return out;
}

std::vector<ON_3dPoint> offsetPolyline(const std::vector<ON_3dPoint>& pts, bool closed, const ON_3dVector& normal, double d)
{
    const size_t n = pts.size();
    if (n < 2) return pts;
    const ON_3dVector N = unit(normal);
    const size_t segs = closed ? n : n - 1;
    std::vector<ON_3dVector> left(segs);
    for (size_t i = 0; i < segs; ++i) left[i] = unit(ON_CrossProduct(N, unit(pts[(i + 1) % n] - pts[i])));
    std::vector<ON_3dPoint> out(n);
    for (size_t i = 0; i < n; ++i) {
        const bool hasPrev = closed || i > 0, hasNext = closed || i + 1 < n;
        const ON_3dVector lp = hasPrev ? left[(i + segs - 1) % segs] : left[0];
        const ON_3dVector ln = hasNext ? left[i % segs] : left[segs - 1];
        ON_3dVector mdir = lp + ln;
        if (!mdir.Unitize() || mdir * ln < 0.05) {
            out[i] = pts[i] + d * ln;
            continue;
        }
        out[i] = pts[i] + (d / (mdir * ln)) * mdir;
    }
    return out;
}

std::vector<std::pair<double, double>> lineInPolygon(const std::vector<std::vector<ON_3dPoint>>& loops, const ON_3dPoint& at,
                                                     const ON_3dVector& dirIn)
{
    std::vector<std::pair<double, double>> out;
    if (loops.empty()) return out;
    const ON_3dVector u = unit(dirIn);
    const ON_3dVector n = unit(loopNormal(loops[0]));
    const ON_3dVector w = unit(ON_CrossProduct(n, u));
    std::vector<double> ts;
    for (const auto& loop : loops)
        for (size_t i = 0; i < loop.size(); ++i) {
            const ON_3dPoint a = loop[i], b = loop[(i + 1) % loop.size()];
            double ha = (a - at) * w, hb = (b - at) * w;
            if (std::abs(ha) < 1e-12) ha = 0;
            if (std::abs(hb) < 1e-12) hb = 0;
            if ((ha < 0) == (hb < 0)) continue;
            const double sa = (a - at) * u, sb = (b - at) * u;
            ts.push_back(sa + (sb - sa) * (-ha) / (hb - ha));
        }
    std::sort(ts.begin(), ts.end());
    for (size_t i = 0; i + 1 < ts.size(); i += 2) out.emplace_back(ts[i], ts[i + 1]);
    return out;
}

// ---------------------------------------------------------------- solids

bool addPrism(SketchModel& out, const std::vector<ON_3dPoint>& base, const ON_3dVector& v,
              const std::vector<std::vector<ON_3dPoint>>& holesIn)
{
    if (base.size() < 3 || v.Length() <= out.tolerance()) return false;
    ON_3dVector np = loopNormal(base);
    if (!np.Unitize()) return false;
    const double sgn = np * v > 0 ? 1 : -1;
    std::vector<std::vector<ON_3dPoint>> holes = holesIn;
    for (auto& h : holes)
        if (loopNormal(h) * np > 0) std::reverse(h.begin(), h.end());
    SketchModel t(out.tolerance(), out.angleTolerance());
    std::vector<std::vector<ON_3dPoint>> topHoles;
    for (const auto& h : holes) topHoles.push_back(moved(h, v));
    if (t.addFaceRaw(base, holes, -sgn * np) < 0) return false;
    if (t.addFaceRaw(moved(base, v), topHoles, sgn * np) < 0) return false;
    std::vector<const std::vector<ON_3dPoint>*> loops{&base};
    for (const auto& h : holes) loops.push_back(&h);
    for (const auto* L : loops)
        for (size_t i = 0; i < L->size(); ++i) {
            const ON_3dPoint a = (*L)[i], b = (*L)[(i + 1) % L->size()];
            if (a.DistanceTo(b) <= out.tolerance()) continue;
            const ON_3dVector outward = ON_CrossProduct(b - a, np);
            ON_3dVector q = ON_CrossProduct(b - a, v);
            if (q * outward < 0) q = -q;
            t.addFaceRaw({a, b, b + v, a + v}, {}, q);
        }
    out.append(t);
    return true;
}

bool addBox(SketchModel& out, const ON_3dPoint& c, const ON_3dVector& x, const ON_3dVector& y, const ON_3dVector& z)
{
    if (x.Length() <= out.tolerance() || y.Length() <= out.tolerance()) return false;
    return addPrism(out, {c, c + x, c + x + y, c + y}, z);
}

// ---------------------------------------------------------------- corners

namespace {

// The corner at v replaced by a chain of points from its first edge to its second; `pointsFor` gets the unit
// directions along the two edges, the corner and the edges' lengths, and gives the chain (first and last on the edges).
bool replaceCorner(SketchModel& m, int v, std::string* why,
                   const std::function<bool(const ON_3dPoint&, const ON_3dVector&, const ON_3dVector&, double, double,
                                            std::vector<ON_3dPoint>&, bool&)>& pointsFor,
                   int firstEdge = -1)
{
    if (v < 0 || v >= int(m.vertices().size()) || !m.vertices()[size_t(v)].alive) return fail(why, "Pick a corner.");
    auto es = m.edgesAt(v);
    // Card SK-SIZE: a solid's corner (three or more edges with faces) said for what it is, and what to do instead.
    if (es.size() > 2 && !m.facesAt(v).empty())
        return fail(why, ("This corner has " + std::to_string(es.size()) +
                          " edges (a solid's corner). SketchChamfer and SketchFillet cut or round corners of flat shapes (two "
                          "edges meeting); to bevel a solid's edge use ChamferEdge (or FilletEdge to round it) from Solid Tools.")
                             .c_str());
    if (es.size() != 2) return fail(why, "Pick a corner where exactly two edges meet.");
    if (firstEdge >= 0 && es[1] == firstEdge) std::swap(es[0], es[1]);
    const ON_3dPoint V = m.point(v);
    auto other = [&](int e) { return m.edges()[size_t(e)].v[0] == v ? m.edges()[size_t(e)].v[1] : m.edges()[size_t(e)].v[0]; };
    const ON_3dPoint A = m.point(other(es[0])), B = m.point(other(es[1]));
    const ON_3dVector u1 = unit(A - V), u2 = unit(B - V);
    const double c = u1 * u2;
    if (c > std::cos(ON_PI / 180) || c < -std::cos(ON_PI / 180)) return fail(why, "The two edges run straight on.");
    const auto at = m.facesAt(v);
    const auto f1 = m.facesOfEdge(es[0]), f2 = m.facesOfEdge(es[1]);
    if (at.size() > 1 || f1.size() != at.size() || f2.size() != at.size())
        return fail(why, "That corner is on a solid's edge: round or cut the profile before pushing it.");
    std::vector<ON_3dPoint> chain;
    bool arc = false;
    if (!pointsFor(V, u1, u2, A.DistanceTo(V), B.DistanceTo(V), chain, arc)) return fail(why, "Too big for the edges at that corner.");
    const double tol = m.tolerance();
    const ON_3dPoint inside = V + 0.02 * V.DistanceTo(chain.front()) * u1 + 0.02 * V.DistanceTo(chain.back()) * u2;
    if (at.size() == 1 && !m.pointInFace(at[0], inside)) return fail(why, "Only a corner pointing out of its face can be rounded or cut.");
    m.addPolyline(chain, false, arc ? m.newCurveId() : -1);
    if (at.size() == 1)
        if (const int w = m.faceAt(inside); w >= 0) m.deleteFace(w);
    const int vv = m.findVertex(V);
    for (const ON_3dPoint& t : {chain.front(), chain.back()}) {
        const int e = m.findEdge(vv, m.findVertex(t));
        if (e >= 0) m.deleteEdge(e);
    }
    (void)tol;
    return true;
}

}  // namespace

CornerSize cornerSize(const SketchModel& m, int v, int firstEdge)
{
    CornerSize c;
    if (v < 0 || v >= int(m.vertices().size()) || !m.vertices()[size_t(v)].alive) return c;
    auto es = m.edgesAt(v);
    c.edges = int(es.size());
    if (es.size() != 2) return c;
    if (firstEdge >= 0 && es[1] == firstEdge) std::swap(es[0], es[1]);
    const ON_3dPoint V = m.point(v);
    auto other = [&](int e) { return m.edges()[size_t(e)].v[0] == v ? m.edges()[size_t(e)].v[1] : m.edges()[size_t(e)].v[0]; };
    const ON_3dPoint A = m.point(other(es[0])), B = m.point(other(es[1]));
    c.l1 = A.DistanceTo(V), c.l2 = B.DistanceTo(V);
    c.angle = std::acos(std::clamp(unit(A - V) * unit(B - V), -1.0, 1.0));
    c.ok = c.l1 > m.tolerance() && c.l2 > m.tolerance();
    return c;
}

double CornerSize::maxRadius() const { return std::min(l1, l2) * std::tan(angle / 2); }

bool filletCorner(SketchModel& m, int v, double r, int segments, std::string* why)
{
    if (r <= m.tolerance()) return fail(why, "The radius must be more than 0.");
    segments = std::clamp(segments, 1, 360);
    return replaceCorner(m, v, why, [&](const ON_3dPoint& V, const ON_3dVector& u1, const ON_3dVector& u2, double l1, double l2,
                                        std::vector<ON_3dPoint>& chain, bool& arc) {
        const double th = std::acos(std::clamp(u1 * u2, -1.0, 1.0));
        const double L = r / std::tan(th / 2);
        if (L > l1 + m.tolerance() || L > l2 + m.tolerance()) return false;
        const ON_3dPoint t1 = V + std::min(L, l1) * u1, t2 = V + std::min(L, l2) * u2;
        const ON_3dPoint C = V + (r / std::sin(th / 2)) * unit(u1 + u2);
        const ON_3dVector s = t1 - C, e = t2 - C;
        const ON_3dVector k = unit(ON_CrossProduct(s, e));
        const double phi = ON_PI - th;
        chain = {t1};
        for (int i = 1; i < segments; ++i) {
            ON_3dVector w = s;
            w.Rotate(phi * i / segments, k);
            chain.push_back(C + w);
        }
        chain.push_back(t2);
        arc = true;
        return true;
    });
}

bool chamferCorner(SketchModel& m, int v, double d1, double d2, std::string* why, int firstEdge)
{
    if (d1 <= m.tolerance() || d2 <= m.tolerance()) return fail(why, "Both distances must be more than 0.");
    return replaceCorner(m, v, why, [&](const ON_3dPoint& V, const ON_3dVector& u1, const ON_3dVector& u2, double l1, double l2,
                                        std::vector<ON_3dPoint>& chain, bool& arc) {
        if (d1 > l1 + m.tolerance() || d2 > l2 + m.tolerance()) return false;
        chain = {V + std::min(d1, l1) * u1, V + std::min(d2, l2) * u2};
        arc = false;
        return true;
    }, firstEdge);
}

// ---------------------------------------------------------------- extend

double extendEdge(SketchModel& m, int e, int end, double length, std::string* why)
{
    if (e < 0 || e >= int(m.edges().size()) || !m.edges()[size_t(e)].alive) return fail(why, "Pick an edge."), 0.0;
    const auto& E = m.edges()[size_t(e)];
    if (E.v[0] != end && E.v[1] != end) return fail(why, "Pick near an end of the edge."), 0.0;
    const ON_3dPoint W = m.point(end), S = m.point(E.v[0] == end ? E.v[1] : E.v[0]);
    const ON_3dVector d = unit(W - S);
    const double tol = m.tolerance();
    double best = 1e300;
    for (int g = 0; g < int(m.edges().size()); ++g) {
        const auto& G = m.edges()[size_t(g)];
        if (!G.alive || g == e || G.v[0] == end || G.v[1] == end) continue;
        const ON_3dPoint A = m.point(G.v[0]);
        const ON_3dVector d2 = m.point(G.v[1]) - A, r = W - A;
        const double b = d * d2, c = d2 * d2, dd = d * r, ee = d2 * r, den = c - b * b;
        if (std::abs(den) <= 1e-12 * c) continue;
        const double t = (b * ee - c * dd) / den, u = (ee - b * dd) / den;
        const double lu = std::sqrt(c);
        if (t <= tol || u < -tol / lu || u > 1 + tol / lu) continue;
        if ((W + t * d).DistanceTo(A + u * d2) > 10 * tol) continue;
        best = std::min(best, t);
    }
    for (int f = 0; f < int(m.faces().size()); ++f) {
        if (!m.faces()[size_t(f)].alive) continue;
        const ON_Plane pl = m.facePlane(f);
        const double den = d * pl.zaxis;
        if (std::abs(den) < 1e-9) continue;
        const double t = ((pl.origin - W) * pl.zaxis) / den;
        if (t <= tol || t >= best) continue;
        if (m.pointInFace(f, W + t * d)) best = t;
    }
    if (best >= 1e299) {
        if (length <= tol) return fail(why, "It meets nothing going on along it; type a length."), 0.0;
        best = length;
    }
    m.addEdge(W, W + best * d);
    return best;
}

// ---------------------------------------------------------------- level lines on faces

std::vector<std::pair<ON_3dPoint, ON_3dPoint>> levelSegments(const SketchModel& m, int f, double z)
{
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> out;
    if (!faceOk(m, f)) return out;
    const ON_3dVector n = m.faces()[size_t(f)].normal;
    if (std::abs(n.z) > 0.999) return out;
    const ON_3dVector u = unit(ON_CrossProduct(ON_3dVector::ZAxis, n));
    const ON_3dVector y = unit(ON_CrossProduct(n, u));
    const ON_3dPoint O = m.point(m.faces()[size_t(f)].outer.front());
    const ON_3dPoint at = O + ((z - O.z) / y.z) * y;
    for (const auto& [a, b] : lineInPolygon(loopPoints(m, f), at, u))
        if (b - a > m.tolerance()) out.emplace_back(at + a * u, at + b * u);
    return out;
}

int sliceFace(SketchModel& m, int f, double start, double spacing)
{
    if (!faceOk(m, f) || spacing <= m.tolerance()) return 0;
    double zmin = 1e300, zmax = -1e300;
    for (int v : m.faces()[size_t(f)].outer) zmin = std::min(zmin, m.point(v).z), zmax = std::max(zmax, m.point(v).z);
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    int lines = 0;
    for (double z = start; z < zmax - m.tolerance(); z += spacing) {
        if (z <= zmin + m.tolerance()) continue;
        auto s = levelSegments(m, f, z);
        if (!s.empty()) ++lines;
        segs.insert(segs.end(), s.begin(), s.end());
        if (segs.size() > 4000) break;
    }
    for (const auto& [a, b] : segs) m.addEdge(a, b);
    return lines;
}

// ---------------------------------------------------------------- extrusions

int extrudeAlong(SketchModel& m, int f, const std::vector<ON_3dPoint>& pathIn, std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a face as the profile."), 0;
    std::vector<ON_3dPoint> path;
    for (const auto& p : pathIn)
        if (path.empty() || path.back().DistanceTo(p) > m.tolerance()) path.push_back(p);
    if (path.size() < 2) return fail(why, "The path is too short."), 0;
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const ON_3dVector d0 = path[1] - path[0], dl = path.back() - path[path.size() - 2];
    if (std::abs(unit(d0) * N) < 1e-3) return fail(why, "The path starts along the face's plane."), 0;
    const auto loops = loopPoints(m, f);
    const bool isFree = freeFace(m, f);
    SketchModel t(m.tolerance(), m.angleTolerance());
    for (size_t k = 0; k + 1 < path.size(); ++k) {
        const ON_3dVector o0 = path[k] - path[0], o1 = path[k + 1] - path[0];
        for (const auto& L : loops)
            for (size_t i = 0; i < L.size(); ++i) {
                const ON_3dPoint a = L[i], b = L[(i + 1) % L.size()];
                const ON_3dVector outward = ON_CrossProduct(b - a, N);
                ON_3dVector q = ON_CrossProduct(b - a, o1 - o0);
                if (q * outward < 0) q = -q;
                t.addFaceRaw({a + o0, b + o0, b + o1, a + o1}, {}, q);
            }
    }
    const ON_3dVector startN = N * d0 > 0 ? -N : N, endN = N * dl > 0 ? N : -N;
    std::vector<std::vector<ON_3dPoint>> holes(loops.begin() + 1, loops.end()), endHoles;
    const ON_3dVector oe = path.back() - path[0];
    for (const auto& h : holes) endHoles.push_back(moved(h, oe));
    if (isFree) t.addFaceRaw(loops[0], holes, startN);
    t.addFaceRaw(moved(loops[0], oe), endHoles, endN);
    m.deleteFace(f);
    m.merge(t);
    return t.faceCount();
}

double taperInsetLimit(const SketchModel& m, int f)
{
    if (!faceOk(m, f)) return 0;
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const auto B = facePoints(m, f);
    auto folds = [&](double inset) {
        const auto T = offsetPolyline(B, true, N, inset);
        for (size_t i = 0; i < B.size(); ++i) {
            const ON_3dVector a = B[(i + 1) % B.size()] - B[i], b = T[(i + 1) % T.size()] - T[i];
            if (a * b <= 0 || b.Length() <= m.tolerance()) return true;
        }
        return false;
    };
    double hi = 0;
    for (size_t i = 0; i < B.size(); ++i) hi = std::max(hi, B[i].DistanceTo(B[(i + 1) % B.size()]));
    if (hi <= 0 || folds(0)) return 0;
    double lo = 0;
    for (int k = 0; k < 50; ++k) {
        const double mid = (lo + hi) / 2;
        (folds(mid) ? hi : lo) = mid;
    }
    return lo;
}

int extrudeTaper(SketchModel& m, int f, double h, double inset, std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a face."), 0;
    if (!m.faces()[size_t(f)].holes.empty()) return fail(why, "A face with holes cannot be tapered."), 0;
    if (h <= m.tolerance()) return fail(why, "The height must be more than 0."), 0;
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const auto B = facePoints(m, f);
    auto T = offsetPolyline(B, true, N, inset);
    for (size_t i = 0; i < B.size(); ++i) {
        const ON_3dVector a = B[(i + 1) % B.size()] - B[i], b = T[(i + 1) % T.size()] - T[i];
        if (a * b <= 0 || b.Length() <= m.tolerance()) return fail(why, "That inset folds the top over itself; try a smaller one."), 0;
    }
    T = moved(T, h * N);
    const bool isFree = freeFace(m, f);
    SketchModel t(m.tolerance(), m.angleTolerance());
    for (size_t i = 0; i < B.size(); ++i) {
        const size_t j = (i + 1) % B.size();
        const ON_3dVector outward = ON_CrossProduct(B[j] - B[i], N);
        ON_3dVector q = ON_CrossProduct(B[j] - B[i], T[i] - B[i]);
        if (q * outward < 0) q = -q;
        t.addFaceRaw({B[i], B[j], T[j], T[i]}, {}, q);
    }
    t.addFaceRaw(T, {}, N);
    if (isFree) t.addFaceRaw(B, {}, -N);
    m.deleteFace(f);
    m.merge(t);
    return t.faceCount();
}

// ---------------------------------------------------------------- revolve

int revolve(SketchModel& out, const std::vector<ON_3dPoint>& profIn, bool closed, const ON_Line& axis, double angleDeg,
            int segments, double scale, std::string* why)
{
    const double tol = out.tolerance();
    std::vector<ON_3dPoint> prof;
    for (const auto& p : profIn)
        if (prof.empty() || prof.back().DistanceTo(p) > tol) prof.push_back(p);
    if (closed && prof.size() > 2 && prof.front().DistanceTo(prof.back()) <= tol) prof.pop_back();
    if (prof.size() < (closed ? 3u : 2u)) return fail(why, "The profile is too short."), 0;
    const ON_3dPoint A = axis.from;
    ON_3dVector U = axis.Direction();
    if (!U.Unitize()) return fail(why, "The axis has no length."), 0;
    segments = std::clamp(segments, 2, 720);
    if (std::abs(angleDeg) < 1) return fail(why, "The angle is too small."), 0;
    const bool full = std::abs(angleDeg) >= 360 - 1e-6;
    if (full) angleDeg = angleDeg < 0 ? -360 : 360;
    ON_3dVector X0 = ON_3dVector::ZeroVector;
    for (const auto& p : prof) {
        const ON_3dVector r = (p - A) - ((p - A) * U) * U;
        if (r.Length() > tol) {
            X0 = unit(r);
            break;
        }
    }
    if (X0.IsZero()) return fail(why, "The profile lies on the axis."), 0;
    const ON_3dVector Y0 = unit(ON_CrossProduct(U, X0));
    const double ang = angleDeg * ON_PI / 180;
    auto R = [&](const ON_3dPoint& p, int k) {
        const double th = ang * k / segments;
        const ON_3dVector r = p - A;
        const double a = r * U, x = r * X0, y = r * Y0;
        const double c = std::cos(th), s = std::sin(th);
        return A + a * U + (x * c - y * s) * X0 + scale * (x * s + y * c) * Y0;
    };
    struct Piece {
        std::vector<ON_3dPoint> pts;
        ON_3dVector n;
    };
    std::vector<Piece> pieces;
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> diagonals, meridians;
    const size_t np = prof.size(), nseg = closed ? np : np - 1;
    for (int k = 0; k < segments; ++k) {
        const int k1 = k + 1;
        for (size_t i = 0; i < nseg; ++i) {
            const ON_3dPoint& p = prof[i];
            const ON_3dPoint& q = prof[(i + 1) % np];
            std::vector<ON_3dPoint> quad{R(p, k), R(q, k), R(q, k1), R(p, k1)}, pts;
            for (const auto& x : quad)
                if (pts.empty() || pts.back().DistanceTo(x) > tol) pts.push_back(x);
            while (pts.size() > 1 && pts.front().DistanceTo(pts.back()) <= tol) pts.pop_back();
            if (pts.size() < 3) continue;
            if (k > 0 || full) meridians.emplace_back(quad[0], quad[1]);
            if (pts.size() == 4) {
                ON_Plane pl;
                pl.CreateFromPoints(pts[0], pts[1], pts[2]);
                if (std::abs(pl.DistanceTo(pts[3])) > tol) {
                    pieces.push_back({{pts[0], pts[1], pts[2]}, loopNormal({pts[0], pts[1], pts[2]})});
                    pieces.push_back({{pts[0], pts[2], pts[3]}, loopNormal({pts[0], pts[2], pts[3]})});
                    diagonals.emplace_back(pts[0], pts[2]);
                    continue;
                }
            }
            pieces.push_back({pts, loopNormal(pts)});
        }
    }
    if (pieces.empty()) return fail(why, "Nothing to turn."), 0;
    // Facing away from the axis, mostly.
    double sum = 0;
    for (const auto& pc : pieces) {
        ON_3dPoint c(0, 0, 0);
        for (const auto& p : pc.pts) c = c + p;
        c = c / double(pc.pts.size());
        const ON_3dVector r = (c - A) - ((c - A) * U) * U;
        sum += pc.n * unit(r);
    }
    const double flip = sum < 0 ? -1 : 1;
    SketchModel t(tol, out.angleTolerance());
    for (const auto& pc : pieces) t.addFaceRaw(pc.pts, {}, flip * pc.n);
    if (closed && !full) {
        const double sg = angleDeg > 0 ? 1 : -1;
        std::vector<ON_3dPoint> s, e;
        for (const auto& p : prof) s.push_back(R(p, 0)), e.push_back(R(p, segments));
        ON_3dVector endDir = -std::sin(ang) * X0 + std::cos(ang) * Y0;
        t.addFaceRaw(s, {}, -sg * Y0);
        t.addFaceRaw(e, {}, sg * endDir);
    }
    // Pieces lying in one plane (a disc where the profile meets the axis) are one face.
    for (int e = 0; e < int(t.edges().size()); ++e) {
        if (!t.edges()[size_t(e)].alive) continue;
        const auto fs = t.facesOfEdge(e);
        if (fs.size() == 2 && t.coplanar(fs[0], fs[1]) && t.faces()[size_t(fs[0])].normal * t.faces()[size_t(fs[1])].normal > 0)
            t.deleteEdge(e);
    }
    for (int e = 0; e < int(t.edges().size()); ++e)
        if (t.edges()[size_t(e)].alive && t.facesOfEdge(e).empty()) t.deleteEdge(e);
    for (const auto& [a, b] : meridians) {
        const int e = t.findEdge(t.findVertex(a), t.findVertex(b));
        if (e >= 0 && t.facesOfEdge(e).size() == 2) t.setEdgeSoft(e, true);
    }
    for (const auto& [a, b] : diagonals) {
        const int e = t.findEdge(t.findVertex(a), t.findVertex(b));
        if (e >= 0) t.setEdgeHidden(e, true);
    }
    const int made = t.faceCount();
    out.append(t);
    return made;
}

// ---------------------------------------------------------------- walls

bool wallFromChain(SketchModel& out, const std::vector<ON_3dPoint>& chainIn, bool closed, Align align, double thickness,
                   double height, std::string* why)
{
    const double tol = out.tolerance();
    std::vector<ON_3dPoint> chain;
    for (const auto& p : chainIn)
        if (chain.empty() || chain.back().DistanceTo(p) > tol) chain.push_back(p);
    if (closed && chain.size() > 2 && chain.front().DistanceTo(chain.back()) <= tol) chain.pop_back();
    if (chain.size() < (closed ? 3u : 2u)) return fail(why, "The wall's line is too short.");
    for (const auto& p : chain)
        if (std::abs(p.z - chain[0].z) > tol) return fail(why, "The wall's line must lie on one level.");
    if (thickness <= tol || height <= tol) return fail(why, "Thickness and height must be more than 0.");
    double oL = thickness, oR = 0;
    if (align == Align::Center) oL = thickness / 2, oR = -thickness / 2;
    if (align == Align::Right) oL = 0, oR = -thickness;
    const auto L = offsetPolyline(chain, closed, ON_3dVector::ZAxis, oL);
    const auto R = offsetPolyline(chain, closed, ON_3dVector::ZAxis, oR);
    const ON_3dVector up(0, 0, height);
    if (!closed) {
        std::vector<ON_3dPoint> poly = L;
        poly.insert(poly.end(), R.rbegin(), R.rend());
        return addPrism(out, poly, up) || fail(why, "The wall could not be made.");
    }
    const bool lOuter = std::abs(areaAbout(L, ON_3dVector::ZAxis)) > std::abs(areaAbout(R, ON_3dVector::ZAxis));
    return addPrism(out, lOuter ? L : R, up, {lOuter ? R : L}) || fail(why, "The wall could not be made.");
}

bool cutOpening(SketchModel& m, int f, const ON_3dPoint& atIn, double w, double h, double depth, std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a face.");
    if (w <= m.tolerance() || h <= m.tolerance()) return fail(why, "Width and height must be more than 0.");
    const ON_Plane fp = m.facePlane(f);
    const ON_3dPoint at = fp.ClosestPointTo(atIn);
    const ON_Plane fr = levelFrame(at, m.faces()[size_t(f)].normal);
    const std::vector<ON_3dPoint> rect{at - (w / 2) * fr.xaxis, at + (w / 2) * fr.xaxis, at + (w / 2) * fr.xaxis + h * fr.yaxis,
                                       at - (w / 2) * fr.xaxis + h * fr.yaxis};
    for (size_t i = 0; i < 4; ++i)
        if (!m.pointInFace(f, rect[i]) || !m.pointInFace(f, 0.5 * (rect[i] + rect[(i + 1) % 4])))
            return fail(why, "The opening does not fit on the face.");
    m.addPolyline(rect, true);
    const ON_3dPoint c = at + (h / 2) * fr.yaxis;
    const int g = m.faceAt(c);
    if (g < 0) return fail(why, "The opening could not be drawn.");
    const double through = m.throughDistance(g);
    const auto r = m.pushPull(g, through > m.tolerance() ? -through : -std::max(depth, m.tolerance() * 10));
    if (!r.ok) return fail(why, r.why.empty() ? "The opening could not be cut." : r.why.c_str());
    return true;
}

bool cutWindowOrDoor(SketchModel& m, SketchModel& frameOut, int f, const ON_3dPoint& atIn, double w, double h, bool door,
                     double sill, double left, double right, bool withFrame, const FrameParams& frame, Placed* placed, std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a wall face.");
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    if (std::abs(N.z) > 0.2) return fail(why, "Pick a standing (wall) face.");
    ON_3dPoint at = m.facePlane(f).ClosestPointTo(atIn);
    const ON_Plane fr0 = levelFrame(at, N);
    // The wall surface's extent across (along the level x, which runs left to right seen from outside) and its lowest
    // point: the face and the faces joined to it in its plane (a ring of walls splits its outside at the corners).
    std::vector<int> flat{f};
    std::vector<char> seen(m.faces().size(), 0);
    seen[size_t(f)] = 1;
    for (size_t k = 0; k < flat.size(); ++k)
        for (const auto& loop : m.faceLoops(flat[k]))
            for (size_t i = 0; i < loop.size(); ++i) {
                const int e = m.findEdge(loop[i], loop[(i + 1) % loop.size()]);
                if (e < 0) continue;
                for (int g : m.facesOfEdge(e))
                    if (!seen[size_t(g)] && m.coplanar(g, f) && m.faces()[size_t(g)].normal * N > 0) {
                        seen[size_t(g)] = 1;
                        flat.push_back(g);
                    }
            }
    double lo = 1e300, hi = -1e300, low = 1e300;
    for (int g : flat)
        for (int v : m.faces()[size_t(g)].outer) {
            const double x = (m.point(v) - at) * fr0.xaxis;
            lo = std::min(lo, x), hi = std::max(hi, x);
            low = std::min(low, m.point(v).z);
        }
    // Across: from an end when given, else the click.
    double dx = 0;
    if (left >= 0) dx = lo + left + w / 2;
    else if (right >= 0) dx = hi - right - w / 2;
    at = at + dx * fr0.xaxis;
    // Up the face: a door from the floor; a window from the sill when given, else from the click.
    const double bottom = door ? low : sill >= 0 ? low + sill : at.z;
    if (fr0.yaxis.z > 1e-9) at = at + ((bottom - at.z) / fr0.yaxis.z) * fr0.yaxis;
    const ON_Plane fr = levelFrame(at, N);
    if (placed) {
        placed->left = (dx - w / 2) - lo;
        placed->right = hi - (dx + w / 2);
        placed->sill = bottom - low;
    }
    if (dx - w / 2 < lo - m.tolerance() || dx + w / 2 > hi + m.tolerance()) return fail(why, "The opening does not fit across the face there.");
    const std::vector<ON_3dPoint> rect{at - (w / 2) * fr.xaxis, at + (w / 2) * fr.xaxis, at + (w / 2) * fr.xaxis + h * fr.yaxis,
                                       at - (w / 2) * fr.xaxis + h * fr.yaxis};
    // How thick the wall is there (to place the frame in its middle), from a copy with the opening drawn.
    double t = 0;
    {
        SketchModel probe = m;
        probe.addPolyline(rect, true);
        const int g = probe.faceAt(at + (h / 2) * fr.yaxis);
        if (g >= 0) t = probe.throughDistance(g);
    }
    if (!(t > m.tolerance())) return fail(why, "There is no far side behind that face: pick a wall's face.");
    if (!cutOpening(m, f, at, w, h, t, why)) return false;
    if (placed) placed->thickness = t, placed->frame = fr;
    if (withFrame) {
        SketchModel face(m.tolerance(), m.angleTolerance());
        std::vector<ON_3dPoint> mid;
        for (const auto& q : rect) mid.push_back(q - (t / 2) * fr.zaxis);
        face.addPolyline(mid, true);
        int g = -1;
        for (int k = 0; k < int(face.faces().size()); ++k)
            if (face.faces()[size_t(k)].alive) g = k;
        if (g < 0) return fail(why, "The frame could not be laid out.");
        FrameParams fp = frame;
        fp.location = Location::Middle;
        if (!buildFrame(frameOut, face, g, door, fp, why)) return false;
    }
    return true;
}

int cutGrooves(SketchModel& m, int f, const ON_3dPoint& atIn, double a, double b, double c, double spacing, int count,
               std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a face."), 0;
    if (a <= m.tolerance() || c <= m.tolerance() || count < 1) return fail(why, "Width, depth and count must be more than 0."), 0;
    if (count > 1 && spacing < a) return fail(why, "The spacing must be at least the groove's width."), 0;
    b = std::clamp(b, 0.0, a);
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    if (std::abs(N.z) > 0.999) return fail(why, "Grooves run level across a standing or sloping face."), 0;
    const ON_3dPoint at = m.facePlane(f).ClosestPointTo(atIn);
    const ON_Plane fr = levelFrame(at, N);
    int made = 0;
    for (int k = 0; k < count; ++k) {
        const double yb = k * spacing;
        const ON_3dPoint pb = at + yb * fr.yaxis, pt = at + (yb + a) * fr.yaxis, pm = at + (yb + a / 2) * fr.yaxis;
        const int fk = m.faceAt(pm);
        if (fk < 0 || !m.coplanar(fk, f)) break;
        auto segs = levelSegments(m, fk, pb.z);
        auto top = levelSegments(m, fk, pt.z);
        segs.insert(segs.end(), top.begin(), top.end());
        for (const auto& [p, q] : segs) m.addEdge(p, q);
        const int strip = m.faceAt(pm);
        if (strip < 0) break;
        const auto r = m.pushPull(strip, -c);
        if (!r.ok) break;
        ++made;
        if (b < a - m.tolerance() && r.face >= 0) {
            std::vector<int> upper, lower;
            for (int v : m.faces()[size_t(r.face)].outer) {
                const double y = (m.point(v) - at) * fr.yaxis;
                if (std::abs(y - (yb + a)) <= 10 * m.tolerance()) upper.push_back(v);
                else if (std::abs(y - yb) <= 10 * m.tolerance()) lower.push_back(v);
            }
            const double d = (a - b) / 2;
            m.transformVertices(upper, ON_Xform::TranslationTransformation(-d * fr.yaxis));
            m.transformVertices(lower, ON_Xform::TranslationTransformation(d * fr.yaxis));
        }
    }
    if (!made) fail(why, "No groove fits on the face from there.");
    return made;
}

// ---------------------------------------------------------------- stairs

namespace {

struct Local {
    ON_3dPoint o;
    ON_3dVector r, s, z;  // run, right, up
    ON_3dPoint at(double x, double y, double h) const { return o + x * r + y * s + h * z; }
};
Local localFrame(const ON_3dPoint& base, const ON_3dVector& run)
{
    Local L;
    L.o = base;
    L.r = run;
    L.r.z = 0;
    if (!L.r.Unitize()) L.r = ON_3dVector::XAxis;
    L.z = ON_3dVector::ZAxis;
    L.s = unit(ON_CrossProduct(L.r, L.z));
    return L;
}
std::vector<ON_3dPoint> side(const Local& L, double y, const std::vector<Pt2>& xz)
{
    std::vector<ON_3dPoint> out;
    for (const auto& p : xz) out.push_back(L.at(p.x, y, p.y));
    return out;
}
// The sawtooth of n risers R and n treads T from (0,0) up: (0,R), (T,R), (T,2R) ... (nT,nR).
std::vector<Pt2> saw(int n, double R, double T)
{
    std::vector<Pt2> out;
    for (int k = 0; k < n; ++k) {
        out.emplace_back(k * T, (k + 1) * R);
        out.emplace_back((k + 1) * T, (k + 1) * R);
    }
    return out;
}
// A side stringer's outline: a band under the line z = R + (R/T)x + lift, `fv` deep (vertically), cut at x = 0 and
// x = nT, below z = 0 and above `top`.
std::vector<Pt2> stringerOutline(int n, double R, double T, double lift, double fv, double top)
{
    const double k = R / T;
    auto zt = [&](double x) { return R + k * x + lift; };
    std::vector<Pt2> out;
    const double zb0 = zt(0) - fv;
    if (zb0 >= 0) {
        out.emplace_back(0, zb0);
    } else {
        out.emplace_back(0, 0);
        out.emplace_back((fv - R - lift) / k, 0);
    }
    const double xe = n * T;
    out.emplace_back(xe, std::min(zt(xe) - fv, top - 0.05 * R));
    out.emplace_back(xe, top);
    const double xt = (top - R - lift) / k;
    if (xt > 0 && xt < xe) out.emplace_back(xt, top);
    out.emplace_back(0, std::min(zt(0), top));
    return out;
}
void addRail(SketchModel& out, const std::vector<ON_3dPoint>& pts)
{
    SketchModel t(out.tolerance(), out.angleTolerance());
    t.addPolyline(pts, false);
    out.append(t);
}

}  // namespace

void buildFlight(SketchModel& out, const ON_3dPoint& base, const ON_3dVector& run, const StairParams& p, double floor)
{
    const Local L = localFrame(base, run);
    const int n = std::max(1, p.risers);
    const double R = p.riser, T = p.tread, W = p.width;
    const double cosA = T / std::hypot(T, R);
    using S = StairParams::Style;
    if (p.style == S::Solid) {
        std::vector<Pt2> poly{{0, -floor}, {0, 0}};
        for (const auto& q : saw(n, R, T)) poly.push_back(q);
        poly.emplace_back(n * T, -floor);
        if (floor <= 0) poly.erase(poly.begin());  // (0,0) twice otherwise
        addPrism(out, side(L, 0, poly), W * L.s);
    } else if (p.style == S::Slab) {
        const double sv = p.slab / cosA, x0 = sv * T / R;
        std::vector<Pt2> poly;
        if (x0 < n * T) poly.emplace_back(x0, 0);
        poly.emplace_back(0, 0);
        for (const auto& q : saw(n, R, T)) poly.push_back(q);
        poly.emplace_back(n * T, std::max(0.0, n * R - sv));
        if (x0 >= n * T) poly.emplace_back(n * T, 0);
        addPrism(out, side(L, 0, poly), W * L.s);
    } else {
        const double e = std::min(p.stringerWidth, W / 3), d = p.slab;
        const bool mono = p.style == S::Mono;
        const double fv = p.stringerDepth / cosA;
        // Treads.
        const double y0 = mono ? 0 : e, y1 = mono ? W : W - e;
        for (int k = 0; k < n; ++k)
            addBox(out, L.at(k * T, y0, (k + 1) * R - d), T * L.r, (y1 - y0) * L.s, d * L.z);
        // Stringers.
        std::vector<double> ys = mono ? std::vector<double>{W / 2 - e / 2} : std::vector<double>{0, W - e};
        if (p.channel) {
            const ON_3dVector D = unit(T * L.r + R * L.z);
            ON_3dVector Dn = unit(ON_CrossProduct(L.s, D));
            if (Dn.z > 0) Dn = -Dn;
            const double f = p.stringerDepth, tf = std::max(0.15 * std::min(e, f), 1e-6);
            const double len = n * T / cosA;
            for (size_t i = 0; i < ys.size(); ++i) {
                // Web outside (left stringer at s = 0, right at s = e), flanges pointing in.
                const bool right = !mono && i == 1;
                std::vector<Pt2> c{{0, 0}, {e, 0}, {e, tf}, {tf, tf}, {tf, f - tf}, {e, f - tf}, {e, f}, {0, f}};
                std::vector<ON_3dPoint> sec;
                const ON_3dPoint top0 = L.at(0, 0, R + (mono ? -d : 0));
                for (const auto& q : c) {
                    const double s = right ? ys[i] + e - q.x : ys[i] + q.x;
                    sec.push_back(top0 + s * L.s + q.y * Dn);
                }
                addPrism(out, sec, len * D);
            }
        } else {
            const auto outline = mono ? stringerOutline(n, R, T, -d, fv, n * R - d) : stringerOutline(n, R, T, 0, fv, n * R);
            for (double y : ys) addPrism(out, side(L, y, outline), e * L.s);
        }
    }
    if (p.rails)
        for (double y : {p.railOffset, W - p.railOffset}) {
            std::vector<ON_3dPoint> pts;
            for (int k = 0; k < n; ++k) pts.push_back(L.at(k * T, y, (k + 1) * R + p.railHeight));
            pts.push_back(L.at(n * T, y, n * R + p.railHeight));
            addRail(out, pts);
        }
}

void buildStairU(SketchModel& out, const ON_3dPoint& base, const ON_3dVector& run, const StairUParams& p)
{
    const Local L = localFrame(base, run);
    const double W = p.width, G = p.gap, R = p.riser, T = p.tread;
    const int n1 = std::max(1, p.risers), n2 = std::max(1, p.risers2);
    StairParams f1 = p;
    f1.risers = n1;
    buildFlight(out, base, L.r, f1, 0);
    const double h1 = n1 * R;
    // The landing across both flights.
    const double ya = p.left ? -(W + G) : 0, yb = p.left ? W : 2 * W + G;
    const bool solid = p.style == StairParams::Style::Solid;
    const double lz = solid ? 0 : h1 - p.slab;
    addBox(out, L.at(n1 * T, ya, lz), W * L.r, (yb - ya) * L.s, (h1 - lz) * L.z);
    // The second flight going back, beside the first.
    StairParams f2 = p;
    f2.risers = n2;
    const double yBase = p.left ? -G : 2 * W + G;  // its left end (its right is -s)
    buildFlight(out, L.at(n1 * T, yBase, h1), -L.r, f2, h1);
}

void buildSpiral(SketchModel& out, const ON_3dPoint& C, const ON_3dVector& start, const SpiralParams& p)
{
    ON_3dVector X0 = start;
    X0.z = 0;
    if (!X0.Unitize()) X0 = ON_3dVector::XAxis;
    const ON_3dVector Y0 = unit(ON_CrossProduct(ON_3dVector::ZAxis, X0));
    const double sg = p.left ? 1 : -1;
    const double A = sg * p.angleDeg * ON_PI / 180;
    const int n = std::max(1, p.risers);
    const double rp = p.pole / 2, ro = rp + p.width;
    auto at = [&](double ang, double r, double z) { return C + r * std::cos(ang) * X0 + r * std::sin(ang) * Y0 + z * ON_3dVector::ZAxis; };
    const int arcSegs = std::max(2, int(std::ceil(std::abs(p.angleDeg) / 7.5)));
    for (int k = 0; k < n; ++k) {
        const double a0 = k * A, a1 = (k + 1) * A, z = (k + 1) * p.riser - p.thickness;
        std::vector<ON_3dPoint> poly;
        for (int i = 0; i <= arcSegs; ++i) poly.push_back(at(a0 + (a1 - a0) * i / arcSegs, ro, z));
        poly.push_back(at(a1, rp, z));
        poly.push_back(at(a0, rp, z));
        addPrism(out, poly, p.thickness * ON_3dVector::ZAxis);
    }
    std::vector<ON_3dPoint> pole;
    for (int i = 0; i < 24; ++i) pole.push_back(at(2 * ON_PI * i / 24, rp, 0));
    addPrism(out, pole, (n * p.riser + p.railHeight) * ON_3dVector::ZAxis);
    if (p.rails) {
        const double rr = ro - p.railOffset;
        std::vector<ON_3dPoint> rail;
        SketchModel t(out.tolerance(), out.angleTolerance());
        for (int k = 0; k < n; ++k) {
            const double am = (k + 0.5) * A, z = (k + 1) * p.riser;
            rail.push_back(at(am, rr, z + p.railHeight));
            t.addEdge(at(am, rr, z), at(am, rr, z + p.railHeight));
        }
        rail.push_back(at(n * A, rr, n * p.riser + p.railHeight));
        t.addPolyline(rail, false);
        out.append(t);
    }
}

void buildEscalator(SketchModel& out, const ON_3dPoint& bottom, const ON_3dVector& run, const EscalatorParams& p)
{
    const Local L = localFrame(bottom, run);
    const double u = p.unit, H = std::max(p.height, 10 * u), W = p.width, b = p.side;
    const int n = std::max(1, int(std::lround(H / (200 * u))));
    const double r = H / n, t = r / std::tan(ON_PI / 6);
    const double Lf = 800 * u, D = 1000 * u, hb = 900 * u, xe = (n - 1) * t + Lf;
    std::vector<Pt2> steps{{-Lf, -D}, {-Lf, 0}, {0, 0}};
    for (int k = 0; k < n; ++k) {
        steps.emplace_back(k * t, (k + 1) * r);
        if (k + 1 < n) steps.emplace_back((k + 1) * t, (k + 1) * r);
    }
    steps.emplace_back(xe, H);
    steps.emplace_back(xe, H - D);
    steps.emplace_back((n - 1) * t, H - D);
    steps.emplace_back(0, -D);
    addPrism(out, side(L, -W / 2, steps), W * L.s);
    const std::vector<Pt2> panel{{-Lf, -D}, {-Lf, hb}, {0, hb}, {(n - 1) * t, H + hb}, {xe, H + hb}, {xe, H - D}, {(n - 1) * t, H - D}, {0, -D}};
    addPrism(out, side(L, -W / 2 - b, panel), b * L.s);
    addPrism(out, side(L, W / 2, panel), b * L.s);
}

// ---------------------------------------------------------------- frames, screens, louvres, grilles

bool buildFrame(SketchModel& out, const SketchModel& m, int f, bool door, const FrameParams& p, std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a face.");
    const auto pts = facePoints(m, f);
    const size_t n = pts.size();
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const double w = p.width, d = p.depth, w2 = std::min(p.width2, p.width), d2 = p.depth2;
    if (w <= m.tolerance() || d <= m.tolerance()) return fail(why, "Width and depth must be more than 0.");
    const double v0 = locStart(p.location, d);
    std::vector<Pt2> prof{{0, v0}, {w, v0}};
    switch (p.style) {
    case FrameStyle::Plain: prof.insert(prof.end(), {{w, v0 + d}, {0, v0 + d}}); break;
    case FrameStyle::Bevel:
        prof.insert(prof.end(), {{w, v0 + d - std::clamp(d2, 0.0, d)}, {w - w2, v0 + d}, {0, v0 + d}});
        break;
    case FrameStyle::Step:
        if (d + d2 <= m.tolerance()) return fail(why, "The step goes back past the frame's depth.");
        prof.insert(prof.end(), {{w, v0 + d + d2}, {w - w2, v0 + d + d2}, {w - w2, v0 + d}, {0, v0 + d}});
        break;
    }
    std::vector<ON_3dPoint> path;
    ON_3dPoint S;
    ON_3dVector I;
    if (!door) {
        path = pts;
        S = 0.5 * (pts[0] + pts[1]);
        I = unit(ON_CrossProduct(N, pts[1] - pts[0]));
    } else {
        size_t lo = 0;
        double best = 1e300;
        for (size_t i = 0; i < n; ++i) {
            const double z = 0.5 * (pts[i].z + pts[(i + 1) % n].z);
            if (z < best - 1e-9) best = z, lo = i;
        }
        for (size_t i = 1; i <= n; ++i) path.push_back(pts[(lo + i) % n]);
        S = path[0];
        I = unit(ON_CrossProduct(N, path[1] - path[0]));
    }
    SketchModel t(m.tolerance(), m.angleTolerance());
    std::vector<ON_3dPoint> sec;
    for (const auto& q : prof) sec.push_back(S + q.x * I + q.y * N);
    t.addPolyline(sec, true);
    int pf = -1;
    for (int g = 0; g < int(t.faces().size()); ++g)
        if (t.faces()[size_t(g)].alive) pf = g;
    if (pf < 0) return fail(why, "The frame's section could not be made.");
    if (!t.followMe(pf, path, !door, why)) return false;
    out.append(t);
    return true;
}

bool buildPanelDivide(SketchModel& out, const SketchModel& m, int f, int rows, int cols, double w2, const FrameParams& p,
                      std::string* why)
{
    ON_3dPoint O;
    ON_3dVector ex, ey;
    double lx, ly;
    if (!rectFrame(m, f, O, ex, ey, lx, ly)) return fail(why, "Panels are divided on a rectangular face.");
    const double w = p.width, d = p.depth;
    if (lx <= 2 * w || ly <= 2 * w) return fail(why, "The frame is wider than the face.");
    if (!buildFrame(out, m, f, false, p, why)) return false;
    rows = std::max(1, rows);
    cols = std::max(1, cols);
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const double v0 = locStart(p.location, d), ix = lx - 2 * w, iy = ly - 2 * w;
    std::vector<double> xs;  // the vertical bars' centres
    for (int c = 1; c < cols; ++c) xs.push_back(w + c * ix / cols);
    for (double x : xs) addBox(out, O + (x - w2 / 2) * ex + w * ey + v0 * N, w2 * ex, iy * ey, d * N);
    std::vector<double> cuts{w};
    for (double x : xs) cuts.push_back(x - w2 / 2), cuts.push_back(x + w2 / 2);
    cuts.push_back(lx - w);
    for (int r = 1; r < rows; ++r) {
        const double y = w + r * iy / rows;
        for (size_t i = 0; i + 1 < cuts.size(); i += 2)
            addBox(out, O + cuts[i] * ex + (y - w2 / 2) * ey + v0 * N, (cuts[i + 1] - cuts[i]) * ex, w2 * ey, d * N);
    }
    return true;
}

int buildScreen(SketchModel& out, const SketchModel& m, int f, double hw, double hh, double cs, double rs, double angleDeg,
                double th, Location loc, std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a face."), 0;
    if (!m.faces()[size_t(f)].holes.empty()) return fail(why, "Pick a face without holes."), 0;
    if (hw <= 0 || hh <= 0 || cs <= 0 || rs <= 0 || th <= 0) return fail(why, "Sizes and spacings must be more than 0."), 0;
    const auto pts = facePoints(m, f);
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const ON_Plane fr = levelFrame(pts[0], N);
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const auto& q : pts) {
        const double x = (q - fr.origin) * fr.xaxis, y = (q - fr.origin) * fr.yaxis;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    const int nx = int(std::floor((x1 - x0) / cs + 1e-9)), ny = int(std::floor((y1 - y0) / rs + 1e-9));
    if (nx < 1 || ny < 1 || nx * ny > 20000) return fail(why, "No hole fits (or far too many); check the spacings."), 0;
    const double sx = x0 + ((x1 - x0) - (nx - 1) * cs) / 2, sy = y0 + ((y1 - y0) - (ny - 1) * rs) / 2;
    const double a = angleDeg * ON_PI / 180, ca = std::cos(a), sa = std::sin(a);
    const ON_3dVector shift = locStart(loc, th) * N;
    std::vector<std::vector<ON_3dPoint>> holes;
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            const double cx = sx + i * cs, cy = sy + j * rs;
            std::vector<ON_3dPoint> h;
            bool inside = true;
            for (const auto& [u, v] : {std::pair{-hw / 2, -hh / 2}, std::pair{hw / 2, -hh / 2}, std::pair{hw / 2, hh / 2}, std::pair{-hw / 2, hh / 2}}) {
                const ON_3dPoint q = P(fr.origin, fr.xaxis, fr.yaxis, cx + u * ca - v * sa, cy + u * sa + v * ca);
                inside = inside && m.pointInFace(f, q) && m.facePlane(f).ClosestPointTo(q).DistanceTo(q) < 1;
                h.push_back(q + shift);
            }
            // Clear of the outline (a corner just on it would touch).
            for (size_t k = 0; inside && k < pts.size(); ++k) {
                const ON_Line l(pts[k], pts[(k + 1) % pts.size()]);
                for (const auto& q : h)
                    if (l.MinimumDistanceTo(q - shift) <= 2 * m.tolerance()) inside = false;
            }
            if (inside) holes.push_back(std::move(h));
        }
    if (!addPrism(out, moved(pts, shift), th * N, holes)) return fail(why, "The screen could not be made."), 0;
    return int(holes.size());
}

int buildLouvres(SketchModel& out, const SketchModel& m, int f, bool vertical, double dep, double th, double spacing,
                 double angleDeg, Location loc, std::string* why)
{
    ON_3dPoint O;
    ON_3dVector ex, ey;
    double lx, ly;
    if (!rectFrame(m, f, O, ex, ey, lx, ly)) return fail(why, "Louvres go on a rectangular face."), 0;
    if (dep <= 0 || th <= 0 || spacing <= 0) return fail(why, "Sizes and spacing must be more than 0."), 0;
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const double vc = locStart(loc, dep) + dep / 2;
    const double a = angleDeg * ON_PI / 180, ca = std::cos(a), sa = std::sin(a);
    // Along: the slats' length; across: where they are spaced.
    const ON_3dVector along = vertical ? ey : ex, across = vertical ? ex : ey;
    const double len = vertical ? ly : lx, span = vertical ? lx : ly;
    // Card 58G (item 16): millimetre spacings on a face kilometres wide (a metre model) ran past 90 s.
    if (std::string many = tooMany(span / spacing, "slats", 1000); !many.empty()) return fail(why, many.c_str()), 0;
    int n = 0;
    for (double c = spacing / 2; c < span - 1e-9 && n < 5000; c += spacing, ++n) {
        std::vector<ON_3dPoint> sec;
        for (const auto& [v, w] : {std::pair{-dep / 2, -th / 2}, std::pair{dep / 2, -th / 2}, std::pair{dep / 2, th / 2}, std::pair{-dep / 2, th / 2}})
            sec.push_back(O + (vc + v * ca - w * sa) * N + (c + v * sa + w * ca) * across);
        addPrism(out, sec, len * along);
    }
    if (!n) fail(why, "No slat fits; check the spacing.");
    return n;
}

int buildGrille(SketchModel& out, const SketchModel& m, int f, bool circular, double bw, double bd, double sp, double spy,
                int spokes, Location loc, std::string* why)
{
    if (!faceOk(m, f)) return fail(why, "Pick a face."), 0;
    if (bw <= 0 || bd <= 0 || sp <= 0) return fail(why, "Sizes and spacing must be more than 0."), 0;
    const ON_3dVector N = m.faces()[size_t(f)].normal;
    const double v0 = locStart(loc, bd);
    if (circular) {
        const auto pts = facePoints(m, f);
        const ON_3dPoint C = m.faceCenter(f);
        double R = 1e300;
        for (size_t i = 0; i < pts.size(); ++i) R = std::min(R, ON_Line(pts[i], pts[(i + 1) % pts.size()]).MinimumDistanceTo(C));
        const ON_Plane fr = levelFrame(C, N);
        int n = 0;
        auto ring = [&](double r) {
            std::vector<ON_3dPoint> c;
            for (int i = 0; i < 48; ++i) c.push_back(C + v0 * N + r * std::cos(2 * ON_PI * i / 48) * fr.xaxis + r * std::sin(2 * ON_PI * i / 48) * fr.yaxis);
            return c;
        };
        for (double r = sp; r + bw / 2 <= R + 1e-9 && n < 1000; r += sp, ++n) {
            const double ri = r - bw / 2;
            if (ri > m.tolerance()) addPrism(out, ring(r + bw / 2), bd * N, {ring(ri)});
            else addPrism(out, ring(r + bw / 2), bd * N);
        }
        for (int k = 0; k < spokes; ++k) {
            const double a = 2 * ON_PI * k / spokes;
            const ON_3dVector dir = std::cos(a) * fr.xaxis + std::sin(a) * fr.yaxis, sideDir = unit(ON_CrossProduct(N, dir));
            addBox(out, C + v0 * N - (bw / 2) * sideDir, R * dir, bw * sideDir, bd * N);
        }
        return n + std::max(0, spokes);
    }
    ON_3dPoint O;
    ON_3dVector ex, ey;
    double lx, ly;
    if (!rectFrame(m, f, O, ex, ey, lx, ly)) return fail(why, "A rectangular grille goes on a rectangular face."), 0;
    if (spy <= 0) spy = sp;
    std::vector<double> xs, ys;
    for (double x = sp; x < lx - 1e-9 && xs.size() < 2000; x += sp) xs.push_back(x);
    for (double y = spy; y < ly - 1e-9 && ys.size() < 2000; y += spy) ys.push_back(y);
    for (double x : xs) addBox(out, O + (x - bw / 2) * ex + v0 * N, bw * ex, ly * ey, bd * N);
    std::vector<double> cuts{0};
    for (double x : xs) cuts.push_back(x - bw / 2), cuts.push_back(x + bw / 2);
    cuts.push_back(lx);
    for (double y : ys)
        for (size_t i = 0; i + 1 < cuts.size(); i += 2)
            addBox(out, O + cuts[i] * ex + (y - bw / 2) * ey + v0 * N, (cuts[i + 1] - cuts[i]) * ex, bw * ey, bd * N);
    if (xs.empty() && ys.empty()) fail(why, "No bar fits; check the spacing.");
    return int(xs.size() + ys.size());
}

// ---------------------------------------------------------------- roofs

int buildRoofFrame(SketchModel& out, const SketchModel& m, int f, double rw, double rd, double rs, bool purlins, double pw,
                   double pd, double ps, int* nPurlins, std::string* why)
{
    if (nPurlins) *nPurlins = 0;
    if (!faceOk(m, f)) return fail(why, "Pick a roof face."), 0;
    if (rw <= 0 || rd <= 0 || rs <= 0 || (purlins && (pw <= 0 || pd <= 0 || ps <= 0)))
        return fail(why, "Sizes and spacings must be more than 0."), 0;
    ON_3dVector N = m.faces()[size_t(f)].normal;
    const ON_Plane fr = levelFrame(m.point(m.faces()[size_t(f)].outer.front()), N);
    const ON_3dVector ex = fr.xaxis, ey = fr.yaxis;  // across the slope, up it
    const auto loops = loopPoints(m, f);
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const auto& q : loops[0]) {
        const double x = (q - fr.origin) * ex, y = (q - fr.origin) * ey;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    const double top = purlins ? -pd : 0;  // rafters below the purlins
    int n = 0;
    for (double x = x0 + rw / 2; x <= x1 - rw / 2 + 1e-9 && n < 2000; x += rs) {
        const auto run = lineInPolygon(loops, fr.origin + x * ex, ey);
        if (run.empty()) continue;
        const double a = run.front().first, b = run.back().second;
        if (b - a <= m.tolerance()) continue;
        addBox(out, fr.origin + (x - rw / 2) * ex + a * ey + (top - rd) * N, rw * ex, (b - a) * ey, rd * N);
        ++n;
    }
    if (purlins) {
        int k = 0;
        for (double y = y0 + pw / 2; y <= y1 - pw / 2 + 1e-9 && k < 2000; y += ps) {
            const auto run = lineInPolygon(loops, fr.origin + y * ey, ex);
            if (run.empty()) continue;
            const double a = run.front().first, b = run.back().second;
            if (b - a <= m.tolerance()) continue;
            addBox(out, fr.origin + a * ex + (y - pw / 2) * ey - pd * N, (b - a) * ex, pw * ey, pd * N);
            ++k;
        }
        if (nPurlins) *nPurlins = k;
    }
    if (!n) fail(why, "No rafter fits on that face.");
    return n;
}

namespace {

bool roofSlope(const SketchModel& m, int f)
{
    if (!faceOk(m, f)) return false;
    const double z = m.faces()[size_t(f)].normal.z;
    return z > 0.05 && z < 0.999;
}
bool roofFlat(const SketchModel& m, int f) { return faceOk(m, f) && m.faces()[size_t(f)].normal.z >= 0.999; }

enum MemberKind { kRidge = 0, kHip = 1, kValley = 2, kCurb = 3 };
// What an edge of a roof face is to the frame.
// rFoot: a free level edge a face rises from, above the eaves but in a gable's plane (a half-hip's small eave over the gable)
enum EdgeRole { rFree = 0, rMember, rSeam, rEave, rVerge, rFoot };

// An edge of the roof where two of its faces meet.
struct RoofMember {
    int kind = kRidge;
    int fa = -1, fb = -1;
    int v0 = -1, v1 = -1;  // its ends' vertices, low end first
    ON_3dPoint p0, p1;
    ON_3dPoint start;               // where the frame starts on it (the wall corner on a hip or valley without tails)
    std::vector<ON_3dPoint> hits;   // where rafters meet it (hips and valleys), the same points from both faces
};

// A face of the roof in its own level frame: x across the slope (level), y up it (a flat face: x along its longest
// edge, y across).
struct RoofFace {
    int f = -1;
    bool flat = false;
    ON_Plane fr;
    ON_3dVector n;
    std::vector<std::vector<int>> loops;          // vertex loops, outer first
    std::vector<std::vector<int>> role, member;   // per edge i of loop k (loops[k][i] to the next)
    std::vector<std::vector<double>> d, c;        // how far the edge moves in (in the face) for the rafters, and where its
                                                  // member's middle line is
    double x0 = 0, x1 = 0;
    std::vector<std::vector<ON_3dPoint>> shrunk, mids;
    struct Line3 {
        ON_3dPoint a, b;  // a rafter's top middle line, low end first
    };
    std::vector<Line3> rafters;
    double X(const ON_3dPoint& p) const { return (p - fr.origin) * fr.xaxis; }
    double Y(const ON_3dPoint& p) const { return (p - fr.origin) * fr.yaxis; }
    ON_3dPoint at(double x, double y) const { return fr.origin + x * fr.xaxis + y * fr.yaxis; }
};

// Where lines a + t u and b + s v (in a plane) cross; false when they run parallel.
bool cross2(double ax, double ay, double ux, double uy, double bx, double by, double vx, double vy, double& x, double& y)
{
    const double d = ux * vy - uy * vx;
    if (std::abs(d) < 1e-12) return false;
    const double t = ((bx - ax) * vy - (by - ay) * vx) / d;
    x = ax + t * ux, y = ay + t * uy;
    return true;
}
ON_3dVector flatV(const ON_3dVector& v) { return ON_3dVector(v.x, v.y, 0); }
ON_3dPoint flatP(const ON_3dPoint& p) { return ON_3dPoint(p.x, p.y, 0); }

// A face's loop with every edge moved in (in the face) by off[i]; corners where the moved edges cross.
std::vector<ON_3dPoint> movedLoop(const SketchModel& m, const RoofFace& F, size_t k, const std::vector<double>& off)
{
    const auto& L = F.loops[k];
    const size_t nv = L.size();
    std::vector<double> ex(nv), ey(nv), ux(nv), uy(nv);
    for (size_t i = 0; i < nv; ++i) {
        const ON_3dPoint a = m.point(L[i]), b = m.point(L[(i + 1) % nv]);
        ex[i] = F.X(a), ey[i] = F.Y(a);
        const ON_3dVector u = unit(b - a);
        ux[i] = u * F.fr.xaxis, uy[i] = u * F.fr.yaxis;
    }
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < nv; ++i) {
        const size_t p = (i + nv - 1) % nv;
        // inward normals: left of the edge in the face's frame (outer loops counterclockwise, holes clockwise)
        const double pxn = -uy[p], pyn = ux[p], ixn = -uy[i], iyn = ux[i];
        double x, y;
        if (!cross2(ex[p] + off[p] * pxn, ey[p] + off[p] * pyn, ux[p], uy[p], ex[i] + off[i] * ixn, ey[i] + off[i] * iyn, ux[i], uy[i], x, y))
            x = ex[i] + off[i] * ixn, y = ey[i] + off[i] * iyn;
        out.push_back(F.at(x, y));
    }
    return out;
}

// Where moved edge i of loop k (moved in by `off`) crosses moved edge j (moved in by `offJ`), in the face.
ON_3dPoint crossMoved(const SketchModel& m, const RoofFace& F, size_t k, size_t i, double off, size_t j, double offJ)
{
    const auto& L = F.loops[k];
    auto line = [&](size_t e, double o, double& px, double& py, double& ux, double& uy) {
        const ON_3dPoint a = m.point(L[e]), b = m.point(L[(e + 1) % L.size()]);
        const ON_3dVector u = unit(b - a);
        ux = u * F.fr.xaxis, uy = u * F.fr.yaxis;
        px = F.X(a) - o * uy, py = F.Y(a) + o * ux;
    };
    double ax, ay, aux, auy, bx, by, bux, buy, x, y;
    line(i, off, ax, ay, aux, auy);
    line(j, offJ, bx, by, bux, buy);
    if (!cross2(ax, ay, aux, auy, bx, by, bux, buy, x, y)) x = bx, y = by;
    return F.at(x, y);
}

}  // namespace

int buildRoofFrameAll(SketchModel& out, const SketchModel& m, int f, const RoofFrameSizes& s, RoofFrameCount* count, std::string* why)
{
    RoofFrameCount c;
    if (count) *count = c;
    if (!faceOk(m, f)) return fail(why, "Pick a roof face."), 0;
    if (s.rw <= 0 || s.rd <= 0 || s.rs <= 0 || (s.purlins && (s.pw <= 0 || s.pd <= 0 || s.ps <= 0)) ||
        (s.members && (s.mw <= 0 || s.md <= 0)) || (s.plate && (s.plw <= 0 || s.pld <= 0)))
        return fail(why, "Sizes and spacings must be more than 0."), 0;
    {
        // Card 58G (item 16): millimetre spacings on a roof kilometres across (a metre model) ran past 90 s.
        ON_BoundingBox box;
        for (const auto& loop : loopPoints(m, f))
            for (const auto& q : loop) box.Set(q, true);
        const double across = box.IsValid() ? box.Diagonal().Length() : 0;
        std::string many = tooMany(across / s.rs, "rafters", 1000);
        if (many.empty() && s.purlins) many = tooMany(across / s.ps, "purlins", 1000);
        if (!many.empty()) return fail(why, many.c_str()), 0;
    }
    const double tol = m.tolerance();
    // The roof: sloped faces joined to the picked one, and the level ones among them.
    std::vector<int> roof{f};
    std::set<int> inRoof{f};
    if (s.whole && (roofSlope(m, f) || roofFlat(m, f)))
        for (size_t k = 0; k < roof.size(); ++k) {
            const int h = roof[k];
            for (const auto& loop : m.faceLoops(h))
                for (size_t i = 0; i < loop.size(); ++i) {
                    const int e = m.findEdge(loop[i], loop[(i + 1) % loop.size()]);
                    if (e < 0) continue;
                    for (int g : m.facesOfEdge(e))
                        if (!inRoof.count(g) && (roofSlope(m, g) || (roofFlat(m, g) && roofSlope(m, h)))) inRoof.insert(g), roof.push_back(g);
                }
        }
    if (!s.whole || (roof.size() == 1 && (freeFace(m, f) || roofFlat(m, f)))) {
        int purl = 0;
        const int n = buildRoofFrame(out, m, f, s.rw, s.rd, s.rs, s.purlins, s.pw, s.pd, s.ps, &purl, why);
        c.rafters = n, c.purlins = purl, c.faces = n ? 1 : 0;
        if (count) *count = c;
        return n;
    }
    // The eave height: the lowest point of the sloped faces.
    double zEave = 1e300;
    for (int g : roof)
        if (roofSlope(m, g))
            for (int v : m.faces()[size_t(g)].outer) zEave = std::min(zEave, m.point(v).z);
    const double ztol = std::max(10 * tol, 1e-9);
    const double o = std::max(0.0, s.overhang);
    const double oCut = s.tails ? 0 : o;  // where the frame stops, in from the eaves
    // Its faces and the members between them.
    std::vector<RoofFace> faces;
    std::vector<RoofMember> members;
    std::map<int, int> memberOfEdge;
    for (int g : roof) {
        RoofFace F;
        F.f = g;
        F.n = unit(m.faces()[size_t(g)].normal);
        F.flat = roofFlat(m, g);
        F.loops = m.faceLoops(g);
        if (F.flat) {
            // x along the longest edge: joists go across the short way
            ON_3dVector best = ON_3dVector::XAxis;
            double len = -1;
            const auto& L = F.loops[0];
            for (size_t i = 0; i < L.size(); ++i) {
                const ON_3dVector e = m.point(L[(i + 1) % L.size()]) - m.point(L[i]);
                if (e.Length() > len) len = e.Length(), best = unit(flatV(e));
            }
            F.fr = ON_Plane(m.point(L[0]), best, ON_CrossProduct(ON_3dVector::ZAxis, best));
            F.n = ON_3dVector::ZAxis;
        } else {
            F.fr = levelFrame(m.point(F.loops[0][0]), F.n);
        }
        F.x0 = 1e300, F.x1 = -1e300;
        for (int v : F.loops[0]) F.x0 = std::min(F.x0, F.X(m.point(v))), F.x1 = std::max(F.x1, F.X(m.point(v)));
        faces.push_back(F);
    }
    auto faceIndex = [&](int g) {
        for (size_t i = 0; i < faces.size(); ++i)
            if (faces[i].f == g) return int(i);
        return 0;
    };
    // Which side of face F's plane face g lies on (its farthest point): < 0 below (the roof turns down over their edge).
    auto sideOf = [&](const RoofFace& F, int g) {
        double best = 0;
        for (int v : m.faces()[size_t(g)].outer) {
            const double dd = (m.point(v) - F.fr.origin) * F.n;
            if (std::abs(dd) > std::abs(best)) best = dd;
        }
        return best;
    };
    for (auto& F : faces) {
        F.role.resize(F.loops.size()), F.member.resize(F.loops.size());
        for (size_t k = 0; k < F.loops.size(); ++k) {
            const auto& L = F.loops[k];
            F.role[k].assign(L.size(), rFree), F.member[k].assign(L.size(), -1);
            for (size_t i = 0; i < L.size(); ++i) {
                const int a = L[i], b = L[(i + 1) % L.size()];
                const ON_3dPoint pa = m.point(a), pb = m.point(b);
                const int e = m.findEdge(a, b);
                int other = -1;
                if (e >= 0)
                    for (int g : m.facesOfEdge(e))
                        if (g != F.f && inRoof.count(g)) other = g;
                if (other >= 0) {
                    const ON_3dVector no = unit(m.faces()[size_t(other)].normal);
                    if (no * F.n > 0 && m.coplanar(F.f, other)) {
                        F.role[k][i] = rSeam;
                        continue;
                    }
                    F.role[k][i] = rMember;
                    auto it = memberOfEdge.find(e);
                    if (it != memberOfEdge.end()) {
                        F.member[k][i] = it->second;
                        continue;
                    }
                    RoofMember M;
                    M.fa = F.f, M.fb = other;
                    M.v0 = a, M.v1 = b;
                    M.p0 = pa, M.p1 = pb;
                    if (M.p0.z > M.p1.z) std::swap(M.p0, M.p1), std::swap(M.v0, M.v1);  // low end first
                    M.start = M.p0;
                    const ON_3dVector dir = unit(M.p1 - M.p0);
                    const bool convex = sideOf(F, other) < 0;
                    if (std::abs(dir.z) < 0.02) {
                        ON_3dVector da = flatV(F.n), db = flatV(no);
                        if (F.flat || no.z >= 0.999 || (da.Unitize() && db.Unitize() && da * db > 0.2)) M.kind = kCurb;
                        else M.kind = convex ? kRidge : kValley;
                    } else {
                        M.kind = convex ? kHip : kValley;
                    }
                    memberOfEdge[e] = int(members.size());
                    F.member[k][i] = int(members.size());
                    members.push_back(M);
                    continue;
                }
                if (F.flat) continue;
                const bool level = std::abs(pa.z - pb.z) <= ztol;
                if (level) {
                    if (std::abs(pa.z - zEave) <= ztol && std::abs(pb.z - zEave) <= ztol) F.role[k][i] = rEave;
                } else {
                    F.role[k][i] = rVerge;
                }
            }
        }
    }
    // The roof's outline: the soffit's edges in plan (the eaves and gables' feet, the overhang out from the walls). A
    // free edge over it is where the frame stops short by the overhang without tails: an eave, a verge rising from the
    // eaves, a half-hip's small eave over its gable, a shed's high side. Without a soffit: the eaves and the verges
    // rising from them.
    std::vector<std::pair<ON_3dPoint, ON_3dVector>> outline;
    for (int g = 0; g < int(m.faces().size()); ++g) {
        if (!faceOk(m, g) || m.faces()[size_t(g)].normal.z > -0.999) continue;
        if (m.point(m.faces()[size_t(g)].outer[0]).z > zEave + ztol) continue;
        for (const auto& loop : m.faceLoops(g))
            for (size_t i = 0; i < loop.size(); ++i) {
                const ON_3dPoint a0 = m.point(loop[i]), b0 = m.point(loop[(i + 1) % loop.size()]);
                if (a0.DistanceTo(b0) > tol) outline.push_back({flatP(a0), unit(flatV(b0 - a0))});
            }
    }
    const bool hasSoffit = !outline.empty();
    auto onOutline = [&](const ON_3dPoint& a0, const ON_3dPoint& b0) {
        if (!hasSoffit) return std::min(a0.z, b0.z) <= zEave + ztol;
        for (const auto& [q, u] : outline)
            if (std::abs(ON_CrossProduct(u, flatP(a0) - q).z) <= 10 * tol && std::abs(ON_CrossProduct(u, flatP(b0) - q).z) <= 10 * tol) return true;
        return false;
    };
    for (auto& F : faces)
        for (size_t k = 0; k < F.loops.size(); ++k)
            for (size_t i = 0; i < F.loops[k].size(); ++i) {
                if (F.role[k][i] != rFree || F.flat || !hasSoffit) continue;
                const ON_3dPoint a0 = m.point(F.loops[k][i]), b0 = m.point(F.loops[k][(i + 1) % F.loops[k].size()]);
                if (std::abs(a0.z - b0.z) <= ztol && onOutline(a0, b0)) F.role[k][i] = rFoot;
            }
    // How far each edge moves in for the rafters (d) and where its member's middle is (c), in the face: a member's half
    // width, a verge's width (past the wall line without tails), the overhang at an eave without tails. Measured level
    // across the edge, so the two faces of a member are cut to its two sides.
    for (auto& F : faces) {
        F.d.resize(F.loops.size()), F.c.resize(F.loops.size());
        for (size_t k = 0; k < F.loops.size(); ++k) {
            const auto& L = F.loops[k];
            F.d[k].assign(L.size(), 0.0), F.c[k].assign(L.size(), 0.0);
            for (size_t i = 0; i < L.size(); ++i) {
                const ON_3dPoint a = m.point(L[i]), b = m.point(L[(i + 1) % L.size()]);
                const ON_3dVector u = unit(b - a);
                const ON_3dVector w = unit(ON_CrossProduct(F.n, u));                    // into the face
                const ON_3dVector side = unit(ON_CrossProduct(ON_3dVector::ZAxis, u));  // level, across the edge
                const double across = std::max(0.2, std::abs(w * side));
                switch (F.role[k][i]) {
                case rMember:
                    if (s.members) F.d[k][i] = (s.mw / 2) / across;
                    break;
                case rEave:
                case rFoot: F.d[k][i] = F.c[k][i] = oCut / across; break;
                case rVerge: {
                    const bool fromEave = onOutline(a, b);
                    const double in = (fromEave ? oCut : 0) / across, wide = s.rw / across;
                    F.d[k][i] = in + wide, F.c[k][i] = in + wide / 2;
                    break;
                }
                default: break;
                }
            }
            F.shrunk.push_back(movedLoop(m, F, k, F.d[k]));
            F.mids.push_back(movedLoop(m, F, k, F.c[k]));
        }
    }
    // The eave edge of face g ending at vertex v (its plan line and the plan direction into the roof), if it has one.
    struct PlanLine {
        ON_3dPoint a;
        ON_3dVector u, in;
    };
    auto eaveAt = [&](int g, int v, PlanLine& pl) {
        const RoofFace& F = faces[size_t(faceIndex(g))];
        for (size_t k = 0; k < F.loops.size(); ++k) {
            const auto& L = F.loops[k];
            for (size_t i = 0; i < L.size(); ++i) {
                if (F.role[k][i] != rEave) continue;
                const int a = L[i], b = L[(i + 1) % L.size()];
                if (a != v && b != v) continue;
                pl.a = flatP(m.point(a));
                pl.u = unit(flatV(m.point(b) - m.point(a)));
                pl.in = unit(flatV(ON_CrossProduct(F.n, m.point(b) - m.point(a))));
                return true;
            }
        }
        return false;
    };
    // A level edge of face g at vertex v that the face rises from (an eave, a curb below it, a free foot such as a
    // half-hip's small eave), and how far in from it (level) a member there stops: the overhang without tails at an eave,
    // half the curb's width at a curb.
    auto footAt = [&](int g, int v, PlanLine& pl, double& off) {
        const RoofFace& F = faces[size_t(faceIndex(g))];
        // (a level foot first; else a verge over the outline: a half-hip's small hip ends on the gable's verge)
        for (int pass = 0; pass < 2; ++pass)
        for (size_t k = 0; k < F.loops.size(); ++k) {
            const auto& L = F.loops[k];
            for (size_t i = 0; i < L.size(); ++i) {
                const int a = L[i], b = L[(i + 1) % L.size()];
                if (a != v && b != v) continue;
                const int role = F.role[k][i];
                const ON_3dVector u = m.point(b) - m.point(a);
                if (pass == 1) {
                    if (role != rVerge || !onOutline(m.point(a), m.point(b))) continue;
                    off = oCut;
                    pl.a = flatP(m.point(a));
                    pl.u = unit(flatV(u));
                    pl.in = unit(flatV(ON_CrossProduct(F.n, u)));
                    return true;
                }
                if (role == rSeam || role == rVerge) continue;
                if (std::abs(u.z) > ztol || ON_CrossProduct(F.n, u).z <= 0) continue;
                if (role == rMember && members[size_t(F.member[k][i])].kind != kCurb) continue;
                off = role == rEave || role == rFoot ? oCut : role == rMember && s.members ? s.mw / 2 : 0;
                pl.a = flatP(m.point(a));
                pl.u = unit(flatV(u));
                pl.in = unit(flatV(ON_CrossProduct(F.n, u)));
                return true;
            }
        }
        return false;
    };
    // Whether a plan point lies on face g (on its plane, within its loops).
    auto onFace = [&](int g, const ON_3dPoint& q) {
        const ON_3dVector n = m.faces()[size_t(g)].normal;
        const ON_3dPoint o0 = m.point(m.faces()[size_t(g)].outer[0]);
        if (std::abs(n.z) < 1e-9) return false;
        const double z = o0.z - (n.x * (q.x - o0.x) + n.y * (q.y - o0.y)) / n.z;
        return m.pointInFace(g, ON_3dPoint(q.x, q.y, z));
    };
    // A sloped free edge (verge) of face g ending at vertex v, whose overhang the frame stops short of.
    auto vergeAt = [&](int g, int v, PlanLine& pl) {
        const RoofFace& F = faces[size_t(faceIndex(g))];
        for (size_t k = 0; k < F.loops.size(); ++k) {
            const auto& L = F.loops[k];
            for (size_t i = 0; i < L.size(); ++i) {
                if (F.role[k][i] != rVerge) continue;
                const int a = L[i], b = L[(i + 1) % L.size()];
                if (a != v && b != v) continue;
                if (!onOutline(m.point(a), m.point(b))) continue;
                pl.a = flatP(m.point(a));
                pl.u = unit(flatV(m.point(b) - m.point(a)));
                pl.in = unit(flatV(ON_CrossProduct(F.n, m.point(b) - m.point(a))));
                return true;
            }
        }
        return false;
    };
    // Where a hip or valley starts: at the wall corner without tails (the eaves of both faces moved in by the overhang).
    for (auto& M : members) {
        if (M.kind != kHip && M.kind != kValley) continue;
        PlanLine ea, eb;
        if (oCut <= tol || !eaveAt(M.fa, M.v0, ea) || !eaveAt(M.fb, M.v0, eb)) continue;
        const ON_3dVector h = unit(flatV(M.p1 - M.p0));
        const double lp = flatV(M.p1 - M.p0).Length();
        const double ha = h * ea.in, hb = h * eb.in;
        if (ha < 0.05 || hb < 0.05) continue;
        const double t = 0.5 * (oCut / ha + oCut / hb);
        if (t >= 0.9 * lp) continue;
        M.start = M.p0 + (t / lp) * (M.p1 - M.p0);
    }
    // Where rafters meet each hip and valley: every Spacing across the face with the longer eave (the lead), measured
    // from the member's start; the other face takes the same points.
    for (auto& M : members) {
        if (M.kind != kHip && M.kind != kValley) continue;
        const RoofFace& A = faces[size_t(faceIndex(M.fa))];
        const RoofFace& B = faces[size_t(faceIndex(M.fb))];
        const RoofFace& L = (B.x1 - B.x0 > A.x1 - A.x0 + tol) ? B : A;
        const double xl = L.X(M.start), xh = L.X(M.p1), span = std::abs(xh - xl);
        if (span < s.rw) continue;
        for (int k = 1; k * s.rs < span - s.rw * 0.5 && k < 2000; ++k) M.hits.push_back(M.start + (k * s.rs / span) * (M.p1 - M.start));
    }
    const double top = s.purlins ? -s.pd : 0;  // rafters below the purlins
    const double mw = s.mw, md = std::max(s.md, s.rd);
    // Rafter lines on a face: the points on its hips and valleys, its ends (a member or verge standing there bounds it,
    // else a rafter Width/2 in), `extra` ones (across a ridge from the other face's), and even spacing (no more than
    // Spacing) between them.
    auto positionsOf = [&](const RoofFace& F, const std::vector<double>& extra) {
        auto touchesMember = [&](double x) {
            for (size_t k = 0; k < F.loops.size(); ++k)
                for (size_t i = 0; i < F.loops[k].size(); ++i) {
                    const int mi = F.member[k][i];
                    if (mi < 0 || (members[size_t(mi)].kind != kHip && members[size_t(mi)].kind != kValley)) continue;
                    const double xa = F.X(m.point(F.loops[k][i])), xb = F.X(m.point(F.loops[k][(i + 1) % F.loops[k].size()]));
                    if (std::abs(xa - x) < 10 * tol || std::abs(xb - x) < 10 * tol) return true;
                }
            return false;
        };
        double sx0 = 1e300, sx1 = -1e300, bx0 = 1e300, bx1 = -1e300;
        for (const auto& p : F.shrunk[0]) sx0 = std::min(sx0, F.X(p)), sx1 = std::max(sx1, F.X(p));
        for (const auto& p : F.mids[0]) bx0 = std::min(bx0, F.X(p)), bx1 = std::max(bx1, F.X(p));
        std::vector<std::pair<double, bool>> at;  // x, a rafter there (false: only a bound)
        if (touchesMember(F.x0)) at.emplace_back(F.x0, false);
        else if (sx0 - bx0 > tol) at.emplace_back(bx0, false);
        else at.emplace_back(sx0 + s.rw / 2, true);
        if (touchesMember(F.x1)) at.emplace_back(F.x1, false);
        else if (bx1 - sx1 > tol) at.emplace_back(bx1, false);
        else at.emplace_back(sx1 - s.rw / 2, true);
        for (size_t k = 0; k < F.loops.size(); ++k)
            for (size_t i = 0; i < F.loops[k].size(); ++i) {
                if (F.member[k][i] < 0) continue;
                for (const auto& p : members[size_t(F.member[k][i])].hits) {
                    const double x = F.X(p);
                    if (x > F.x0 + s.rw / 2 - tol && x < F.x1 - s.rw / 2 + tol) at.emplace_back(x, true);
                }
            }
        for (double x : extra)
            if (x > F.x0 + s.rw / 2 - tol && x < F.x1 - s.rw / 2 + tol) at.emplace_back(x, true);
        std::sort(at.begin(), at.end());
        std::vector<std::pair<double, bool>> kept;
        for (const auto& q : at) {
            if (!kept.empty() && q.first - kept.back().first < s.rw * 1.5) {
                if (q.second && !kept.back().second) kept.back() = q;
                continue;
            }
            kept.push_back(q);
        }
        std::vector<double> xs;
        for (size_t i = 0; i < kept.size(); ++i) {
            if (kept[i].second) xs.push_back(kept[i].first);
            if (i + 1 == kept.size()) break;
            const double a = kept[i].first, b = kept[i + 1].first;
            const int n = int(std::ceil((b - a) / s.rs - 1e-6));
            for (int k = 1; k < n && xs.size() < 4000; ++k) xs.push_back(a + k * (b - a) / n);
        }
        return xs;
    };
    std::vector<std::vector<double>> xsOf;
    for (const auto& F : faces) xsOf.push_back(positionsOf(F, {}));
    // Across a ridge the face with the shorter run takes the other's rafter lines too, so rafters stand opposite each
    // other (ties join them).
    {
        std::vector<std::vector<double>> extra(faces.size());
        for (const auto& M : members) {
            if (M.kind != kRidge) continue;
            const size_t ia = size_t(faceIndex(M.fa)), ib = size_t(faceIndex(M.fb));
            const RoofFace& A = faces[ia];
            const RoofFace& B = faces[ib];
            if (A.flat || B.flat) continue;
            const bool aLeads = A.x1 - A.x0 >= B.x1 - B.x0 - tol;
            const RoofFace& L = aLeads ? A : B;
            const RoofFace& O = aLeads ? B : A;
            for (double x : xsOf[aLeads ? ia : ib]) extra[aLeads ? ib : ia].push_back(O.X(L.at(x, 0)));
        }
        for (size_t i = 0; i < faces.size(); ++i)
            if (!extra[i].empty()) xsOf[i] = positionsOf(faces[i], extra[i]);
    }
    for (auto& F : faces) {
        std::vector<std::vector<ON_3dPoint>> loops = F.shrunk;
        // Moved in so far it turned over (a mansard's lower slope all out in the overhang): nothing on this face.
        auto area2 = [&](const std::vector<ON_3dPoint>& l) {
            double a = 0;
            for (size_t i = 0; i < l.size(); ++i) {
                const ON_3dPoint& p = l[i];
                const ON_3dPoint& q = l[(i + 1) % l.size()];
                a += F.X(p) * F.Y(q) - F.X(q) * F.Y(p);
            }
            return a;
        };
        {
            std::vector<ON_3dPoint> orig;
            for (int v : F.loops[0]) orig.push_back(m.point(v));
            if (area2(F.shrunk[0]) <= 1e-9 * std::abs(area2(orig))) continue;
        }
        const std::vector<double>& xs = xsOf[size_t(&F - faces.data())];
        // Each rafter: its top in the face (or under the purlins), sides level-across and plumb, ends plumb, cut to
        // the shrunk face on both sides (so it meets a hip or valley on the slant).
        const ON_3dVector down = -ON_3dVector::ZAxis * (s.rd / F.n.z);
        const ON_3dVector lift = top * F.n;
        int made = 0;
        for (double x : xs) {
            const auto mid = lineInPolygon(loops, F.at(x, 0), F.fr.yaxis);
            const auto left = lineInPolygon(loops, F.at(x - s.rw / 2, 0), F.fr.yaxis);
            const auto right = lineInPolygon(loops, F.at(x + s.rw / 2, 0), F.fr.yaxis);
            auto runAt = [](const std::vector<std::pair<double, double>>& runs, double y, std::pair<double, double>& r) {
                for (const auto& q : runs)
                    if (q.first <= y + 1e-9 && y <= q.second + 1e-9) return r = q, true;
                return false;
            };
            for (const auto& [a, b] : mid) {
                if (b - a <= tol) continue;
                std::pair<double, double> L, R;
                if (!runAt(left, (a + b) / 2, L) || !runAt(right, (a + b) / 2, R)) continue;
                if (L.second - L.first <= tol || R.second - R.first <= tol) continue;
                std::vector<ON_3dPoint> base{F.at(x - s.rw / 2, L.first) + lift, F.at(x + s.rw / 2, R.first) + lift,
                                             F.at(x + s.rw / 2, R.second) + lift, F.at(x - s.rw / 2, L.second) + lift};
                if (!addPrism(out, base, down)) continue;
                ++made;
                ++(F.flat ? c.joists : c.rafters);
                F.rafters.push_back({F.at(x, (L.first + R.first) / 2) + lift, F.at(x, (L.second + R.second) / 2) + lift});
            }
        }
        // Verge rafters: laid inside each sloped free edge, from the eave (or wall line) to the member above.
        for (size_t k = 0; k < F.loops.size(); ++k) {
            const size_t n = F.loops[k].size();
            for (size_t i = 0; i < n; ++i) {
                if (F.role[k][i] != rVerge) continue;
                const size_t p = (i + n - 1) % n, q = (i + 1) % n;
                const double outer = F.d[k][i] - (F.d[k][i] - F.c[k][i]) * 2;  // its outer side (the wall line or the edge)
                std::vector<ON_3dPoint> base{crossMoved(m, F, k, i, outer, p, F.d[k][p]), crossMoved(m, F, k, i, outer, q, F.d[k][q]),
                                             crossMoved(m, F, k, i, F.d[k][i], q, F.d[k][q]), crossMoved(m, F, k, i, F.d[k][i], p, F.d[k][p])};
                for (auto& b : base) b = b + lift;
                if (addPrism(out, base, down)) ++c.verges, ++made;
            }
        }
        if (made) ++c.faces;
        if (s.purlins && !F.flat) {
            double y0 = 1e300, y1 = -1e300;
            for (const auto& p : F.shrunk[0]) y0 = std::min(y0, F.Y(p)), y1 = std::max(y1, F.Y(p));
            for (double y = y0 + s.pw / 2; y <= y1 - s.pw / 2 + 1e-9 && c.purlins < 4000; y += s.ps) {
                for (const auto& [a, b] : lineInPolygon(loops, F.at(0, y), F.fr.xaxis)) {
                    if (b - a <= tol) continue;
                    if (addBox(out, F.at(a, y - s.pw / 2), (b - a) * F.fr.xaxis, s.pw * F.fr.yaxis, -s.pd * F.n)) ++c.purlins;
                }
            }
        }
    }
    // The members: level across, plumb sides, their top on the edge, dropped until their top corners are in the roof.
    // A hip's or valley's low end at the eaves is cut to the two faces' eave lines (the wall lines without tails); a
    // member running out over a gable's overhang stops at the gable's wall line without tails.
    if (s.members)
        for (const auto& M : members) {
            const ON_3dVector u = M.p1 - M.p0;
            const ON_3dVector h = unit(flatV(u));
            const double lp = flatV(u).Length();
            if (lp <= tol) continue;
            const double slope = (M.p1.z - M.p0.z) / lp;
            const ON_3dVector side = unit(ON_CrossProduct(ON_3dVector::ZAxis, h));
            const ON_3dVector na = unit(m.faces()[size_t(M.fa)].normal), nb = unit(m.faces()[size_t(M.fb)].normal);
            // which side of the edge each face lies on (level, across)
            auto sideSign = [&](int g) {
                double best = 0;
                for (int v : m.faces()[size_t(g)].outer) {
                    const double dd = flatV(m.point(v) - M.p0) * side;
                    if (std::abs(dd) > std::abs(best)) best = dd;
                }
                return best >= 0 ? 1.0 : -1.0;
            };
            const double sa = sideSign(M.fa), sb = sideSign(M.fb);
            double drop = 0;
            for (int which = 0; which < 2; ++which) {
                const ON_3dVector n = which ? nb : na;
                const ON_3dVector q = (which ? sb : sa) * (mw / 2) * side;
                const double dz = -(n.x * q.x + n.y * q.y) / n.z;  // the roof plane's height there, against the edge's
                drop = std::max(drop, -dz);
            }
            ON_3dVector nbis = na + nb;
            nbis = unit(nbis);
            const ON_3dVector shift = top * nbis - drop * ON_3dVector::ZAxis;
            // A point on the member's top at plan position q (its height from the edge's slope).
            auto onTop = [&](const ON_3dPoint& q) {
                const double t = flatV(q - M.p0) * h;
                return ON_3dPoint(q.x, q.y, M.p0.z + t * slope) + shift;
            };
            double t0 = 0, t1 = lp;  // its ends along the plan, from p0
            std::vector<ON_3dPoint> low;  // the low end's points (from face a's side to face b's)
            PlanLine ea, eb;
            double oa = 0, ob = 0;
            if ((M.kind == kHip || M.kind == kValley) && footAt(M.fa, M.v0, ea, oa) && footAt(M.fb, M.v0, eb, ob)) {
                const double ha = h * ea.in, hb = h * eb.in;
                if (std::abs(ha) > 0.05 && std::abs(hb) > 0.05) {
                    const ON_3dPoint P0 = flatP(M.p0);
                    const ON_3dPoint ca = P0 + sa * (mw / 2) * side, cb = P0 + sb * (mw / 2) * side;
                    const double ta = (oa - (ca - ea.a) * ea.in) / ha, tb = (ob - (cb - eb.a) * eb.in) / hb;
                    const double tc = 0.5 * ((oa - (P0 - ea.a) * ea.in) / ha + (ob - (P0 - eb.a) * eb.in) / hb);
                    if (tc >= lp - tol) continue;  // all of it out in the overhang, past the wall line
                    if (std::max({ta, tb, tc}) < 0.8 * lp)
                        low = {onTop(ca + ta * h), onTop(P0 + tc * h), onTop(cb + tb * h)};
                }
            }
            bool cut[2] = {false, false};  // an end cut along a gable's wall line (not square)
            ON_3dPoint cutAt[2];
            ON_3dVector cutIn[2];
            if (!s.tails && o > tol)
                for (int end = (low.size() == 3 ? 1 : 0); end < 2; ++end) {
                    const int v = end ? M.v1 : M.v0;
                    PlanLine vl;
                    if (!vergeAt(M.fa, v, vl) && !vergeAt(M.fb, v, vl)) continue;
                    // the gable's wall line: the verge's plan line moved in by the overhang
                    const double hv = h * vl.in;
                    if (std::abs(hv) < 0.05) continue;
                    const double t = ((vl.a + o * vl.in) - flatP(M.p0)) * vl.in / hv;
                    if (end ? t < t1 : t > t0) {
                        (end ? t1 : t0) = t;
                        cut[end] = true, cutAt[end] = vl.a + o * vl.in, cutIn[end] = vl.in;
                    }
                }
            // A hip's or valley's other ends: pulled back along it until both top corners are on their faces (where
            // it meets a ridge, another hip, or a valley at a junction of several faces).
            if (M.kind == kHip || M.kind == kValley)
                for (int end = (low.size() == 3 ? 1 : 0); end < 2; ++end) {
                    for (int step = 0; step <= 40; ++step) {
                        const double back = step * mw / 8;
                        const double t = end ? t1 - back : t0 + back;
                        const ON_3dPoint q = flatP(M.p0) + t * h;
                        if (onFace(M.fa, q + sa * (mw / 2) * side) && onFace(M.fb, q + sb * (mw / 2) * side)) {
                            (end ? t1 : t0) = t;
                            if (step) cut[end] = false;
                            break;
                        }
                    }
                }
            if (t1 - t0 <= tol) continue;
            // a top corner at an end, on side sg: square at t, or along the gable's wall line when cut there
            auto corner = [&](int end, double sg) {
                const ON_3dPoint c0 = flatP(M.p0) + sg * (mw / 2) * side;
                double t = end ? t1 : t0;
                if (cut[end]) {
                    const double tc = (cutAt[end] - c0) * cutIn[end] / (h * cutIn[end]);
                    if (tc > 0 && tc < lp && std::abs(tc - t) < mw) t = tc;
                }
                return onTop(c0 + t * h);
            };
            std::vector<ON_3dPoint> base;
            if (low.size() == 3) {
                base = low;
                base.push_back(corner(1, sb));
                base.push_back(corner(1, sa));
            } else {
                base = {corner(0, -1), corner(1, -1), corner(1, 1), corner(0, 1)};
            }
            if (!addPrism(out, base, -md * ON_3dVector::ZAxis)) continue;
            (M.kind == kRidge ? c.ridges : M.kind == kHip ? c.hips : M.kind == kValley ? c.valleys : c.curbs)++;
        }
    // Wall plates: inside each eave's wall line, under the rafters' feet, mitred where two eaves meet, stopping at a
    // gable's wall line.
    if (s.plate) {
        struct Seg {
            int va, vb;
            ON_3dPoint a, b;  // plan
            ON_3dVector u, in;
            double z;         // the plate's top
        };
        std::vector<Seg> segs;
        for (const auto& F : faces) {
            if (F.flat) continue;
            const double tanp = std::sqrt(F.n.x * F.n.x + F.n.y * F.n.y) / F.n.z;
            const double zTop = zEave + o * tanp + (top - s.rd) / F.n.z;
            for (size_t k = 0; k < F.loops.size(); ++k)
                for (size_t i = 0; i < F.loops[k].size(); ++i) {
                    if (F.role[k][i] != rEave) continue;
                    const int va = F.loops[k][i], vb = F.loops[k][(i + 1) % F.loops[k].size()];
                    Seg sg{va, vb, flatP(m.point(va)), flatP(m.point(vb)), unit(flatV(m.point(vb) - m.point(va))),
                           unit(flatV(ON_CrossProduct(F.n, m.point(vb) - m.point(va)))), zTop};
                    segs.push_back(sg);
                }
        }
        auto lineX = [](const ON_3dPoint& p, const ON_3dVector& u, const ON_3dPoint& q, const ON_3dVector& v, ON_3dPoint& r) {
            double x, y;
            if (!cross2(p.x, p.y, u.x, u.y, q.x, q.y, v.x, v.y, x, y)) return false;
            r = ON_3dPoint(x, y, 0);
            return true;
        };
        for (const auto& S : segs) {
            ON_3dPoint oa = S.a + o * S.in, ob = S.b + o * S.in, ia = S.a + (o + s.plw) * S.in, ib = S.b + (o + s.plw) * S.in;
            for (int end = 0; end < 2; ++end) {
                const int v = end ? S.vb : S.va;
                const Seg* nb = nullptr;
                for (const auto& T : segs)
                    if (&T != &S && (end ? T.va == v : T.vb == v)) nb = &T;
                ON_3dPoint& op = end ? ob : oa;
                ON_3dPoint& ip = end ? ib : ia;
                ON_3dPoint r;
                if (nb) {
                    if (lineX(op, S.u, (end ? nb->a : nb->b) + o * nb->in, nb->u, r)) op = r;
                    if (lineX(ip, S.u, (end ? nb->a : nb->b) + (o + s.plw) * nb->in, nb->u, r)) ip = r;
                } else {
                    const double back = end ? -o : o;  // to the gable's wall line
                    op = op + back * S.u, ip = ip + back * S.u;
                }
            }
            if ((ob - oa) * S.u <= tol || (ib - ia) * S.u <= tol) continue;
            const ON_3dVector up(0, 0, S.z);
            if (addPrism(out, {oa + up, ob + up, ib + up, ia + up}, -s.pld * ON_3dVector::ZAxis)) ++c.plates;
        }
    }
    // Ties: level across each pair of opposite rafters on the two faces of a ridge, at tieShare of their rise; their
    // ends where the rafters' top reaches that height, so they stay inside the rafters.
    if (s.ties)
        for (const auto& M : members) {
            if (M.kind != kRidge) continue;
            const RoofFace& A = faces[size_t(faceIndex(M.fa))];
            const RoofFace& B = faces[size_t(faceIndex(M.fb))];
            if (A.flat || B.flat) continue;
            std::set<size_t> used;
            for (const auto& ra : A.rafters) {
                const ON_3dVector da = unit(flatV(ra.b - ra.a));
                for (size_t j = 0; j < B.rafters.size(); ++j) {
                    if (used.count(j)) continue;
                    const auto& rb = B.rafters[j];
                    const ON_3dVector db = unit(flatV(rb.b - rb.a));
                    if (da * db > -0.999) continue;
                    const ON_3dVector off = flatV(rb.a - ra.a);
                    if (std::abs(ON_CrossProduct(da, off).z) > s.rw / 4) continue;
                    // the two must reach the ridge's line from either side
                    const double zlow = std::max(ra.a.z, rb.a.z), zhigh = std::min(ra.b.z, rb.b.z);
                    if (zhigh - zlow <= s.rd) continue;
                    const double zt = zlow + std::clamp(s.tieShare, 0.0, 1.0) * (zhigh - zlow);
                    const ON_3dPoint pa = ra.a + ((zt - ra.a.z) / (ra.b.z - ra.a.z)) * (ra.b - ra.a);
                    const ON_3dPoint pb = rb.a + ((zt - rb.a.z) / (rb.b.z - rb.a.z)) * (rb.b - rb.a);
                    const ON_3dVector along = flatV(pb - pa);
                    if (along.Length() <= s.rw) continue;
                    const ON_3dVector w = (s.rw / 2) * unit(ON_CrossProduct(ON_3dVector::ZAxis, along));
                    const ON_3dPoint a(pa.x, pa.y, zt), b(pb.x, pb.y, zt);
                    if (addPrism(out, {a - w, b - w, b + w, a + w}, -s.rd * ON_3dVector::ZAxis)) ++c.ties;
                    used.insert(j);
                    break;
                }
            }
        }
    if (count) *count = c;
    if (!c.rafters && !c.joists) fail(why, "No rafter fits on that roof.");
    return c.rafters + c.joists;
}

// ---------------------------------------------------------------- SketchRoof (card 75E)

namespace {

arch::roof::Type archRoofType(RoofType t)
{
    switch (t) {
    case RoofType::Hip: return arch::roof::Type::Hip;
    case RoofType::Gable: return arch::roof::Type::Gable;
    case RoofType::Shed: return arch::roof::Type::Shed;
    case RoofType::HipAndGable: return arch::roof::Type::HipAndGable;
    case RoofType::HalfHip: return arch::roof::Type::HalfHip;
    case RoofType::FlatTop: return arch::roof::Type::FlatTop;
    case RoofType::Mansard: return arch::roof::Type::Mansard;
    }
    return arch::roof::Type::Hip;
}

std::vector<std::vector<ON_2dPoint>> planLoops(const std::vector<std::vector<ON_3dPoint>>& loops)
{
    std::vector<std::vector<ON_2dPoint>> out;
    for (const auto& l : loops) {
        out.emplace_back();
        for (const auto& p : l) out.back().push_back(ON_2dPoint(p.x, p.y));
    }
    return out;
}

}  // namespace

std::vector<std::vector<ON_3dPoint>> straightRunsJoined(const std::vector<std::vector<ON_3dPoint>>& loops, double tol)
{
    std::vector<std::vector<ON_3dPoint>> out;
    for (const auto& l0 : loops) {
        std::vector<ON_3dPoint> l;
        for (const auto& p : l0)
            if (l.empty() || l.back().DistanceTo(p) > tol) l.push_back(p);
        while (l.size() > 1 && l.front().DistanceTo(l.back()) <= tol) l.pop_back();
        for (bool again = true; again && l.size() > 3;) {
            again = false;
            for (size_t i = 0; i < l.size() && l.size() > 3; ++i) {
                const ON_3dPoint& a = l[(i + l.size() - 1) % l.size()];
                const ON_3dPoint& b = l[i];
                const ON_3dPoint& c = l[(i + 1) % l.size()];
                const ON_Line ac(a, c);
                double t = 0;
                ac.ClosestPointTo(b, &t);
                if (t > 0 && t < 1 && ac.PointAt(t).DistanceTo(b) <= tol) {
                    l.erase(l.begin() + long(i));
                    again = true;
                    break;
                }
            }
        }
        if (l.size() >= 3) out.push_back(l);
    }
    return out;
}

bool roofLoops(const SketchModel& m, int f, std::vector<std::vector<ON_3dPoint>>& loops, std::string* why)
{
    loops.clear();
    if (!faceOk(m, f) || std::abs(m.faces()[size_t(f)].normal.z) < 0.999) return fail(why, "Pick a level face (or a closed level loop of lines).");
    loops = straightRunsJoined(loopPoints(m, f), m.tolerance());
    if (loops.empty()) return fail(why, "That face has no outline.");
    return true;
}

bool roofTypeHasGables(RoofType t) { return t == RoofType::Gable || t == RoofType::HipAndGable || t == RoofType::HalfHip; }

std::vector<int> roofAutoGables(const std::vector<std::vector<ON_3dPoint>>& loops) { return arch::roof::autoGables(planLoops(loops)); }

bool buildRoof(SketchModel& out, const std::vector<std::vector<ON_3dPoint>>& loops, const RoofSpec& p, RoofMade* made, std::string* why)
{
    if (made) *made = RoofMade{};
    const double tol = out.tolerance();
    if (loops.empty() || loops[0].size() < 3) return fail(why, "The outline needs three or more points.");
    const double z = loops[0][0].z;
    for (const auto& l : loops)
        for (const auto& q : l)
            if (std::abs(q.z - z) > 10 * tol) return fail(why, "The outline must be level.");
    if (p.pitch <= 0 || p.pitch >= 89 || (p.type == RoofType::Mansard && (p.lowerPitch <= 0 || p.lowerPitch >= 89)))
        return fail(why, "The pitch must be between 0 and 89 degrees.");
    if (p.overhang < 0 || p.fascia < 0 || p.ridgeLimit < 0) return fail(why, "Overhang, fascia and ridge limit cannot be below 0.");
    arch::roof::Params rp;
    rp.type = archRoofType(p.type);
    rp.pitch = p.pitch, rp.lowerPitch = p.lowerPitch, rp.overhang = p.overhang, rp.fascia = p.fascia, rp.ridgeLimit = p.ridgeLimit;
    rp.wallTop = z;
    rp.gableEdges = p.gables;
    rp.autoGables = p.autoGables;
    const auto R = arch::roof::build(planLoops(loops), rp, tol);
    if (!R.ok) {
        if (why) *why = "No roof on that outline: " + R.why + ".";
        return false;
    }
    SketchModel t(tol, out.angleTolerance());
    for (const auto& F : R.faces) t.addFaceRaw(F.outer, F.holes, F.normal);
    // Neighbours in one plane joined (a hip-and-gable's two parts of one slope, an eave's fascia pieces).
    for (int guard = 0; guard < 1000; ++guard) {
        bool merged = false;
        for (int e = 0; e < int(t.edges().size()) && !merged; ++e) {
            if (!t.edges()[size_t(e)].alive) continue;
            const auto fs = t.facesOfEdge(e);
            if (fs.size() != 2 || t.faces()[size_t(fs[0])].normal * t.faces()[size_t(fs[1])].normal < 0 || !t.coplanar(fs[0], fs[1])) continue;
            merged = t.deleteEdge(e);
        }
        if (!merged) break;
    }
    if (made) {
        for (const auto& F : t.faces()) {
            if (!F.alive) continue;
            ++made->faces;
            if (F.normal.z >= 0.999) ++made->flats;
            else if (F.normal.z > 0.05) ++made->slopes;
        }
        for (const auto& F : R.faces)
            if (F.kind == arch::roof::FaceKind::Gable) ++made->gables;
        made->gableEdges = R.gableEdges;
        made->eaveZ = R.eaveZ, made->topZ = R.topZ;
        made->warnings = R.warnings;
    }
    out.append(t);
    return true;
}

bool buildHipRoof(SketchModel& out, const SketchModel& m, int f, double pitchDeg, double overhang, std::string* why)
{
    std::vector<std::vector<ON_3dPoint>> loops;
    if (!roofLoops(m, f, loops, why)) return false;
    RoofSpec p;
    p.type = RoofType::Hip;
    p.pitch = pitchDeg, p.overhang = overhang;
    return buildRoof(out, loops, p, nullptr, why);
}

}  // namespace dn::s1001
