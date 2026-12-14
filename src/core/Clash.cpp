// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Clash.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>

namespace dn {

namespace {

struct Tri {
    ON_3dPoint p[3];
    ON_BoundingBox box;
    ON_3dVector n;  // unit
    double d = 0;   // plane: n . x = d
};

std::vector<Tri> trianglesOf(const DisplayMesh& m)
{
    std::vector<Tri> out;
    out.reserve(m.faces.size() * 2);
    auto add = [&](int a, int b, int c) {
        Tri t;
        t.p[0] = m.vertices[size_t(a)], t.p[1] = m.vertices[size_t(b)], t.p[2] = m.vertices[size_t(c)];
        t.n = ON_CrossProduct(t.p[1] - t.p[0], t.p[2] - t.p[0]);
        if (!t.n.Unitize()) return;  // a sliver
        t.d = t.n * ON_3dVector(t.p[0]);
        t.box = ON_BoundingBox(t.p[0], t.p[0]);
        t.box.Set(t.p[1], true);
        t.box.Set(t.p[2], true);
        out.push_back(t);
    };
    for (const auto& f : m.faces) {
        add(f[0], f[1], f[2]);
        if (f[2] != f[3]) add(f[0], f[2], f[3]);
    }
    return out;
}

bool boxesNear(const ON_BoundingBox& a, const ON_BoundingBox& b, double gap)
{
    for (int i = 0; i < 3; ++i)
        if (a.m_min[i] > b.m_max[i] + gap || b.m_min[i] > a.m_max[i] + gap) return false;
    return true;
}

double boxGap(const ON_BoundingBox& a, const ON_BoundingBox& b)
{
    double s = 0;
    for (int i = 0; i < 3; ++i) {
        const double d = std::max({0.0, a.m_min[i] - b.m_max[i], b.m_min[i] - a.m_max[i]});
        s += d * d;
    }
    return std::sqrt(s);
}

// Where triangle `a` crosses triangle `b` through: each has corners well on both sides of the other's plane, and their
// stretches along the line the planes share overlap. Touching (a corner or edge on the other, or lying flat on it) is not.
bool crossing(const Tri& a, const Tri& b, double tol, ON_Line& seg)
{
    double da[3], db[3];
    bool aNeg = false, aPos = false, bNeg = false, bPos = false;
    for (int i = 0; i < 3; ++i) {
        da[i] = b.n * ON_3dVector(a.p[i]) - b.d;
        db[i] = a.n * ON_3dVector(b.p[i]) - a.d;
        aNeg |= da[i] < -tol, aPos |= da[i] > tol;
        bNeg |= db[i] < -tol, bPos |= db[i] > tol;
    }
    if (!(aNeg && aPos && bNeg && bPos)) return false;
    // The stretch of a triangle in the other's plane: its two edges that cross it.
    auto stretch = [](const Tri& t, const double* dist, ON_3dPoint& p, ON_3dPoint& q) {
        ON_3dPoint pts[2];
        int n = 0;
        for (int i = 0; i < 3 && n < 2; ++i) {
            const int j = (i + 1) % 3;
            if ((dist[i] < 0) != (dist[j] < 0)) {
                const double s = dist[i] / (dist[i] - dist[j]);
                pts[n++] = t.p[i] + s * (t.p[j] - t.p[i]);
            }
        }
        if (n < 2) return false;
        p = pts[0], q = pts[1];
        return true;
    };
    ON_3dPoint a0, a1, b0, b1;
    if (!stretch(a, da, a0, a1) || !stretch(b, db, b0, b1)) return false;
    ON_3dVector dir = ON_CrossProduct(a.n, b.n);
    if (!dir.Unitize()) return false;
    double ta0 = dir * ON_3dVector(a0), ta1 = dir * ON_3dVector(a1), tb0 = dir * ON_3dVector(b0), tb1 = dir * ON_3dVector(b1);
    if (ta0 > ta1) std::swap(ta0, ta1), std::swap(a0, a1);
    if (tb0 > tb1) std::swap(tb0, tb1), std::swap(b0, b1);
    const double lo = std::max(ta0, tb0), hi = std::min(ta1, tb1);
    if (hi - lo <= tol) return false;
    seg.from = ta0 >= tb0 ? a0 : b0;
    seg.to = ta1 <= tb1 ? a1 : b1;
    return true;
}

ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const Tri& t)
{
    // The usual regions: a corner, an edge, or inside.
    const ON_3dPoint &a = t.p[0], &b = t.p[1], &c = t.p[2];
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + (d1 / (d1 - d3)) * ab;
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + (d2 / (d2 - d6)) * ac;
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
    const double den = 1 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

void closestOnSegments(const ON_3dPoint& p1, const ON_3dPoint& q1, const ON_3dPoint& p2, const ON_3dPoint& q2, ON_3dPoint& c1, ON_3dPoint& c2)
{
    const ON_3dVector d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const double a = d1 * d1, e = d2 * d2, f = d2 * r;
    double s = 0, t = 0;
    if (a <= 1e-300 && e <= 1e-300) {
        c1 = p1, c2 = p2;
        return;
    }
    if (a <= 1e-300) {
        t = std::clamp(f / e, 0.0, 1.0);
    } else {
        const double c = d1 * r;
        if (e <= 1e-300) {
            s = std::clamp(-c / a, 0.0, 1.0);
        } else {
            const double b = d1 * d2, den = a * e - b * b;
            s = den != 0 ? std::clamp((b * f - c * e) / den, 0.0, 1.0) : 0.0;
            t = (b * s + f) / e;
            if (t < 0) t = 0, s = std::clamp(-c / a, 0.0, 1.0);
            else if (t > 1) t = 1, s = std::clamp((b - c) / a, 0.0, 1.0);
        }
    }
    c1 = p1 + s * d1, c2 = p2 + t * d2;
}

// The shortest way between two triangles that do not cross: corner to triangle, or edge to edge.
double triangleGap(const Tri& a, const Tri& b, ON_3dPoint& pa, ON_3dPoint& pb)
{
    double best = std::numeric_limits<double>::infinity();
    auto take = [&](const ON_3dPoint& x, const ON_3dPoint& y) {
        const double d = x.DistanceTo(y);
        if (d < best) best = d, pa = x, pb = y;
    };
    for (int i = 0; i < 3; ++i) {
        take(a.p[i], closestOnTriangle(a.p[i], b));
        take(closestOnTriangle(b.p[i], a), b.p[i]);
    }
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            ON_3dPoint x, y;
            closestOnSegments(a.p[i], a.p[(i + 1) % 3], b.p[j], b.p[(j + 1) % 3], x, y);
            take(x, y);
        }
    return best;
}

// Whether a point lies inside a closed mesh: crossings of a ray, in a direction no edge is likely to lie along.
bool inside(const ON_3dPoint& p, const std::vector<Tri>& tris)
{
    ON_3dVector dir(0.5773, 0.6271, 0.5228);
    dir.Unitize();
    int hits = 0;
    for (const Tri& t : tris) {
        const ON_3dVector e1 = t.p[1] - t.p[0], e2 = t.p[2] - t.p[0];
        const ON_3dVector h = ON_CrossProduct(dir, e2);
        const double a = e1 * h;
        if (std::abs(a) < 1e-14) continue;
        const double f = 1 / a;
        const ON_3dVector s = p - t.p[0];
        const double u = f * (s * h);
        if (u < 0 || u > 1) continue;
        const ON_3dVector q = ON_CrossProduct(s, e1);
        const double v = f * (dir * q);
        if (v < 0 || u + v > 1) continue;
        if (f * (e2 * q) > 0) ++hits;
    }
    return hits % 2 == 1;
}

// Whether a point is inside a closed mesh and clear of its surface by more than `tol`.
bool wellInside(const ON_3dPoint& p, const std::vector<Tri>& tris, double tol)
{
    for (const Tri& t : tris)
        if (p.DistanceTo(closestOnTriangle(p, t)) <= tol) return false;
    return inside(p, tris);
}

// A middle of one of `from`'s triangles well inside the closed `into` (shapes overlapping with their faces lined up, which
// cross nowhere through each other); the point found.
bool overlapsInto(const std::vector<const Tri*>& from, const std::vector<Tri>& into, const ON_BoundingBox& box, double tol, ON_3dPoint& at)
{
    for (const Tri* t : from) {
        const ON_3dPoint c = (t->p[0] + t->p[1] + t->p[2]) / 3;
        if (!box.IsPointIn(c)) continue;
        if (wellInside(c, into, tol)) {
            at = c;
            return true;
        }
    }
    return false;
}


// Each triangle's edges that are part of the shape's outline: not shared with a triangle of the same mesh lying in the same
// plane (the diagonal of a flat quad, the seams of a flat face's mesh), so a flat face's region shows as its border.
std::vector<std::vector<ON_Line>> outlineEdges(const std::vector<Tri>& tris, double size)
{
    const double q = std::max(size, 1e-9) * 1e-9;
    auto key = [q](const ON_3dPoint& p) { return std::make_tuple(std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)); };
    using K = decltype(key(ON_3dPoint()));
    std::map<std::pair<K, K>, std::vector<size_t>> uses;
    for (size_t i = 0; i < tris.size(); ++i)
        for (int e = 0; e < 3; ++e) {
            K a = key(tris[i].p[e]), b = key(tris[i].p[(e + 1) % 3]);
            if (b < a) std::swap(a, b);
            uses[{a, b}].push_back(i);
        }
    std::vector<std::vector<ON_Line>> out(tris.size());
    for (size_t i = 0; i < tris.size(); ++i)
        for (int e = 0; e < 3; ++e) {
            K a = key(tris[i].p[e]), b = key(tris[i].p[(e + 1) % 3]);
            if (b < a) std::swap(a, b);
            bool inner = false;
            for (size_t j : uses[{a, b}])
                if (j != i && std::abs(tris[j].n * tris[i].n) > 0.99996) inner = true;  // within half a degree
            if (!inner) out[i].push_back(ON_Line(tris[i].p[e], tris[i].p[(e + 1) % 3]));
        }
    return out;
}

// Two triangles in the same plane (facing either way).
bool coplanar(const Tri& a, const Tri& b, double tol)
{
    if (std::abs(a.n * b.n) < 0.99996) return false;
    for (int i = 0; i < 3; ++i)
        if (std::abs(b.n * ON_3dVector(a.p[i]) - b.d) > tol) return false;
    return true;
}

// The inward directions of a triangle's sides, in its plane.
void sides(const Tri& t, ON_3dVector in[3])
{
    for (int i = 0; i < 3; ++i) {
        in[i] = ON_CrossProduct(t.n, t.p[(i + 1) % 3] - t.p[i]);
        if ((t.p[(i + 2) % 3] - t.p[i]) * in[i] < 0) in[i] = -in[i];
        in[i].Unitize();
    }
}

// The part of a segment (in the triangle's plane) inside the triangle; false when none (or only a point).
bool clipToTriangle(const ON_Line& l, const Tri& t, double tol, ON_Line& part)
{
    ON_3dVector in[3];
    sides(t, in);
    double t0 = 0, t1 = 1;
    const ON_3dVector d = l.to - l.from;
    for (int i = 0; i < 3; ++i) {
        const double f = (l.from - t.p[i]) * in[i], g = d * in[i];  // inside: f + g s >= 0
        // Running along this side (the same line, within the tolerance): inside; crossing it: cut exactly where it does.
        if (std::abs(g) <= tol * 1e-3 || (std::abs(f) <= tol && std::abs(f + g) <= tol)) {
            if (f < -tol) return false;
            continue;
        }
        const double s = -f / g;
        if (g > 0) t0 = std::max(t0, s);
        else t1 = std::min(t1, s);
    }
    if ((t1 - t0) * d.Length() <= tol) return false;
    part = ON_Line(l.PointAt(t0), l.PointAt(t1));
    return true;
}

// The area two triangles in one plane share (one clipped by the other's sides).
double sharedArea(const Tri& a, const Tri& b, double tol)
{
    std::vector<ON_3dPoint> poly(a.p, a.p + 3);
    ON_3dVector in[3];
    sides(b, in);
    for (int i = 0; i < 3 && !poly.empty(); ++i) {
        std::vector<ON_3dPoint> next;
        for (size_t k = 0; k < poly.size(); ++k) {
            const ON_3dPoint &p = poly[k], &q = poly[(k + 1) % poly.size()];
            const double fp = (p - b.p[i]) * in[i] - tol, fq = (q - b.p[i]) * in[i] - tol;  // shrunk: edge contact is no area
            if (fp >= 0) next.push_back(p);
            if ((fp >= 0) != (fq >= 0)) next.push_back(p + (fp / (fp - fq)) * (q - p));
        }
        poly = std::move(next);
    }
    if (poly.size() < 3) return 0;
    ON_3dVector twice(0, 0, 0);  // a fan from the first corner
    for (size_t k = 1; k + 1 < poly.size(); ++k) twice += ON_CrossProduct(poly[k] - poly[0], poly[k + 1] - poly[0]);
    return 0.5 * twice.Length();
}

}  // namespace

std::vector<ClashResult> findClashes(const std::vector<ClashObject>& objects, const std::vector<size_t>& first,
                                     const std::vector<size_t>& second, double distance, double tol, size_t* checked)
{
    std::vector<ClashResult> out;
    // Each object's triangles and box, made once.
    std::vector<std::vector<Tri>> tris(objects.size());
    std::vector<std::vector<std::vector<ON_Line>>> outlines(objects.size());
    std::vector<ON_BoundingBox> boxes(objects.size());
    auto prepare = [&](size_t i) {
        if (!tris[i].empty() || !objects[i].mesh) return;
        tris[i] = trianglesOf(*objects[i].mesh);
        for (const Tri& t : tris[i]) boxes[i].Union(t.box);
        outlines[i] = outlineEdges(tris[i], boxes[i].IsValid() ? boxes[i].Diagonal().Length() : 1);
    };
    for (size_t i : first) prepare(i);
    for (size_t i : second) prepare(i);
    // The pairs to look at: within `first`, or between the two groups.
    std::vector<std::pair<size_t, size_t>> pairs;
    if (second.empty()) {
        for (size_t x = 0; x < first.size(); ++x)
            for (size_t y = x + 1; y < first.size(); ++y) pairs.push_back({first[x], first[y]});
    } else {
        for (size_t a : first)
            for (size_t b : second)
                if (a != b) pairs.push_back({a, b});
    }
    if (checked) *checked = pairs.size();
    const double gap = std::max(distance, 0.0) + tol;
    for (const auto& [ia, ib] : pairs) {
        if (tris[ia].empty() || tris[ib].empty() || !boxesNear(boxes[ia], boxes[ib], gap)) continue;
        ClashResult r;
        r.a = ia, r.b = ib;
        // Only the triangles near the other's box can matter.
        std::vector<const Tri*> ta, tb;
        for (const Tri& t : tris[ia])
            if (boxesNear(t.box, boxes[ib], gap)) ta.push_back(&t);
        for (const Tri& t : tris[ib])
            if (boxesNear(t.box, boxes[ia], gap)) tb.push_back(&t);
        // Crossings; and faces lying on each other: the outline of where they do (each one's border inside the other).
        std::vector<ON_Line> shared;
        double sharedSame = 0, sharedOpposite = 0;  // area of faces on each other facing the same way, and opposite ways
        const Tri* baseA = tris[ia].data();
        const Tri* baseB = tris[ib].data();
        for (const Tri* a : ta)
            for (const Tri* b : tb) {
                if (!boxesNear(a->box, b->box, tol)) continue;
                ON_Line seg;
                if (crossing(*a, *b, tol, seg)) {
                    r.lines.push_back(seg);
                    continue;
                }
                if (!coplanar(*a, *b, tol)) continue;
                const double area = sharedArea(*a, *b, tol);
                if (area <= 0) continue;
                (a->n * b->n > 0 ? sharedSame : sharedOpposite) += area;
                for (const ON_Line& e : outlines[ia][size_t(a - baseA)])
                    if (ON_Line part; clipToTriangle(e, *b, tol, part)) shared.push_back(part);
                for (const ON_Line& e : outlines[ib][size_t(b - baseB)])
                    if (ON_Line part; clipToTriangle(e, *a, tol, part)) shared.push_back(part);
            }
        if (!r.lines.empty()) {
            r.kind = ClashResult::Kind::Intersect;
            r.lines.insert(r.lines.end(), shared.begin(), shared.end());
            out.push_back(std::move(r));
            continue;
        }
        // Not crossing: how near (the nearest triangles first, by their boxes).
        double best = std::numeric_limits<double>::infinity();
        ON_3dPoint pa, pb;
        for (const Tri* a : ta)
            for (const Tri* b : tb) {
                if (boxGap(a->box, b->box) >= best) continue;
                ON_3dPoint x, y;
                const double d = triangleGap(*a, *b, x, y);
                if (d < best) best = d, pa = x, pb = y;
            }
        if (best <= tol) {
            // Faces lying in each other's planes: overlapping shapes, or only touching.
            ON_3dPoint at;
            if ((objects[ib].closed && overlapsInto(ta, tris[ib], boxes[ib], tol, at)) ||
                (objects[ia].closed && overlapsInto(tb, tris[ia], boxes[ia], tol, at))) {
                r.kind = ClashResult::Kind::Intersect;
                r.lines = shared;
                if (shared.empty()) r.dots.push_back(at);
                out.push_back(std::move(r));
                continue;
            }
            // Faces on each other over an area: two solids face to face touch; anything else lies on each other.
            const bool solids = objects[ia].closed && objects[ib].closed;
            if (sharedSame + sharedOpposite > 0 && !(solids && sharedSame == 0)) {
                r.kind = ClashResult::Kind::Overlap;
                r.lines = shared;
                out.push_back(std::move(r));
                continue;
            }
            r.kind = ClashResult::Kind::Touch;
            r.lines = shared;  // face to face: the outline of the contact
            if (shared.empty()) r.dots.push_back(pa);
            out.push_back(std::move(r));
            continue;
        }
        // One wholly inside the other (a closed one).
        if ((objects[ia].closed && inside(tris[ib].front().p[0], tris[ia])) || (objects[ib].closed && inside(tris[ia].front().p[0], tris[ib]))) {
            r.kind = ClashResult::Kind::Inside;
            out.push_back(std::move(r));
            continue;
        }
        if (distance > 0 && best < distance) {
            r.kind = ClashResult::Kind::Near;
            r.distance = best;
            r.lines.push_back(ON_Line(pa, pb));
            out.push_back(std::move(r));
        }
    }
    return out;
}

}  // namespace dn
