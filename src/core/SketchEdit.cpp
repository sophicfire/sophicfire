// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch editing on the face-edge model (docs/commands/sketch_edit_tools.md, sketch_groups_paint.md): edge flags and
// face colours, offsetting a face's outline, FollowMe, moving points with the faces they leave out of plane folded,
// cutting by a plane, taking faces out as a model of their own and joining models, and Sketch groups' mark.

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <set>

#include "core/Document.h"
#include "core/SketchModel.h"

namespace dn {

namespace {

ON_3dVector newellOf(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < pts.size(); ++i) {
        const ON_3dPoint& a = pts[i];
        const ON_3dPoint& b = pts[(i + 1) % pts.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

ON_2dPoint planeUV(const ON_Plane& pl, const ON_3dPoint& p)
{
    const ON_3dVector d = p - pl.origin;
    return ON_2dPoint(d * pl.xaxis, d * pl.yaxis);
}

bool inside2d(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint& a = poly[i];
        const ON_2dPoint& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

double area2(const std::vector<ON_2dPoint>& poly)
{
    double a = 0;
    for (size_t i = 0; i < poly.size(); ++i) a += poly[i].x * poly[(i + 1) % poly.size()].y - poly[(i + 1) % poly.size()].x * poly[i].y;
    return 0.5 * a;
}

double segDist(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double l2 = ab * ab;
    const double t = l2 > 0 ? std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

// Whether two 2d segments cross (touching ends do not count).
bool segmentsCross(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    auto cr = [](const ON_2dPoint& o, const ON_2dPoint& p, const ON_2dPoint& q) { return (p.x - o.x) * (q.y - o.y) - (p.y - o.y) * (q.x - o.x); };
    const double d1 = cr(c, d, a), d2 = cr(c, d, b), d3 = cr(a, b, c), d4 = cr(a, b, d);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) && std::abs(d1) > 1e-12 && std::abs(d2) > 1e-12 &&
           std::abs(d3) > 1e-12 && std::abs(d4) > 1e-12;
}

// Segments joined end to end into closed loops (open runs are dropped).
std::vector<std::vector<ON_3dPoint>> chainLoops(std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs, double tol)
{
    std::vector<std::vector<ON_3dPoint>> loops;
    std::vector<char> used(segs.size(), 0);
    for (size_t s0 = 0; s0 < segs.size(); ++s0) {
        if (used[s0]) continue;
        used[s0] = 1;
        std::vector<ON_3dPoint> loop{segs[s0].first, segs[s0].second};
        bool closed = false;
        for (;;) {
            if (loop.back().DistanceTo(loop.front()) <= tol && loop.size() > 2) {
                loop.pop_back();
                closed = true;
                break;
            }
            bool found = false;
            for (size_t s = 0; s < segs.size(); ++s) {
                if (used[s]) continue;
                if (segs[s].first.DistanceTo(loop.back()) <= tol) loop.push_back(segs[s].second);
                else if (segs[s].second.DistanceTo(loop.back()) <= tol) loop.push_back(segs[s].first);
                else continue;
                used[s] = 1;
                found = true;
                break;
            }
            if (!found) break;
        }
        if (closed && loop.size() >= 3) loops.push_back(std::move(loop));
    }
    return loops;
}

}  // namespace

// ---------------------------------------------------------------- flags and colours

void SketchModel::setEdgeSoft(int e, bool on)
{
    if (e >= 0 && e < int(m_e.size())) m_e[size_t(e)].soft = on;
}

void SketchModel::setEdgeHidden(int e, bool on)
{
    if (e >= 0 && e < int(m_e.size())) m_e[size_t(e)].hidden = on;
}

void SketchModel::setEdgeCurve(int e, int curve)
{
    if (e < 0 || e >= int(m_e.size())) return;
    m_e[size_t(e)].curve = curve;
    if (curve >= m_nextCurve) m_nextCurve = curve + 1;
}

void SketchModel::setFaceColor(int f, const ON_Color& c)
{
    if (f >= 0 && f < int(m_f.size())) m_f[size_t(f)].color = c;
}

int SketchModel::vertexFor(const ON_3dPoint& p)
{
    const int v = findVertex(p);
    return v >= 0 ? v : newVertex(p);
}

int SketchModel::edgeNear(const ON_3dPoint& p, double within) const
{
    int best = -1;
    double bd = within;
    for (int e = 0; e < int(m_e.size()); ++e) {
        const Edge& E = m_e[size_t(e)];
        if (!E.alive) continue;
        const double d = segDist(p, point(E.v[0]), point(E.v[1]));
        if (d <= bd) bd = d, best = e;
    }
    return best;
}

// ---------------------------------------------------------------- offset

std::vector<ON_3dPoint> SketchModel::offsetLoop(int f, double d) const
{
    if (f < 0 || f >= int(m_f.size()) || !m_f[size_t(f)].alive) return {};
    const Face& F = m_f[size_t(f)];
    std::vector<ON_3dPoint> p;
    for (int v : F.outer) p.push_back(point(v));
    const size_t n = p.size();
    if (n < 3) return {};
    const ON_3dVector nrm = F.normal;
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < n; ++i) {
        const ON_3dPoint a = p[(i + n - 1) % n], b = p[i], c = p[(i + 1) % n];
        ON_3dVector d1 = b - a, d2 = c - b;
        d1.Unitize();
        d2.Unitize();
        ON_3dVector l1 = ON_CrossProduct(nrm, d1), l2 = ON_CrossProduct(nrm, d2);  // into the face (the loop turns left)
        l1.Unitize();
        l2.Unitize();
        const double denom = 1 + l1 * l2;
        if (denom < 1e-6) return {};
        out.push_back(b + d * (l1 + l2) / denom);
    }
    // Still turning the same way, not crossing itself, and (inwards) inside the face.
    const ON_Plane pl = facePlane(f);
    std::vector<ON_2dPoint> a2, b2;
    for (const auto& q : p) a2.push_back(planeUV(pl, q));
    for (const auto& q : out) b2.push_back(planeUV(pl, q));
    if (area2(a2) * area2(b2) <= 0 || std::abs(area2(b2)) <= m_tol * m_tol) return {};
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            if (segmentsCross(b2[i], b2[(i + 1) % n], b2[j], b2[(j + 1) % n])) return {};
        }
    // Each new side runs the way its old one does (a side turned round: the offset passed a corner).
    for (size_t i = 0; i < n; ++i)
        if ((out[(i + 1) % n] - out[i]) * (p[(i + 1) % n] - p[i]) <= 0) return {};
    if (d > 0)
        for (const auto& q : out)
            if (!pointInFace(f, q)) return {};
    return out;
}

bool SketchModel::offsetFace(int f, double d)
{
    if (std::abs(d) <= m_tol) return false;
    const auto pts = offsetLoop(f, d);
    if (pts.empty()) return false;
    addPolyline(pts, true);
    return true;
}

// ---------------------------------------------------------------- raw faces, extract, merge

void SketchModel::setRaw(const std::vector<ON_3dPoint>& points, std::vector<Edge> edges, std::vector<Face> faces)
{
    clear();
    m_v.reserve(points.size());
    for (const ON_3dPoint& p : points) m_v.push_back({p, true});
    m_e = std::move(edges);
    for (const Edge& e : m_e) m_nextCurve = std::max(m_nextCurve, e.curve + 1);
    m_f = std::move(faces);
    for (Face& f : m_f) orientFace(f);
}

int SketchModel::addFaceRaw(const std::vector<ON_3dPoint>& outer, const std::vector<std::vector<ON_3dPoint>>& holes,
                            const ON_3dVector& normal, const ON_Color& color)
{
    auto loopOf = [&](const std::vector<ON_3dPoint>& pts) {
        std::vector<int> loop;
        for (const auto& p : pts) {
            const int v = vertexFor(p);
            if (loop.empty() || loop.back() != v) loop.push_back(v);
        }
        while (loop.size() > 1 && loop.front() == loop.back()) loop.pop_back();
        return loop;
    };
    Face F;
    F.outer = loopOf(outer);
    if (F.outer.size() < 3) return -1;
    for (const auto& h : holes) {
        auto l = loopOf(h);
        if (l.size() >= 3) F.holes.push_back(std::move(l));
    }
    F.normal = normal;
    if (!F.normal.Unitize()) return -1;
    F.color = color;
    return newFace(std::move(F));
}

namespace {
// Copies a face of `src` into `dst` (points joined), with the flags of its edges; `normal`: its front there.
int copyFace(SketchModel& dst, const SketchModel& src, int f, const ON_3dVector& normal)
{
    const auto loops = src.faceLoops(f);
    if (loops.empty()) return -1;
    std::vector<ON_3dPoint> outer;
    for (int v : loops[0]) outer.push_back(src.point(v));
    std::vector<std::vector<ON_3dPoint>> holes;
    for (size_t i = 1; i < loops.size(); ++i) {
        holes.emplace_back();
        for (int v : loops[i]) holes.back().push_back(src.point(v));
    }
    const int nf = dst.addFaceRaw(outer, holes, normal, src.faces()[size_t(f)].color);
    for (const auto& loop : loops)
        for (size_t i = 0; i < loop.size(); ++i) {
            const int se = src.findEdge(loop[i], loop[(i + 1) % loop.size()]);
            const int de = dst.findEdge(dst.findVertex(src.point(loop[i])), dst.findVertex(src.point(loop[(i + 1) % loop.size()])));
            if (se < 0 || de < 0) continue;
            if (src.edges()[size_t(se)].soft) dst.setEdgeSoft(de, true);
            if (src.edges()[size_t(se)].hidden) dst.setEdgeHidden(de, true);
        }
    return nf;
}
}  // namespace

SketchModel SketchModel::extract(const std::vector<int>& faces, const std::vector<int>& edges, bool remove)
{
    SketchModel out(m_tol, m_angleTol);
    std::set<int> fs;
    for (int f : faces)
        if (f >= 0 && f < int(m_f.size()) && m_f[size_t(f)].alive) fs.insert(f);
    std::set<int> touched;  // edges of the faces taken
    for (int f : fs) {
        copyFace(out, *this, f, m_f[size_t(f)].normal);
        for (const auto& loop : faceLoops(f))
            for (size_t i = 0; i < loop.size(); ++i)
                if (const int e = findEdge(loop[i], loop[(i + 1) % loop.size()]); e >= 0) touched.insert(e);
    }
    for (int e : edges) {
        if (e < 0 || e >= int(m_e.size()) || !m_e[size_t(e)].alive) continue;
        touched.insert(e);
        const Edge& E = m_e[size_t(e)];
        const int a = out.vertexFor(point(E.v[0])), b = out.vertexFor(point(E.v[1]));
        if (a == b || out.findEdge(a, b) >= 0) continue;
        const int ne = out.newEdgeRaw(a, b);
        out.m_e[size_t(ne)].soft = E.soft;
        out.m_e[size_t(ne)].hidden = E.hidden;
    }
    if (remove) {
        for (int f : fs) m_f[size_t(f)].alive = false;
        for (int e : touched)
            if (facesOfEdge(e).empty()) killEdge(e);
        for (int v = 0; v < int(m_v.size()); ++v)
            if (m_v[size_t(v)].alive && edgesAt(v).empty() && facesAt(v).empty()) m_v[size_t(v)].alive = false;
    }
    return out;
}

void SketchModel::merge(const SketchModel& other)
{
    for (int f = 0; f < int(other.m_f.size()); ++f)
        if (other.m_f[size_t(f)].alive) copyFace(*this, other, f, other.m_f[size_t(f)].normal);
    for (int e = 0; e < int(other.m_e.size()); ++e) {
        const Edge& E = other.m_e[size_t(e)];
        if (!E.alive) continue;
        const int a = vertexFor(other.point(E.v[0])), b = vertexFor(other.point(E.v[1]));
        if (a == b) continue;
        int ne = findEdge(a, b);
        if (ne < 0) ne = newEdgeRaw(a, b);
        if (E.soft) m_e[size_t(ne)].soft = true;
        if (E.hidden) m_e[size_t(ne)].hidden = true;
    }
}

std::pair<std::vector<int>, std::vector<int>> SketchModel::connected(int face, int edge) const
{
    std::deque<int> todo;
    if (face >= 0 && face < int(m_f.size()) && m_f[size_t(face)].alive)
        for (const auto& loop : faceLoops(face)) todo.insert(todo.end(), loop.begin(), loop.end());
    if (edge >= 0 && edge < int(m_e.size()) && m_e[size_t(edge)].alive) {
        todo.push_back(m_e[size_t(edge)].v[0]);
        todo.push_back(m_e[size_t(edge)].v[1]);
    }
    std::vector<char> seen(m_v.size(), 0);
    std::set<int> fs, es;
    while (!todo.empty()) {
        const int v = todo.front();
        todo.pop_front();
        if (v < 0 || seen[size_t(v)]) continue;
        seen[size_t(v)] = 1;
        for (int e : edgesAt(v)) {
            es.insert(e);
            const Edge& E = m_e[size_t(e)];
            todo.push_back(E.v[0] == v ? E.v[1] : E.v[0]);
        }
        for (int f : facesAt(v))
            if (fs.insert(f).second)
                for (const auto& loop : faceLoops(f)) todo.insert(todo.end(), loop.begin(), loop.end());
    }
    return {std::vector<int>(fs.begin(), fs.end()), std::vector<int>(es.begin(), es.end())};
}

bool SketchModel::insideSolid(const ON_3dPoint& p) const
{
    ON_3dVector dir(0.5773, 0.6123, 0.5410);  // off every axis, so a ray seldom runs through an edge
    dir.Unitize();
    int hits = 0;
    for (int f = 0; f < int(m_f.size()); ++f) {
        if (!m_f[size_t(f)].alive) continue;
        const ON_Plane pl = facePlane(f);
        const double den = dir * pl.zaxis;
        if (std::abs(den) < 1e-12) continue;
        const double t = ((pl.origin - p) * pl.zaxis) / den;
        if (t <= m_tol) continue;
        if (pointInFace(f, p + t * dir)) ++hits;
    }
    return hits % 2 == 1;
}

// ---------------------------------------------------------------- FollowMe

int SketchModel::followMe(int profile, const std::vector<ON_3dPoint>& pathIn, bool closed, std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return 0;
    };
    if (profile < 0 || profile >= int(m_f.size()) || !m_f[size_t(profile)].alive) return fail("Pick a face as the profile.");
    std::vector<ON_3dPoint> path;
    for (const auto& p : pathIn)
        if (path.empty() || path.back().DistanceTo(p) > m_tol) path.push_back(p);
    if (closed && path.size() > 1 && path.back().DistanceTo(path.front()) <= m_tol) path.pop_back();
    if (path.size() < (closed ? 3u : 2u)) return fail("The path is too short.");
    const Face P = m_f[size_t(profile)];
    const ON_3dPoint c = faceCenter(profile);
    std::vector<ON_3dPoint> Q;
    if (closed) {
        // Start where the profile stands: the point of the path nearest its centre.
        const size_t n = path.size();
        size_t k = 0;
        double best = 1e300, bt = 0;
        for (size_t i = 0; i < n; ++i) {
            const ON_3dPoint a = path[i], b = path[(i + 1) % n];
            const ON_3dVector ab = b - a;
            const double t = std::clamp(((c - a) * ab) / (ab * ab), 0.0, 1.0);
            const double d = c.DistanceTo(a + t * ab);
            if (d < best) best = d, k = i, bt = t;
        }
        const ON_3dPoint S = path[k] + bt * (path[(k + 1) % n] - path[k]);
        size_t first = (k + 1) % n;
        if (S.DistanceTo(path[(k + 1) % n]) <= m_tol) first = (k + 1) % n;
        else if (S.DistanceTo(path[k]) <= m_tol) first = k;
        else Q.push_back(S);
        for (size_t i = 0; i < n; ++i) Q.push_back(path[(first + i) % n]);
    } else {
        Q = path;
        if (c.DistanceTo(Q.back()) < c.DistanceTo(Q.front())) std::reverse(Q.begin(), Q.end());
    }
    const size_t m = Q.size();
    const size_t segs = closed ? m : m - 1;
    std::vector<ON_3dVector> d(segs);
    for (size_t i = 0; i < segs; ++i) {
        d[i] = Q[(i + 1) % m] - Q[i];
        if (!d[i].Unitize()) return fail("The path has a zero-length piece.");
    }
    // Each corner's mitre plane.
    const size_t rings = closed ? m : m;
    std::vector<ON_3dVector> mn(rings);
    for (size_t i = 0; i < rings; ++i) {
        ON_3dVector v;
        if (closed) v = d[(i + segs - 1) % segs] + d[i];
        else v = i == 0 ? d[0] : i == m - 1 ? d[m - 2] : d[i - 1] + d[i];
        if (!v.Unitize()) return fail("The path turns straight back on itself.");
        mn[i] = v;
    }
    // The profile's points, every loop one after the other.
    std::vector<std::vector<int>> loops = faceLoops(profile);
    std::vector<ON_3dPoint> prof;
    std::vector<std::pair<size_t, size_t>> span;  // each loop's (first index, count) in prof
    for (const auto& loop : loops) {
        span.emplace_back(prof.size(), loop.size());
        for (int v : loop) prof.push_back(point(v));
    }
    auto onPlane = [](const ON_3dPoint& r, const ON_3dVector& dir, const ON_3dPoint& o, const ON_3dVector& n) {
        const double den = dir * n;
        if (std::abs(den) < 1e-12) return r;
        return r + (((o - r) * n) / den) * dir;
    };
    std::vector<std::vector<ON_3dPoint>> ring(rings);
    for (const auto& q : prof) ring[0].push_back(onPlane(q, d[0], Q[0], mn[0]));
    for (size_t i = 1; i < rings; ++i)
        for (const auto& q : ring[i - 1]) ring[i].push_back(onPlane(q, d[i - 1], Q[i], mn[i]));
    // Which way the profile faces along the path: its sides' fronts follow from that.
    const double s = P.normal * d[0] >= 0 ? 1 : -1;
    const bool atProfile = [&] {
        for (size_t j = 0; j < prof.size(); ++j)
            if (prof[j].DistanceTo(ring[0][j]) > m_tol) return false;
        return true;
    }();
    if (closed && atProfile) m_f[size_t(profile)].alive = false;  // inside the sweep now
    if (!closed) m_f[size_t(profile)].alive = false;               // the start face is made again below
    int made = 0;
    for (size_t k = 0; k < segs; ++k) {
        const auto& r0 = ring[k];
        const auto& r1 = ring[(k + 1) % rings];
        for (const auto& [first, count] : span)
            for (size_t j = 0; j < count; ++j) {
                const size_t a = first + j, b = first + (j + 1) % count;
                const std::vector<ON_3dPoint> quad{r0[a], r0[b], r1[b], r1[a]};
                ON_3dVector nrm = newellOf(quad);
                if (nrm.Length() <= m_tol * m_tol) continue;
                const ON_3dVector out = ON_CrossProduct(r0[b] - r0[a], s * d[k]);
                if (nrm * out < 0) nrm = -nrm;
                if (addFaceRaw(quad, {}, nrm, P.color) >= 0) ++made;
            }
    }
    if (!closed) {
        auto cap = [&](const std::vector<ON_3dPoint>& r, const ON_3dVector& n) {
            std::vector<ON_3dPoint> outer(r.begin() + std::ptrdiff_t(span[0].first), r.begin() + std::ptrdiff_t(span[0].first + span[0].second));
            std::vector<std::vector<ON_3dPoint>> holes;
            for (size_t h = 1; h < span.size(); ++h)
                holes.emplace_back(r.begin() + std::ptrdiff_t(span[h].first), r.begin() + std::ptrdiff_t(span[h].first + span[h].second));
            if (addFaceRaw(outer, holes, n, P.color) >= 0) ++made;
        };
        cap(ring[0], -mn[0]);
        cap(ring[rings - 1], mn[rings - 1]);
    }
    if (made == 0) return fail("Nothing could be swept.");
    return made;
}

// ---------------------------------------------------------------- moving points

void SketchModel::foldFace(int f, const std::vector<char>& moved)
{
    Face F = m_f[size_t(f)];
    const ON_3dVector want = F.normal;
    auto pts = [&](const std::vector<int>& loop) {
        std::vector<ON_3dPoint> p;
        for (int v : loop) p.push_back(point(v));
        return p;
    };
    auto oriented = [&](const std::vector<ON_3dPoint>& p) {
        ON_3dVector n = newellOf(p);
        n.Unitize();
        return n * want >= 0 ? n : -n;
    };
    auto planar = [&](const std::vector<int>& loop) {
        const auto p = pts(loop);
        ON_3dVector n = newellOf(p);
        if (!n.Unitize()) return true;
        for (const auto& q : p)
            if (std::abs((q - p[0]) * n) > m_tol) return false;
        return true;
    };
    if (!F.holes.empty()) {  // a face with holes is not folded: it only turns
        m_f[size_t(f)].normal = oriented(pts(F.outer));
        orientFace(m_f[size_t(f)]);
        return;
    }
    m_f[size_t(f)].alive = false;
    std::vector<int> L = F.outer;
    while (L.size() > 3 && !planar(L)) {
        const size_t n = L.size();
        auto convex = [&](size_t i) {
            const ON_3dPoint a = point(L[(i + n - 1) % n]), b = point(L[i]), c = point(L[(i + 1) % n]);
            return ON_CrossProduct(b - a, c - b) * want > 0;
        };
        size_t cut = n;
        for (size_t i = 0; i < n && cut == n; ++i)
            if (moved[size_t(L[i])] && convex(i)) cut = i;
        for (size_t i = 0; i < n && cut == n; ++i)
            if (convex(i)) cut = i;
        if (cut == n) cut = 0;
        const std::vector<int> tri{L[(cut + n - 1) % n], L[cut], L[(cut + 1) % n]};
        Face T;
        T.outer = tri;
        T.normal = oriented(pts(tri));
        T.color = F.color;
        newFace(std::move(T));
        L.erase(L.begin() + std::ptrdiff_t(cut));
    }
    Face R;
    R.outer = L;
    R.normal = oriented(pts(L));
    R.color = F.color;
    newFace(std::move(R));
}

bool SketchModel::transformVertices(const std::vector<int>& vertices, const ON_Xform& xf)
{
    std::vector<char> moved(m_v.size(), 0);
    bool any = false;
    for (int v : vertices)
        if (v >= 0 && v < int(m_v.size()) && m_v[size_t(v)].alive) moved[size_t(v)] = 1, any = true;
    if (!any) return false;
    // Each touched face's front as it should be: turned with it when it all moves, else as it was.
    std::map<int, ON_3dVector> want;
    for (int f = 0; f < int(m_f.size()); ++f) {
        const Face& F = m_f[size_t(f)];
        if (!F.alive) continue;
        bool touched = false, all = true;
        for (const auto& loop : faceLoops(f))
            for (int v : loop) {
                if (moved[size_t(v)]) touched = true;
                else all = false;
            }
        if (!touched) continue;
        ON_3dVector n = F.normal;
        if (all) {
            ON_3dPoint base = point(F.outer[0]), tip = base + n;
            base.Transform(xf);
            tip.Transform(xf);
            n = tip - base;
            n.Unitize();
        }
        want[f] = n;
    }
    for (size_t v = 0; v < m_v.size(); ++v)
        if (moved[v]) m_v[v].p.Transform(xf);
    for (const auto& [f, n] : want) {
        Face& F = m_f[size_t(f)];
        F.normal = n;
        std::vector<ON_3dPoint> p;
        for (const auto& loop : faceLoops(f))
            for (int v : loop) p.push_back(point(v));
        std::vector<ON_3dPoint> outer;
        for (int v : F.outer) outer.push_back(point(v));
        ON_3dVector nw = newellOf(outer);
        bool flat = nw.Unitize();
        if (flat)
            for (const auto& q : p)
                if (std::abs((q - outer[0]) * nw) > m_tol) flat = false;
        if (flat) {
            F.normal = nw * n >= 0 ? nw : -nw;
            orientFace(F);
        } else {
            foldFace(f, moved);
        }
    }
    return true;
}

// ---------------------------------------------------------------- cutting by a plane

namespace {
// Where a plane crosses a face: pieces of the line the two planes share, inside the face.
std::vector<std::pair<ON_3dPoint, ON_3dPoint>> faceCut(const SketchModel& m, int f, const ON_Plane& plane, double tol)
{
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> out;
    const ON_3dVector fn = m.faces()[size_t(f)].normal;
    ON_3dVector dir = ON_CrossProduct(fn, plane.zaxis);
    if (dir.Length() < 1e-9) return out;  // parallel
    dir.Unitize();
    std::vector<std::pair<double, ON_3dPoint>> hits;
    for (const auto& loop : m.faceLoops(f))
        for (size_t i = 0; i < loop.size(); ++i) {
            const ON_3dPoint a = m.point(loop[i]), b = m.point(loop[(i + 1) % loop.size()]);
            const double da = plane.DistanceTo(a), db = plane.DistanceTo(b);
            if ((da >= 0) == (db >= 0)) continue;
            const ON_3dPoint x = a + (da / (da - db)) * (b - a);
            hits.emplace_back((x - ON_3dPoint::Origin) * dir, x);
        }
    std::sort(hits.begin(), hits.end(), [](const auto& p, const auto& q) { return p.first < q.first; });
    for (size_t i = 0; i + 1 < hits.size(); i += 2)
        if (hits[i].second.DistanceTo(hits[i + 1].second) > tol) out.emplace_back(hits[i].second, hits[i + 1].second);
    return out;
}

bool facesInPlane(const SketchModel& m, int f, const ON_Plane& plane, double tol)
{
    for (const auto& loop : m.faceLoops(f))
        for (int v : loop)
            if (std::abs(plane.DistanceTo(m.point(v))) > tol) return false;
    return true;
}
}  // namespace

std::vector<std::vector<ON_3dPoint>> SketchModel::sectionLoops(const ON_Plane& plane) const
{
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    for (int f = 0; f < int(m_f.size()); ++f) {
        if (!m_f[size_t(f)].alive || facesInPlane(*this, f, plane, m_tol)) continue;
        for (const auto& s : faceCut(*this, f, plane, m_tol)) segs.push_back(s);
    }
    return chainLoops(std::move(segs), 10 * m_tol);
}

bool SketchModel::splitByPlane(const ON_Plane& plane, SketchModel& front, SketchModel& back) const
{
    front = SketchModel(m_tol, m_angleTol);
    back = SketchModel(m_tol, m_angleTol);
    // The cut drawn on the faces it crosses (each face splits in two), then the faces sorted by side.
    SketchModel m = *this;
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    for (int f = 0; f < int(m_f.size()); ++f) {
        if (!m_f[size_t(f)].alive || facesInPlane(*this, f, plane, m_tol)) continue;
        for (const auto& s : faceCut(*this, f, plane, m_tol)) segs.push_back(s);
    }
    if (segs.empty()) return false;
    for (const auto& [a, b] : segs) m.addEdge(a, b);
    for (int f = 0; f < int(m.m_f.size()); ++f)
        if (m.m_f[size_t(f)].alive && facesInPlane(m, f, plane, m_tol)) m.m_f[size_t(f)].alive = false;  // made again below
    // The section: loops nested in loops alternate between outlines and holes.
    const auto loops = chainLoops(segs, 10 * m_tol);
    std::vector<std::vector<ON_2dPoint>> flat;
    for (const auto& l : loops) {
        flat.emplace_back();
        for (const auto& p : l) flat.back().push_back(planeUV(plane, p));
    }
    std::vector<int> depth(loops.size(), 0), parent(loops.size(), -1);
    for (size_t i = 0; i < loops.size(); ++i) {
        double best = 1e300;
        for (size_t j = 0; j < loops.size(); ++j) {
            if (i == j || !inside2d(flat[j], flat[i][0])) continue;
            ++depth[i];
            const double a = std::abs(area2(flat[j]));
            if (a < best) best = a, parent[i] = int(j);
        }
    }
    struct Section {
        std::vector<ON_3dPoint> outer;
        std::vector<std::vector<ON_3dPoint>> holes;
    };
    std::vector<Section> sections;
    for (size_t i = 0; i < loops.size(); ++i) {
        if (depth[i] % 2) continue;
        Section s{loops[i], {}};
        for (size_t j = 0; j < loops.size(); ++j)
            if (parent[j] == int(i) && depth[j] % 2) s.holes.push_back(loops[j]);
        // Only where the solid is (an open shell's loops close nothing): tried at a point of the section itself (inside
        // its outline, not in a hole): its centre, else just inside one of its sides.
        std::vector<ON_2dPoint> tries;
        {
            ON_2dPoint c(0, 0);
            for (const auto& q : flat[i]) c += q;
            tries.push_back(c / double(flat[i].size()));
            for (size_t k = 0; k < flat[i].size(); ++k) {
                const ON_2dPoint a = flat[i][k], b = flat[i][(k + 1) % flat[i].size()];
                ON_2dVector in(-(b - a).y, (b - a).x);
                if (!in.Unitize()) continue;
                const ON_2dPoint mid = 0.5 * (a + b);
                tries.push_back(mid + 10 * m_tol * in);
                tries.push_back(mid - 10 * m_tol * in);
            }
        }
        ON_3dPoint inner = ON_3dPoint::UnsetPoint;
        for (const auto& q : tries) {
            if (!inside2d(flat[i], q)) continue;
            bool inHole = false;
            for (size_t j = 0; j < loops.size() && !inHole; ++j)
                if (parent[j] == int(i) && depth[j] % 2 && inside2d(flat[j], q)) inHole = true;
            if (inHole) continue;
            inner = plane.PointAt(q.x, q.y);
            break;
        }
        if (!inner.IsValid()) continue;
        if (m.insideSolid(inner)) sections.push_back(std::move(s));
    }
    // Sides by where each face lies.
    for (int f = 0; f < int(m.m_f.size()); ++f) {
        if (!m.m_f[size_t(f)].alive) continue;
        double lo = 1e300, hi = -1e300;
        for (const auto& loop : m.faceLoops(f))
            for (int v : loop) {
                const double t = plane.DistanceTo(m.point(v));
                lo = std::min(lo, t), hi = std::max(hi, t);
            }
        SketchModel& to = (lo + hi) >= 0 ? front : back;
        copyFace(to, m, f, m.m_f[size_t(f)].normal);
    }
    for (const auto& s : sections) {
        front.addFaceRaw(s.outer, s.holes, -plane.zaxis);
        back.addFaceRaw(s.outer, s.holes, plane.zaxis);
    }
    for (int e = 0; e < int(m.m_e.size()); ++e) {
        const Edge& E = m.m_e[size_t(e)];
        if (!E.alive || !m.facesOfEdge(e).empty()) continue;
        SketchModel& to = plane.DistanceTo(0.5 * (m.point(E.v[0]) + m.point(E.v[1]))) >= 0 ? front : back;
        const int a = to.vertexFor(m.point(E.v[0])), b = to.vertexFor(m.point(E.v[1]));
        if (a != b && to.findEdge(a, b) < 0) to.newEdgeRaw(a, b);
    }
    return front.edgeCount() > 0 && back.edgeCount() > 0;
}

// ---------------------------------------------------------------- groups

bool isSketchGroup(const Object& o)
{
    if (!isSketchObject(o)) return false;
    ON_wString s;
    return o.geometry->GetUserString(kSketchGroupKey, s) && !s.IsEmpty();
}

bool setSketchGroup(Document& doc, std::uint64_t id, bool group)
{
    const Object* o = doc.find(id);
    if (!o || !isSketchObject(*o)) return false;
    if (isSketchGroup(*o) == group) return true;
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
    if (!g) return false;
    g->SetUserString(kSketchGroupKey, group ? L"1" : nullptr);
    return doc.replace(id, *g);
}

}  // namespace dn
