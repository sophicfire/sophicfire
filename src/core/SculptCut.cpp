// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptCut (core/SculptCut.h; docs/commands/sculpt_ai.md, card SCULPT-AI-H).
//
// The cutting surface is a function of place: below zero on one side, above on the other, zero on the surface (a plane:
// the height over it; a curve drawn out along a direction: the distance from the curve seen along that direction, with a
// sign for the side). Every side of the mesh whose two ends have different signs gets a point where the function is zero
// and the faces on it are cut to that point (Sculpt's own sculptCutEdges), so afterwards every face lies wholly on one
// side; the faces on the other side go, and the open rim that is left is closed with triangles made in the surface's own
// two directions (a plane's two axes; along the curve and along the direction).

#include "core/SculptCut.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/Measure.h"
#include "core/Sculpt.h"
#include "core/SculptLevels.h"

namespace dn {

namespace {

int corners(const std::array<int, 4>& F) { return F[0] < 0 ? 0 : (F[3] < 0 || F[3] == F[2]) ? 3 : 4; }
std::uint64_t pairKey(int a, int b) { return (std::uint64_t(std::uint32_t(std::min(a, b))) << 32) | std::uint32_t(std::max(a, b)); }
std::uint64_t directedKey(int a, int b) { return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b); }

// The cutting surface.
struct Cutter {
    bool plane = true;
    ON_3dPoint at = ON_3dPoint::Origin;
    ON_3dVector n = ON_3dVector::ZAxis;
    // A curve: seen along D, in the two directions U and V across it (U x V = D), as a run of straight pieces.
    ON_3dVector U, V, D;
    ON_3dPoint o = ON_3dPoint::Origin;
    std::vector<ON_2dPoint> q;  // closed: the last is the first again
    std::vector<double> cum;    // the length along it to each
    bool closed = false;
    double length = 0;
    double far = 0;     // how far an open curve's two ends are carried on straight
    double margin = 0;  // a length that counts as nothing

    // Whether the curve, seen along the direction, goes through the inside of the triangle a, b, c (not only along a
    // side of it or through a corner).
    bool through(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) const
    {
        const double area2 = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (!(std::abs(area2) > margin * margin)) return false;
        const double way = area2 > 0 ? 1 : -1;
        const ON_2dPoint e[3][2] = {{a, b}, {b, c}, {c, a}};
        double elen[3];
        for (int i = 0; i < 3; ++i) elen[i] = e[i][0].DistanceTo(e[i][1]);
        const size_t m = q.size() - 1;
        for (size_t k = 0; k < m; ++k) {
            ON_2dPoint p0 = q[k], p1 = q[k + 1];
            if (!closed) {
                ON_2dVector d = p1 - p0;
                d.Unitize();
                if (k == 0) p0 = p0 - d * far;
                if (k + 1 == m) p1 = p1 + d * far;
            }
            // The part of the piece inside the triangle: on the inner side of each of its three sides.
            double t0 = 0, t1 = 1;
            bool out = false;
            for (int i = 0; i < 3 && !out; ++i) {
                if (!(elen[i] > 0)) {
                    out = true;
                    break;
                }
                const double ex = e[i][1].x - e[i][0].x, ey = e[i][1].y - e[i][0].y;
                const double s0 = way * (ex * (p0.y - e[i][0].y) - ey * (p0.x - e[i][0].x)) / elen[i];
                const double s1 = way * (ex * (p1.y - e[i][0].y) - ey * (p1.x - e[i][0].x)) / elen[i];
                if (s0 < 0 && s1 < 0) out = true;
                else if (s0 < 0) t0 = std::max(t0, s0 / (s0 - s1));
                else if (s1 < 0) t1 = std::min(t1, s0 / (s0 - s1));
            }
            if (out || !(t1 > t0) || !((t1 - t0) * p0.DistanceTo(p1) > margin)) continue;
            // (Its middle well inside: a piece lying along a side does not count.)
            const double tm = 0.5 * (t0 + t1);
            const ON_2dPoint mid(p0.x + (p1.x - p0.x) * tm, p0.y + (p1.y - p0.y) * tm);
            bool in = true;
            for (int i = 0; i < 3 && in; ++i) {
                const double ex = e[i][1].x - e[i][0].x, ey = e[i][1].y - e[i][0].y;
                in = way * (ex * (mid.y - e[i][0].y) - ey * (mid.x - e[i][0].x)) / elen[i] > margin;
            }
            if (in) return true;
        }
        return false;
    }

    ON_2dPoint flat(const ON_3dPoint& p) const
    {
        const ON_3dVector d = p - o;
        return ON_2dPoint(d * U, d * V);
    }
    ON_2dVector leftOf(size_t k) const
    {
        const ON_2dVector d = q[k + 1] - q[k];
        const double l = d.Length();
        return ON_2dVector(-d.y / l, d.x / l);
    }
    // A plane: the height over it. A closed curve: the distance from it, below zero inside. An open curve: the distance
    // from it (its two ends carried on straight), above zero to the left of the way it runs. `along`: the length along
    // the curve to the nearest place.
    double value(const ON_3dPoint& p, double* along = nullptr) const
    {
        if (plane) return (p - at) * n;
        const ON_2dPoint x = flat(p);
        const size_t m = q.size() - 1;
        double best = 1e300, bestT = 0;
        size_t bestK = 0;
        for (size_t k = 0; k < m; ++k) {
            const double dx = q[k + 1].x - q[k].x, dy = q[k + 1].y - q[k].y;
            double t = ((x.x - q[k].x) * dx + (x.y - q[k].y) * dy) / (dx * dx + dy * dy);
            if (closed || k > 0) t = std::max(t, 0.0);
            if (closed || k + 1 < m) t = std::min(t, 1.0);
            const double ex = x.x - (q[k].x + dx * t), ey = x.y - (q[k].y + dy * t);
            if (const double e = ex * ex + ey * ey; e < best) best = e, bestT = t, bestK = k;
        }
        if (along) *along = cum[bestK] + (cum[bestK + 1] - cum[bestK]) * bestT;
        const double dist = std::sqrt(best);
        if (closed) {
            bool in = false;
            for (size_t k = 0; k < m; ++k) {
                const ON_2dPoint& a = q[k];
                const ON_2dPoint& b = q[k + 1];
                if ((a.y > x.y) != (b.y > x.y) && x.x < a.x + (b.x - a.x) * (x.y - a.y) / (b.y - a.y)) in = !in;
            }
            return in ? -dist : dist;
        }
        // (At a corner the nearest place belongs to two pieces: the side is told by both.)
        ON_2dVector side = leftOf(bestK);
        if (bestT <= 0 && bestK > 0) side = side + leftOf(bestK - 1);
        else if (bestT >= 1 && bestK + 1 < m) side = side + leftOf(bestK + 1);
        const double cx = q[bestK].x + (q[bestK + 1].x - q[bestK].x) * bestT, cy = q[bestK].y + (q[bestK + 1].y - q[bestK].y) * bestT;
        return (x.x - cx) * side.x + (x.y - cy) * side.y >= 0 ? dist : -dist;
    }
};

// A curve as a run of points no further than `tol` from it.
std::vector<ON_3dPoint> polylineOf(const ON_Curve& c, double tol)
{
    std::vector<ON_3dPoint> pts;
    ON_SimpleArray<ON_3dPoint> own;
    if (c.IsPolyline(&own) >= 2) {
        for (int i = 0; i < own.Count(); ++i) pts.push_back(own[i]);
        return pts;
    }
    const int spans = c.SpanCount();
    if (spans < 1) return pts;
    std::vector<double> knots(size_t(spans) + 1);
    if (!c.GetSpanVector(knots.data())) return pts;
    std::function<void(double, double, const ON_3dPoint&, const ON_3dPoint&, int)> add = [&](double t0, double t1, const ON_3dPoint& p0, const ON_3dPoint& p1, int depth) {
        const double tm = 0.5 * (t0 + t1);
        const ON_3dPoint pm = c.PointAt(tm);
        double off = 0;
        if (const ON_Line chord(p0, p1); chord.Length() > 0)
            for (double s : {0.25, 0.5, 0.75}) off = std::max(off, chord.DistanceTo(c.PointAt(t0 + (t1 - t0) * s)));
        else off = p0.DistanceTo(pm);
        if (depth < 14 && off > tol) add(t0, tm, p0, pm, depth + 1), add(tm, t1, pm, p1, depth + 1);
        else pts.push_back(p1);
    };
    pts.push_back(c.PointAt(knots[0]));
    for (int k = 0; k < spans; ++k) {
        // (Each span in two first: a chord through the middle of an S misses it.)
        const double t0 = knots[size_t(k)], t1 = knots[size_t(k) + 1], tm = 0.5 * (t0 + t1);
        const ON_3dPoint p0 = c.PointAt(t0), pm = c.PointAt(tm), p1 = c.PointAt(t1);
        add(t0, tm, p0, pm, 0), add(tm, t1, pm, p1, 0);
    }
    return pts;
}

double areaOf(const SculptNet& net)
{
    double a = 0;
    for (const auto& F : net.faces) {
        const int n = corners(F);
        if (n < 3) continue;
        a += 0.5 * ON_CrossProduct(net.P[size_t(F[1])] - net.P[size_t(F[0])], net.P[size_t(F[2])] - net.P[size_t(F[0])]).Length();
        if (n == 4) a += 0.5 * ON_CrossProduct(net.P[size_t(F[2])] - net.P[size_t(F[0])], net.P[size_t(F[3])] - net.P[size_t(F[0])]).Length();
    }
    return a;
}

double areaOf(const std::vector<ON_2dPoint>& loop)
{
    double a = 0;
    for (size_t k = 0; k < loop.size(); ++k) {
        const ON_2dPoint& p = loop[k];
        const ON_2dPoint& q = loop[(k + 1) % loop.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

bool inside(const std::vector<ON_2dPoint>& loop, const ON_2dPoint& x)
{
    bool in = false;
    for (size_t k = 0; k < loop.size(); ++k) {
        const ON_2dPoint& a = loop[k];
        const ON_2dPoint& b = loop[(k + 1) % loop.size()];
        if ((a.y > x.y) != (b.y > x.y) && x.x < a.x + (b.x - a.x) * (x.y - a.y) / (b.y - a.y)) in = !in;
    }
    return in;
}

// ---------------------------------------------------------------- closing faces
//
// The cut's rim laid out flat (a plane's two axes; along the curve and along the direction) and cut into triangles. Many
// of its points lie in one straight line (the cut across one flat face of the mesh), and every one of them is a point of
// the mesh's rim: a triangle may not have three of them in a line (no area), and may not pass over one (the rim would
// stay open there). So ears are cut off one at a time, an ear only when it has area and no other point lies in it or on
// its sides; of the ears there are, the smallest first (`weight`), which along a curve means the ones that reach least
// far along it: a triangle that reached far along a round wall would cut across the inside.

struct Node {
    ON_2dPoint p;
    int id = -1;
};
double cross(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) { return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y); }
bool same(const ON_2dPoint& a, const ON_2dPoint& b) { return a.x == b.x && a.y == b.y; }
double areaOf(const std::vector<Node>& loop)
{
    double a = 0;
    for (size_t k = 0; k < loop.size(); ++k) a += loop[k].p.x * loop[(k + 1) % loop.size()].p.y - loop[(k + 1) % loop.size()].p.x * loop[k].p.y;
    return 0.5 * a;
}

// A hole (clockwise) joined into the outline (counter-clockwise) by a cut from its point furthest to +x to a point of
// the outline it can see: the outline then goes in along the cut, round the hole and out again.
bool joinHole(std::vector<Node>& outer, const std::vector<Node>& hole, double tiny)
{
    size_t m = 0;
    for (size_t k = 1; k < hole.size(); ++k)
        if (hole[k].p.x > hole[m].p.x) m = k;
    const ON_2dPoint M = hole[m].p;
    double bestX = 1e300;
    size_t at = outer.size();
    for (size_t i = 0; i < outer.size(); ++i) {
        const ON_2dPoint& a = outer[i].p;
        const ON_2dPoint& b = outer[(i + 1) % outer.size()].p;
        if (!((a.y <= M.y && b.y > M.y) || (b.y <= M.y && a.y > M.y))) continue;
        const double x = a.x + (M.y - a.y) / (b.y - a.y) * (b.x - a.x);
        if (x >= M.x && x < bestX) bestX = x, at = a.x > b.x ? i : (i + 1) % outer.size();
    }
    if (at == outer.size()) return false;
    // A point of the outline inside the triangle (the hole's point, where the ray met the outline, that side's end)
    // hides the end: the one nearest the ray's direction is seen instead.
    const ON_2dPoint I(bestX, M.y), E = outer[at].p;
    const double way = cross(M, I, E) >= 0 ? 1 : -1;
    double bestAngle = 1e300, bestDist = 1e300;
    for (size_t i = 0; i < outer.size(); ++i) {
        const ON_2dPoint& w = outer[i].p;
        if (same(w, E) || !(w.x > M.x)) continue;
        if (way * cross(M, I, w) < -tiny || way * cross(I, E, w) < -tiny || way * cross(E, M, w) < -tiny) continue;
        const double angle = std::atan2(std::abs(w.y - M.y), w.x - M.x), dist = w.DistanceTo(M);
        if (angle < bestAngle - 1e-12 || (angle < bestAngle + 1e-12 && dist < bestDist)) bestAngle = angle, bestDist = dist, at = i;
    }
    std::vector<Node> joined(outer.begin(), outer.begin() + long(at) + 1);
    for (size_t k = 0; k <= hole.size(); ++k) joined.push_back(hole[(m + k) % hole.size()]);
    joined.insert(joined.end(), outer.begin() + long(at), outer.end());
    outer = std::move(joined);
    return true;
}

bool clipEars(const std::vector<Node>& poly, const std::function<double(const Node&, const Node&, const Node&)>& weight, double tiny, std::vector<std::array<int, 3>>& out,
              double& covered)
{
    const int n = int(poly.size());
    if (n < 3) return true;
    const size_t size = poly.size();
    std::vector<int> before(size, 0), after(size, 0), stamp(size, 0);
    std::vector<char> alive(size, 1);
    for (int i = 0; i < n; ++i) before[size_t(i)] = (i + n - 1) % n, after[size_t(i)] = (i + 1) % n;
    int count = n, first = 0;
    // The ears there are, the smallest first; one whose neighbours changed since it was listed is listed again (its
    // stamp tells), and one that is not an ear now (a point in it) waits until something is cut off.
    struct Ear {
        double w;
        int node, stamp;
        bool operator<(const Ear& o) const { return w > o.w || (w == o.w && node > o.node); }
    };
    std::priority_queue<Ear> ears;
    std::vector<int> waiting;
    bool relaxed = false;  // only points right inside an ear stop it (nothing else was left to cut)
    auto consider = [&](int i) {
        if (!alive[size_t(i)]) return;
        ++stamp[size_t(i)];
        const Node& a = poly[size_t(before[size_t(i)])];
        const Node& b = poly[size_t(i)];
        const Node& c = poly[size_t(after[size_t(i)])];
        // (The same place twice running, or there and straight back - a cut to a hole, used up: taken out with no face.)
        if (same(a.p, b.p) || same(b.p, c.p) || same(a.p, c.p)) ears.push({-1, i, stamp[size_t(i)]});
        else if (cross(a.p, b.p, c.p) > tiny) ears.push({weight(a, b, c), i, stamp[size_t(i)]});
    };
    auto blocked = [&](int i) {
        const Node& a = poly[size_t(before[size_t(i)])];
        const Node& b = poly[size_t(i)];
        const Node& c = poly[size_t(after[size_t(i)])];
        const double minX = std::min({a.p.x, b.p.x, c.p.x}), maxX = std::max({a.p.x, b.p.x, c.p.x});
        const double minY = std::min({a.p.y, b.p.y, c.p.y}), maxY = std::max({a.p.y, b.p.y, c.p.y});
        const double edge = relaxed ? tiny : -tiny;
        for (int k = after[size_t(after[size_t(i)])], end = before[size_t(i)]; k != end; k = after[size_t(k)]) {
            const ON_2dPoint& w = poly[size_t(k)].p;
            if (w.x < minX || w.x > maxX || w.y < minY || w.y > maxY) continue;
            if (same(w, a.p) || same(w, b.p) || same(w, c.p)) continue;
            if (cross(a.p, b.p, w) >= edge && cross(b.p, c.p, w) >= edge && cross(c.p, a.p, w) >= edge) return true;
        }
        return false;
    };
    auto remove = [&](int i) {
        const int a = before[size_t(i)], c = after[size_t(i)];
        after[size_t(a)] = c, before[size_t(c)] = a;
        alive[size_t(i)] = 0;
        --count;
        if (first == i) first = c;
    };
    auto again = [&]() {
        for (int j : waiting) consider(j);
        waiting.clear();
    };
    for (int i = 0; i < n; ++i) consider(i);
    while (count >= 3) {
        if (ears.empty()) {
            if (relaxed || waiting.empty()) break;
            relaxed = true;
            again();
            continue;
        }
        const Ear e = ears.top();
        ears.pop();
        const int i = e.node;
        if (!alive[size_t(i)] || e.stamp != stamp[size_t(i)]) continue;
        const int a = before[size_t(i)], c = after[size_t(i)];
        if (e.w < 0) {
            if (same(poly[size_t(a)].p, poly[size_t(c)].p) && !same(poly[size_t(a)].p, poly[size_t(i)].p)) {
                // There and straight back: the point and one of the two at the same place go.
                const int beyond = after[size_t(c)];
                remove(i), remove(c);
                consider(a);
                if (beyond != a) consider(beyond);
            } else {
                remove(i);
                consider(a), consider(c);
            }
            again();
            continue;
        }
        if (blocked(i)) {
            waiting.push_back(i);
            continue;
        }
        const Node& A = poly[size_t(a)];
        const Node& B = poly[size_t(i)];
        const Node& C = poly[size_t(c)];
        if (A.id != B.id && B.id != C.id && A.id != C.id) out.push_back({A.id, B.id, C.id});
        covered += 0.5 * cross(A.p, B.p, C.p);
        remove(i);
        consider(a), consider(c);
        again();
    }
    // What is left has no area: done. Else the outline crossed itself.
    if (count < 3) return true;
    double left = 0;
    int k = first;
    for (int step = 0; step < count; ++step, k = after[size_t(k)]) left += poly[size_t(k)].p.x * poly[size_t(after[size_t(k)])].p.y - poly[size_t(after[size_t(k)])].p.x * poly[size_t(k)].p.y;
    return std::abs(0.5 * left) <= tiny;
}

// Loops laid out flat (each a run of points with the net's point of each) cut into triangles of the net's points: a
// loop inside another is a hole in it, one inside that an island again. False when a loop could not be cut.
bool triangulateLoops(const std::vector<std::vector<ON_2dPoint>>& flat, const std::vector<std::vector<int>>& ids,
                      const std::function<double(const Node&, const Node&, const Node&)>& weight, std::vector<std::array<int, 3>>& out)
{
    const size_t n = flat.size();
    ON_BoundingBox box;
    for (const auto& loop : flat)
        for (const ON_2dPoint& p : loop) box.Set(ON_3dPoint(p.x, p.y, 0), true);
    const double tiny = 1e-13 * std::max(box.Diagonal().LengthSquared(), 1e-300);
    std::vector<int> depth(n, 0);
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < n; ++j)
            if (i != j && inside(flat[j], flat[i][0])) ++depth[i];
    auto nodesOf = [&](size_t l, bool counterClockwise) {
        std::vector<Node> nodes;
        for (size_t k = 0; k < flat[l].size(); ++k) nodes.push_back({flat[l][k], ids[l][k]});
        if ((areaOf(nodes) > 0) != counterClockwise) std::reverse(nodes.begin(), nodes.end());
        return nodes;
    };
    for (size_t i = 0; i < n; ++i) {
        if (depth[i] % 2) continue;
        std::vector<Node> outer = nodesOf(i, true);
        double want = std::abs(areaOf(outer));
        std::vector<std::vector<Node>> holes;
        for (size_t j = 0; j < n; ++j)
            if (j != i && depth[j] == depth[i] + 1 && inside(flat[i], flat[j][0])) holes.push_back(nodesOf(j, false)), want -= std::abs(areaOf(holes.back()));
        auto furthest = [](const std::vector<Node>& h) {
            double x = -1e300;
            for (const Node& q : h) x = std::max(x, q.p.x);
            return x;
        };
        std::sort(holes.begin(), holes.end(), [&](const auto& a, const auto& b) { return furthest(a) > furthest(b); });
        for (const auto& h : holes)
            if (!joinHole(outer, h, tiny)) return false;
        double got = 0;
        if (!clipEars(outer, weight, tiny, out, got)) return false;
        // (The triangles must cover the loop and no more.)
        if (!(std::abs(got - want) <= 1e-6 * want + 10 * tiny)) return false;
    }
    return true;
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

}  // namespace

SculptCutResult sculptCut(const ON_Mesh& mesh, const SculptCutRequest& rq)
{
    using Keep = SculptCutRequest::Keep;
    SculptCutResult r;
    auto read = sculptNetOf(mesh);
    if (!read || read->kind != SculptNet::Kind::Mesh || read->faces.empty()) {
        r.why = "the mesh has no faces to cut";
        return r;
    }
    SculptNet& net = *read;
    const double size = net.size > 0 ? net.size : 1;
    for (const auto& F : net.faces) r.facesBefore += corners(F) ? 1 : 0;
    r.pointsBefore = int(net.P.size());
    r.closedBefore = mesh.IsClosed();
    r.volumeBefore = r.closedBefore ? std::abs(meshVolume(mesh)) : 0;
    r.areaBefore = areaOf(net);

    // ---- the cutting surface, and the side kept (+1: where the function is above zero)
    Cutter cut;
    int keep = 0;
    const double tol = rq.tolerance > 0 ? rq.tolerance : 0.001 * size;
    if (rq.byPlane) {
        cut.plane = true;
        cut.at = rq.planeAt;
        cut.n = rq.planeNormal;
        if (!cut.at.IsValid() || !cut.n.IsValid() || !cut.n.Unitize()) {
            r.why = "Plane= needs a point and a normal that is not zero (Plane=ox,oy,oz;nx,ny,nz)";
            return r;
        }
        if (rq.keep == Keep::Default || rq.keep == Keep::Below) keep = -1, r.kept = "what is below the plane (the side its normal points away from)";
        else if (rq.keep == Keep::Above) keep = 1, r.kept = "what is above the plane (the side its normal points to)";
        else if (rq.keep != Keep::Point) {
            r.why = "with a plane, Keep= is Below (what the normal points away from), Above, or a point x,y,z on the side to keep";
            return r;
        }
    } else {
        if (!rq.curve) {
            r.why = "give Plane=ox,oy,oz;nx,ny,nz or Curve=<a curve's id>";
            return r;
        }
        cut.plane = false;
        cut.D = rq.direction;
        if (cut.D.IsZero()) {
            ON_Plane own;
            if (rq.curve->IsLinear() || !rq.curve->IsPlanar(&own, 1e-6 * std::max(size, 1.0))) {
                r.why = std::string(rq.curve->IsLinear() ? "a straight curve has no plane of its own" : "the curve does not lie in one plane") +
                        ": give Direction=x,y,z, the way the curve is drawn out to make the cutting surface";
                return r;
            }
            cut.D = own.zaxis;
        }
        if (!cut.D.IsValid() || !cut.D.Unitize()) {
            r.why = "Direction= needs a direction that is not zero";
            return r;
        }
        cut.U.PerpendicularTo(cut.D);
        cut.U.Unitize();
        cut.V = ON_CrossProduct(cut.D, cut.U);
        cut.V.Unitize();
        const std::vector<ON_3dPoint> pts = polylineOf(*rq.curve, 0.1 * tol);
        cut.o = pts.empty() ? ON_3dPoint::Origin : pts[0];
        for (const ON_3dPoint& p : pts) {
            const ON_2dPoint x = cut.flat(p);
            if (cut.q.empty() || x.DistanceTo(cut.q.back()) > 1e-12 * size) cut.q.push_back(x);
        }
        cut.closed = rq.curve->IsClosed();
        if (cut.closed && cut.q.size() >= 3) {
            if (cut.q.front().DistanceTo(cut.q.back()) <= 1e-9 * size) cut.q.back() = cut.q.front();
            else cut.q.push_back(cut.q.front());
        }
        if (cut.q.size() < (cut.closed ? 4u : 2u)) {
            r.why = "seen along the direction the curve is a point or a line back on itself: it makes no cutting surface (give another Direction=)";
            return r;
        }
        cut.cum.assign(cut.q.size(), 0);
        for (size_t k = 1; k < cut.q.size(); ++k) cut.cum[k] = cut.cum[k - 1] + cut.q[k].DistanceTo(cut.q[k - 1]);
        cut.length = cut.cum.back();
        cut.far = 1e3 * (size + cut.length);
        cut.margin = 1e-9 * size;
        const char* const sides = cut.closed ? "Inside or Outside" : "Left or Right (of the curve as it runs, seen with the direction pointing at the eye)";
        if (cut.closed && rq.keep == Keep::Inside) keep = -1, r.kept = "what is inside the curve";
        else if (cut.closed && rq.keep == Keep::Outside) keep = 1, r.kept = "what is outside the curve";
        else if (!cut.closed && rq.keep == Keep::Left) keep = 1, r.kept = "what is to the left of the curve";
        else if (!cut.closed && rq.keep == Keep::Right) keep = -1, r.kept = "what is to the right of the curve";
        else if (rq.keep != Keep::Point) {
            r.why = std::string("with ") + (cut.closed ? "a closed" : "an open") + " curve, say which side is kept: Keep=" + sides + ", or a point x,y,z on the side to keep";
            return r;
        }
    }
    const double eps = 1e-9 * size;
    if (rq.keep == Keep::Point) {
        const double v = rq.keepPoint.IsValid() ? cut.value(rq.keepPoint) : 0;
        if (!(std::abs(v) > eps)) {
            r.why = "Keep= is a point on the cutting surface itself: give one clearly on the side to keep";
            return r;
        }
        keep = v > 0 ? 1 : -1;
        r.kept = "the side of " + num(rq.keepPoint.x) + "," + num(rq.keepPoint.y) + "," + num(rq.keepPoint.z);
    }

    // ---- each point's side
    std::vector<double> f(net.P.size());
    auto valueAt = [&](const ON_3dPoint& p) {
        const double v = cut.value(p);
        return std::abs(v) < eps ? 0.0 : v;
    };
    for (size_t i = 0; i < net.P.size(); ++i) f[i] = valueAt(net.P[i]);

    // ---- quads the surface goes through: two triangles each, so that no new diagonal crosses it uncut
    {
        std::vector<int> through;
        for (const auto& F : net.faces) {
            if (corners(F) != 4) continue;
            bool up = false, down = false;
            double nearest = 1e300, longest = 0;
            for (int k = 0; k < 4; ++k) {
                up = up || f[size_t(F[size_t(k)])] > 0, down = down || f[size_t(F[size_t(k)])] < 0;
                nearest = std::min(nearest, std::abs(f[size_t(F[size_t(k)])]));
                longest = std::max(longest, net.P[size_t(F[size_t(k)])].DistanceTo(net.P[size_t(F[size_t((k + 1) % 4)])]));
            }
            // (A curve can go through a face without parting its corners: every quad it may reach.)
            if ((up && down) || (!cut.plane && nearest <= 2 * longest))
                for (int k = 0; k < 4; ++k) through.push_back(F[size_t(k)]);
        }
        if (!through.empty()) {
            std::sort(through.begin(), through.end());
            through.erase(std::unique(through.begin(), through.end()), through.end());
            sculptTriangulateAt(net, through);
        }
    }

    // Where on the side a-b the function is zero (the part of the way from a): a plane's straight off; a curve's found
    // between the two ends.
    auto crossing = [&](int a, int b) {
        const double fa = f[size_t(a)], fb = f[size_t(b)];
        double t = fa / (fa - fb);
        if (cut.plane) return t;
        const ON_3dPoint A = net.P[size_t(a)];
        const ON_3dVector d = net.P[size_t(b)] - A;
        double lo = 0, hi = 1;
        for (int k = 0; k < 40 && hi - lo > 1e-12; ++k) {
            const double v = cut.value(A + d * t);
            if (v == 0) break;
            if ((v > 0) == (fa > 0)) lo = t;
            else hi = t;
            t = 0.5 * (lo + hi);
        }
        return t;
    };

    // ---- a curve: faces made finer where the cut line would stray from the curve's surface. A face the surface parts
    // (corners on both sides): when the straight cut across it lies further than the tolerance from the surface. A face
    // whose corners are all on one side and that the curve goes through all the same (a corner of the curve, a small
    // closed curve inside a large face): until its corners are parted, or it is no larger than the tolerance.
    if (!cut.plane) {
        for (int round = 0; round < 40 && r.refined < 400000; ++round) {
            std::unordered_set<std::uint64_t> asked;
            std::vector<SculptEdgeCut> halves;
            for (const auto& F : net.faces) {
                if (corners(F) != 3) continue;
                bool up = false, down = false;
                double nearest = 1e300;
                for (int k = 0; k < 3; ++k) {
                    const double v = f[size_t(F[size_t(k)])];
                    up = up || v > 0, down = down || v < 0, nearest = std::min(nearest, std::abs(v));
                }
                int la = F[0], lb = F[1];
                double longest = -1;
                for (int k = 0; k < 3; ++k) {
                    const int a = F[size_t(k)], b = F[size_t((k + 1) % 3)];
                    if (const double l = net.P[size_t(a)].DistanceTo(net.P[size_t(b)]); l > longest) longest = l, la = a, lb = b;
                }
                bool finer = false;
                if (up && down) {
                    ON_3dPoint on[2];
                    int count = 0;
                    for (int k = 0; k < 3 && count < 2; ++k) {
                        const int a = F[size_t(k)], b = F[size_t((k + 1) % 3)];
                        if (f[size_t(a)] == 0) on[count++] = net.P[size_t(a)];
                        else if (f[size_t(a)] * f[size_t(b)] < 0) on[count++] = net.P[size_t(a)] + (net.P[size_t(b)] - net.P[size_t(a)]) * crossing(a, b);
                    }
                    finer = count == 2 && std::abs(cut.value(ON_3dPoint((on[0].x + on[1].x) * 0.5, (on[0].y + on[1].y) * 0.5, (on[0].z + on[1].z) * 0.5))) > tol;
                } else if (nearest <= longest && longest > tol)
                    finer = cut.through(cut.flat(net.P[size_t(F[0])]), cut.flat(net.P[size_t(F[1])]), cut.flat(net.P[size_t(F[2])]));
                if (finer && asked.insert(pairKey(la, lb)).second) halves.push_back({la, lb, 0.5});
            }
            if (halves.empty()) break;
            const std::vector<int> made = sculptCutEdges(net, halves);
            f.resize(net.P.size(), 0.0);
            int added = 0;
            for (int p : made)
                if (p >= 0) f[size_t(p)] = valueAt(net.P[size_t(p)]), ++added;
            if (!added) break;
            r.refined += added;
        }
    }

    // ---- is there anything on each side
    {
        bool anyKept = false, anyCut = false;
        for (const auto& F : net.faces)
            for (int k = 0, n = corners(F); k < n; ++k) {
                const double v = f[size_t(F[size_t(k)])] * keep;
                anyKept = anyKept || v > 0, anyCut = anyCut || v < 0;
            }
        if (!anyKept) {
            r.why = "nothing of the object is on the side to keep (" + r.kept + "): the cut would leave nothing";
            return r;
        }
        if (!anyCut) {
            r.why = "the whole object is on the side kept (" + r.kept + "): the cut does not reach it";
            return r;
        }
    }

    // ---- a crossing very near an end of its side: that end is taken as on the surface (no sliver faces)
    const double snap = 1e-6 * size;
    auto eachSide = [&](const std::function<void(int, int)>& fn) {
        std::unordered_set<std::uint64_t> seen;
        for (const auto& F : net.faces)
            for (int k = 0, n = corners(F); k < n; ++k) {
                const int a = F[size_t(k)], b = F[size_t((k + 1) % n)];
                if (f[size_t(a)] * f[size_t(b)] < 0 && seen.insert(pairKey(a, b)).second) fn(std::min(a, b), std::max(a, b));
            }
    };
    {
        std::vector<int> onIt;
        eachSide([&](int a, int b) {
            const double t = crossing(a, b), len = net.P[size_t(a)].DistanceTo(net.P[size_t(b)]);
            if (t * len < snap) onIt.push_back(a);
            else if ((1 - t) * len < snap) onIt.push_back(b);
        });
        for (int p : onIt) {
            if (cut.plane) net.P[size_t(p)] = net.P[size_t(p)] - cut.n * f[size_t(p)], net.S[size_t(p)] = net.P[size_t(p)];
            f[size_t(p)] = 0;
        }
    }

    // ---- the cut
    std::vector<SculptEdgeCut> cuts;
    eachSide([&](int a, int b) { cuts.push_back({a, b, std::clamp(crossing(a, b), 1e-9, 1 - 1e-9)}); });
    if (!cuts.empty()) {
        const std::vector<int> made = sculptCutEdges(net, cuts);
        f.resize(net.P.size(), 0.0);
        for (int p : made)
            if (p >= 0) f[size_t(p)] = 0, ++r.cutPoints;
    }

    // ---- the other side's faces go
    for (auto& F : net.faces) {
        const int n = corners(F);
        bool gone = false;
        for (int k = 0; k < n; ++k) gone = gone || f[size_t(F[size_t(k)])] * keep < 0;
        if (gone) F = {-1, -1, -1, -1};
    }

    // ---- the rim left open: the kept faces' sides on the surface with no face on their other side
    std::vector<std::pair<int, int>> rim;  // the closing faces go the other way round: b -> a
    std::vector<std::vector<int>> loops;
    auto findRim = [&]() {
        rim.clear(), loops.clear();
        r.openRuns = 0, r.cutLength = 0, r.offCurve = 0;
        std::unordered_set<std::uint64_t> onSurface;
        for (const auto& F : net.faces)
            for (int k = 0, n = corners(F); k < n; ++k) {
                const int a = F[size_t(k)], b = F[size_t((k + 1) % n)];
                if (f[size_t(a)] == 0 && f[size_t(b)] == 0) onSurface.insert(directedKey(a, b));
            }
        std::unordered_multimap<int, int> next;
        std::unordered_map<int, int> arriving;
        for (std::uint64_t key : onSurface) {
            const int a = int(key >> 32), b = int(key & 0xffffffffu);
            if (onSurface.count(directedKey(b, a))) continue;
            rim.push_back({b, a});
            r.cutLength += net.P[size_t(a)].DistanceTo(net.P[size_t(b)]);
            if (!cut.plane)
                r.offCurve = std::max(r.offCurve, std::abs(cut.value(ON_3dPoint((net.P[size_t(a)].x + net.P[size_t(b)].x) * 0.5, (net.P[size_t(a)].y + net.P[size_t(b)].y) * 0.5,
                                                                           (net.P[size_t(a)].z + net.P[size_t(b)].z) * 0.5))));
        }
        std::sort(rim.begin(), rim.end());  // (the same loops every time)
        for (const auto& e : rim) next.insert(e), ++arriving[e.second];
        std::unordered_set<std::uint64_t> used;
        // First the runs that start somewhere (on an open mesh's own border), then the loops.
        for (int pass = 0; pass < 2; ++pass)
            for (const auto& e : rim) {
                if (used.count(directedKey(e.first, e.second))) continue;
                if (pass == 0 && arriving.count(e.first)) continue;
                std::vector<int> loop{e.first};
                used.insert(directedKey(e.first, e.second));
                int at = e.second;
                bool closed = false;
                for (size_t guard = 0; guard <= rim.size(); ++guard) {
                    if (at == e.first) {
                        closed = true;
                        break;
                    }
                    loop.push_back(at);
                    int to = -1;
                    const auto range = next.equal_range(at);
                    for (auto it = range.first; it != range.second; ++it)
                        if (!used.count(directedKey(at, it->second)) && (to < 0 || it->second < to)) to = it->second;
                    if (to < 0) break;
                    used.insert(directedKey(at, to));
                    at = to;
                }
                if (closed && loop.size() >= 3) loops.push_back(std::move(loop));
                else ++r.openRuns;
            }
    };
    findRim();

    // ---- a curve with corners: the rim gets a point at each corner, on every loop, so that the closing wall can turn
    // there (a closing face reaching from before a corner to after it would cut the corner off).
    std::vector<double> kinks;  // the lengths along the curve to its corners (a turn of more than 15 degrees)
    std::vector<ON_2dPoint> kinkAt;
    if (!cut.plane) {
        const size_t m = cut.q.size() - 1;
        for (size_t k = cut.closed ? 0 : 1; k < m; ++k) {
            ON_2dVector before = cut.q[k] - cut.q[k ? k - 1 : m - 1], after = cut.q[k + 1] - cut.q[k];
            if (before.Unitize() && after.Unitize() && before * after < std::cos(15.0 * ON_PI / 180.0)) kinks.push_back(cut.cum[k]), kinkAt.push_back(cut.q[k]);
        }
        for (int round = 0; round < 4 && !kinks.empty(); ++round) {
            std::vector<SculptEdgeCut> at;
            std::vector<size_t> which;
            for (const auto& e : rim) {
                double u0 = 0, u1 = 0;
                cut.value(net.P[size_t(e.first)], &u0);
                cut.value(net.P[size_t(e.second)], &u1);
                double d = u1 - u0;
                if (cut.closed) d -= cut.length * std::floor(d / cut.length + 0.5);
                if (!(std::abs(d) > 1e-9 * size)) continue;
                for (size_t ki = 0; ki < kinks.size(); ++ki) {
                    double way = kinks[ki] - u0;  // the corner, counted from the side's first end the way the side runs
                    if (cut.closed) way -= cut.length * std::floor(way / cut.length + 0.5);
                    const double part = way / d;
                    if (part > 1e-6 && part < 1 - 1e-6 && net.P[size_t(e.first)].DistanceTo(net.P[size_t(e.second)]) * std::min(part, 1 - part) > snap) {
                        at.push_back({e.first, e.second, part});
                        which.push_back(ki);
                        break;
                    }
                }
            }
            if (at.empty()) break;
            const std::vector<int> made = sculptCutEdges(net, at);
            f.resize(net.P.size(), 0.0);
            int added = 0;
            for (size_t i = 0; i < made.size(); ++i) {
                const int p = made[i];
                if (p < 0) continue;
                f[size_t(p)] = 0, ++added, ++r.cutPoints;
                // The new point lies on the straight cut across the corner: it is put on the corner itself (across the
                // direction; a short way, the cut was already within the tolerance of it).
                const ON_2dPoint x = cut.flat(net.P[size_t(p)]);
                const ON_2dVector to = kinkAt[which[i]] - x;
                if (to.Length() <= 4 * tol) net.P[size_t(p)] = net.P[size_t(p)] + cut.U * to.x + cut.V * to.y, net.S[size_t(p)] = net.P[size_t(p)];
            }
            if (!added) break;
            findRim();
        }
    }
    r.loops = int(loops.size());

    // ---- the cut closed
    if (rq.cap && !loops.empty()) {
        std::vector<std::array<int, 3>> tris;
        if (r.openRuns) r.capWhy = "the cut line does not close on itself (the mesh was open there)";
        else if (cut.plane) {
            ON_3dVector X;
            X.PerpendicularTo(cut.n);
            X.Unitize();
            const ON_3dVector Y = ON_CrossProduct(cut.n, X);
            std::vector<std::vector<ON_2dPoint>> flat;
            for (const auto& loop : loops) {
                flat.emplace_back();
                for (int p : loop) flat.back().push_back(ON_2dPoint((net.P[size_t(p)] - cut.at) * X, (net.P[size_t(p)] - cut.at) * Y));
            }
            // (The most compact ears first.)
            const auto compact = [](const Node& a, const Node& b, const Node& c) { return std::max({a.p.DistanceTo(b.p), b.p.DistanceTo(c.p), c.p.DistanceTo(a.p)}); };
            if (!triangulateLoops(flat, loops, compact, tris)) tris.clear(), r.capWhy = "the cut line crosses itself and could not be filled";
        } else {
            // Along the curve and along the direction. Round a closed curve the length along it starts again at its
            // start: each loop is followed without the jump.
            const double L = cut.length;
            auto wrap = [&](double d) { return cut.closed ? d - L * std::floor(d / L + 0.5) : d; };
            std::vector<std::vector<double>> u(loops.size()), v(loops.size());
            std::vector<int> wind(loops.size(), 0);
            for (size_t l = 0; l < loops.size(); ++l) {
                double before = 0;
                for (size_t k = 0; k < loops[l].size(); ++k) {
                    double along = 0;
                    cut.value(net.P[size_t(loops[l][k])], &along);
                    u[l].push_back(k ? u[l].back() + wrap(along - before) : along);
                    before = along;
                    v[l].push_back((net.P[size_t(loops[l][k])] - cut.o) * cut.D);
                }
                double first = 0;
                cut.value(net.P[size_t(loops[l][0])], &first);
                wind[l] = cut.closed ? int(std::lround((u[l].back() + wrap(first - before) - u[l][0]) / L)) : 0;
            }
            const bool plain = std::all_of(wind.begin(), wind.end(), [](int w) { return w == 0; });
            double laidFrom = 0;  // the length along the curve that is 0 in the flat layout
            std::vector<std::vector<ON_2dPoint>> flat;
            std::vector<std::vector<int>> ids;
            if (plain) {
                // A place along a closed curve that no loop goes over: the length is counted from there.
                double seam = 0;
                bool found = !cut.closed;
                if (cut.closed) {
                    std::vector<double> tryAt{0.0};
                    for (size_t l = 0; l < loops.size(); ++l) tryAt.push_back(*std::max_element(u[l].begin(), u[l].end()) + 1e-9 * L);
                    for (double s : tryAt) {
                        bool covered = false;
                        for (size_t l = 0; l < loops.size() && !covered; ++l) {
                            const double lo = *std::min_element(u[l].begin(), u[l].end()), hi = *std::max_element(u[l].begin(), u[l].end());
                            const double sl = s + L * std::ceil((lo - s) / L);  // the first s + jL at or after lo
                            covered = sl <= hi;
                        }
                        if (!covered) {
                            seam = s, found = true, laidFrom = s;
                            break;
                        }
                    }
                }
                if (!found) r.capWhy = "the cut goes all the way round the closed curve in pieces that could not be laid out";
                else {
                    for (size_t l = 0; l < loops.size(); ++l) {
                        const double lo = *std::min_element(u[l].begin(), u[l].end());
                        const double shift = cut.closed ? seam + L * std::floor((lo - seam) / L) : 0;
                        flat.emplace_back();
                        for (size_t k = 0; k < loops[l].size(); ++k) flat.back().push_back(ON_2dPoint(u[l][k] - shift, v[l][k]));
                    }
                    ids = loops;
                }
            } else if (loops.size() == 2 && wind[0] + wind[1] == 0 && std::abs(wind[0]) == 1) {
                // A band right round the closed curve (the wall of a shape cut out of a slab): its two rims, one there and
                // one back, joined at one place.
                flat.emplace_back();
                ids.emplace_back();
                const size_t n0 = loops[0].size(), n1 = loops[1].size();
                for (size_t k = 0; k < n0; ++k) flat[0].push_back(ON_2dPoint(u[0][k], v[0][k])), ids[0].push_back(loops[0][k]);
                const double end0 = u[0][0] + wind[0] * L;
                flat[0].push_back(ON_2dPoint(end0, v[0][0])), ids[0].push_back(loops[0][0]);
                size_t j = 0;
                for (size_t k = 1; k < n1; ++k)
                    if (std::abs(wrap(u[1][k] - u[0][0])) < std::abs(wrap(u[1][j] - u[0][0]))) j = k;
                // (u[1] is followed without jumps from its own first point; past its last point, back at its first, the
                // whole way round is added.)
                const double start1 = end0 + wrap(u[1][j] - u[0][0]);
                for (size_t k = 0; k < n1; ++k) {
                    const size_t i = (j + k) % n1;
                    const double lap = double((j + k) / n1);
                    flat[0].push_back(ON_2dPoint(start1 + (u[1][i] + lap * wind[1] * L - u[1][j]), v[1][i])), ids[0].push_back(loops[1][i]);
                }
                flat[0].push_back(ON_2dPoint(start1 + wind[1] * L, v[1][j])), ids[0].push_back(loops[1][j]);
            } else r.capWhy = "the cut goes round the closed curve in a way that could not be laid out flat (" + std::to_string(loops.size()) + " loops)";
            // (The ears that reach least far along the curve first.)
            // (An ear that reaches over a corner of the curve only when nothing else is left.)
            const auto local = [&](const Node& a, const Node& b, const Node& c) {
                const double lo = std::min({a.p.x, b.p.x, c.p.x}), hi = std::max({a.p.x, b.p.x, c.p.x}), edge = 1e-9 * size;
                double w = hi - lo + 1e-3 * (std::max({a.p.y, b.p.y, c.p.y}) - std::min({a.p.y, b.p.y, c.p.y}));
                for (double k : kinks) {
                    double x = k - laidFrom;
                    if (cut.closed) x += L * std::ceil((lo + edge - x) / L);  // the first one after lo
                    if (x > lo + edge && x < hi - edge) w += 1e6 * (L + size);
                }
                return w;
            };
            if (!flat.empty() && !triangulateLoops(flat, ids, local, tris)) tris.clear(), r.capWhy = "the cut's wall crosses itself when laid out flat and could not be filled";
        }
        if (!tris.empty()) {
            // Which way round: the closing faces look away from what is kept (asked of the largest of them).
            size_t big = 0;
            double bigArea = -1;
            for (size_t k = 0; k < tris.size(); ++k) {
                const double a = ON_CrossProduct(net.P[size_t(tris[k][1])] - net.P[size_t(tris[k][0])], net.P[size_t(tris[k][2])] - net.P[size_t(tris[k][0])]).Length();
                if (a > bigArea) bigArea = a, big = k;
                r.capArea += 0.5 * a;
            }
            ON_3dVector N = ON_CrossProduct(net.P[size_t(tris[big][1])] - net.P[size_t(tris[big][0])], net.P[size_t(tris[big][2])] - net.P[size_t(tris[big][0])]);
            bool flip = false;
            if (N.Unitize()) {
                if (cut.plane) flip = (N * cut.n) * keep > 0;
                else {
                    const ON_3dPoint c = ON_3dPoint((ON_3dVector(net.P[size_t(tris[big][0])]) + ON_3dVector(net.P[size_t(tris[big][1])]) + ON_3dVector(net.P[size_t(tris[big][2])])) / 3.0);
                    const double h = std::max(10 * tol, 1e-4 * size);
                    flip = (cut.value(c + N * h) - cut.value(c - N * h)) * keep > 0;
                }
            }
            for (const auto& t : tris) net.faces.push_back(flip ? std::array<int, 4>{t[0], t[2], t[1], -1} : std::array<int, 4>{t[0], t[1], t[2], -1});
            r.capFaces = int(tris.size());
            r.capped = true;
        }
    }

    // ---- the mesh made
    net.bvh.reset();
    sculptCompact(net);
    std::unique_ptr<ON_Mesh> out = sculptMeshFromNet(net, false, true);
    if (!out || out->FaceCount() < 1 || !out->IsValid()) {
        r.why = "the cut's result is not a valid mesh and was not kept";
        return r;
    }
    keepSculptLevels(mesh, *out);
    r.facesAfter = out->FaceCount();
    r.pointsAfter = out->VertexCount();
    r.closedAfter = out->IsClosed();
    r.volumeAfter = r.closedAfter ? std::abs(meshVolume(*out)) : 0;
    r.areaAfter = areaOf(net);
    r.box = out->BoundingBox();
    r.mesh = std::move(out);
    return r;
}

}  // namespace dn
