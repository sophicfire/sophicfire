// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SK-PUSH (docs/commands/sketch_push_pull.md, section 7): push/pull on a closed Sketch solid cuts and joins like a
// solid. The face's swept prism is added (out) or taken away (in) on the face-edge model itself: every face of the solid
// and of the prism is split along the lines where the other's faces cross it, each piece is kept or dropped by where it
// lies (outside, inside, or on the other with the same or the opposite facing), and the pieces kept are joined into one
// model again (points that meet are one, a point on another piece's side splits that side). Pieces in one plane facing
// one way are merged across the new lines (not across lines the user drew), straight runs are healed, and the edge
// flags (soft sides of circles, hidden lines, the circle an edge is a piece of) and face colours are carried over.
//
// Card 75F (docs/commands/batch75_leftover_fixes.md, F18, F21): with Ctrl (keep the start face) too, the face's old edges
// staying as a ring; and in place: only the faces of the shell whose boxes meet the prism's are cut or dropped, the rest
// of the model stays as it is (a push on a Sketch of 2000 faces took 2.5 s when the whole model was put together again).

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <set>

#include "core/SketchModel.h"

namespace dn {

namespace {

using Seg = std::pair<ON_3dPoint, ON_3dPoint>;

double segDist(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, double* tOut = nullptr)
{
    const ON_3dVector d = b - a;
    const double l2 = d * d;
    double t = l2 > 0 ? ((p - a) * d) / l2 : 0;
    if (tOut) *tOut = t;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * d);
}

// A face as points.
struct Poly {
    std::vector<std::vector<ON_3dPoint>> loops;  // outer first
    ON_3dVector normal;
    ON_Color color = ON_Color::UnsetColor;
};

Poly polyOf(const SketchModel& m, int f)
{
    Poly p;
    for (const auto& loop : m.faceLoops(f)) {
        p.loops.emplace_back();
        for (int v : loop) p.loops.back().push_back(m.point(v));
    }
    p.normal = m.faces()[size_t(f)].normal;
    p.color = m.faces()[size_t(f)].color;
    return p;
}

ON_BoundingBox boxOf(const SketchModel& m, int f)
{
    ON_BoundingBox bb;
    for (const auto& loop : m.faceLoops(f))
        for (int v : loop) bb.Set(m.point(v), bb.IsValid());
    return bb;
}

bool boxesMeet(const ON_BoundingBox& a, const ON_BoundingBox& b, double tol)
{
    for (int i = 0; i < 3; ++i)
        if (a.m_min[i] > b.m_max[i] + tol || b.m_min[i] > a.m_max[i] + tol) return false;
    return true;
}

// How far p lies from the face's sides.
double boundaryDistance(const SketchModel& m, int f, const ON_3dPoint& p)
{
    double best = 1e300;
    for (const auto& loop : m.faceLoops(f))
        for (size_t i = 0; i < loop.size(); ++i) best = std::min(best, segDist(p, m.point(loop[i]), m.point(loop[(i + 1) % loop.size()])));
    return best;
}

// A point well inside a face (as far from its sides as a few tries find).
ON_3dPoint interiorPoint(const SketchModel& m, int f)
{
    std::vector<ON_3dPoint> tries{m.faceCenter(f)};
    const ON_3dVector n = m.faces()[size_t(f)].normal;
    for (const auto& loop : m.faceLoops(f))
        for (size_t i = 0; i < loop.size(); ++i) {
            const ON_3dPoint a = m.point(loop[i]), b = m.point(loop[(i + 1) % loop.size()]);
            ON_3dVector side = ON_CrossProduct(n, b - a);
            const double l = (b - a).Length();
            if (!side.Unitize() || l <= 0) continue;
            for (double t : {0.5, 0.25, 0.75})
                for (double k : {0.25, 0.05, 0.01, 0.001}) {
                    const ON_3dPoint mid = a + t * (b - a);
                    tries.push_back(mid + k * l * side);
                    tries.push_back(mid - k * l * side);
                }
        }
    ON_3dPoint best = ON_3dPoint::UnsetPoint;
    double bd = -1;
    for (const auto& q : tries) {
        if (!m.pointInFace(f, q)) continue;
        const double d = boundaryDistance(m, f, q);
        if (d > bd) bd = d, best = q;
    }
    return best.IsValid() ? best : m.faceCenter(f);
}

// Where a point lies against a closed solid of faces.
enum class Where { Out, In, OnSame, OnOpposite };

// `only` (card 75F): the faces of `y` that count (the shell's), all when null.
Where classify(const SketchModel& y, const ON_3dPoint& q, const ON_3dVector& n, const std::vector<char>* only = nullptr)
{
    const double tol = y.tolerance();
    auto use = [&](int h) { return y.faces()[size_t(h)].alive && (!only || (size_t(h) < only->size() && (*only)[size_t(h)])); };
    for (int h = 0; h < int(y.faces().size()); ++h) {
        if (!use(h)) continue;
        if (std::abs(y.facePlane(h).DistanceTo(q)) > 2 * tol) continue;
        if (!y.pointInFace(h, q)) continue;
        return y.faces()[size_t(h)].normal * n > 0 ? Where::OnSame : Where::OnOpposite;
    }
    // Crossings of a ray; a ray through a side or a corner (too near to tell) is tried again another way.
    static const std::array<ON_3dVector, 6> dirs{ON_3dVector(0.5773, 0.6123, 0.5410), ON_3dVector(-0.6421, 0.3317, 0.6912),
                                                 ON_3dVector(0.2711, -0.7313, -0.6258), ON_3dVector(-0.3119, -0.5417, 0.7807),
                                                 ON_3dVector(0.8123, -0.1931, 0.5503), ON_3dVector(-0.4409, 0.8327, -0.3349)};
    int votesIn = 0, votesOut = 0;
    for (ON_3dVector dir : dirs) {
        dir.Unitize();
        int hits = 0;
        bool unsure = false;
        for (int h = 0; h < int(y.faces().size()) && !unsure; ++h) {
            if (!use(h)) continue;
            const ON_Plane pl = y.facePlane(h);
            const double den = dir * pl.zaxis;
            if (std::abs(den) < 1e-9) continue;
            const double t = ((pl.origin - q) * pl.zaxis) / den;
            if (t <= tol) continue;
            const ON_3dPoint x = q + t * dir;
            if (boundaryDistance(y, h, x) <= 10 * tol) {
                unsure = true;
                break;
            }
            if (y.pointInFace(h, x)) ++hits;
        }
        if (unsure) continue;
        return hits % 2 ? Where::In : Where::Out;
    }
    (void)votesIn;
    (void)votesOut;
    return Where::Out;
}

// Parameters (along `dir`) where a face's sides cross a plane, with the points: paired up, the pieces of the planes'
// common line inside the face.
std::vector<std::pair<double, ON_3dPoint>> crossings(const SketchModel& m, int f, const ON_Plane& plane, const ON_3dVector& dir)
{
    const double tol = m.tolerance();
    std::vector<std::pair<double, ON_3dPoint>> hits;
    for (const auto& loop : m.faceLoops(f))
        for (size_t i = 0; i < loop.size(); ++i) {
            const ON_3dPoint a = m.point(loop[i]), b = m.point(loop[(i + 1) % loop.size()]);
            double da = plane.DistanceTo(a), db = plane.DistanceTo(b);
            if (std::abs(da) <= tol) da = 0;
            if (std::abs(db) <= tol) db = 0;
            if ((da > 0) == (db > 0)) continue;
            const ON_3dPoint x = da == 0 ? a : (db == 0 ? b : a + (da / (da - db)) * (b - a));
            hits.emplace_back((x - ON_3dPoint::Origin) * dir, x);
        }
    std::sort(hits.begin(), hits.end(), [](const auto& p, const auto& q) { return p.first < q.first; });
    return hits;
}

// The pieces of the line two faces' planes share that lie in both faces.
std::vector<Seg> faceFaceCut(const SketchModel& a, int fa, const SketchModel& b, int fb)
{
    std::vector<Seg> out;
    const double tol = a.tolerance();
    ON_3dVector dir = ON_CrossProduct(a.faces()[size_t(fa)].normal, b.faces()[size_t(fb)].normal);
    if (!dir.Unitize()) return out;
    const auto ha = crossings(a, fa, b.facePlane(fb), dir);
    const auto hb = crossings(b, fb, a.facePlane(fa), dir);
    for (size_t i = 0; i + 1 < ha.size(); i += 2)
        for (size_t j = 0; j + 1 < hb.size(); j += 2) {
            const auto& s0 = ha[i].first > hb[j].first ? ha[i] : hb[j];
            const auto& s1 = ha[i + 1].first < hb[j + 1].first ? ha[i + 1] : hb[j + 1];
            if (s1.first - s0.first <= tol) continue;
            out.emplace_back(s0.second, s1.second);
        }
    return out;
}

// A face split along segments in its plane: the pieces inside it, facing as it does.
std::vector<Poly> splitFace(const SketchModel& m, int f, const std::vector<Seg>& segs)
{
    const Poly whole = polyOf(m, f);
    if (segs.empty()) return {whole};
    SketchModel t(m.tolerance(), m.angleTolerance());
    std::vector<std::vector<ON_3dPoint>> holes(whole.loops.begin() + 1, whole.loops.end());
    if (t.addFaceRaw(whole.loops[0], holes, whole.normal, whole.color) < 0) return {whole};
    const ON_Plane pl = m.facePlane(f);
    for (const auto& [a, b] : segs) {
        const ON_3dPoint pa = pl.ClosestPointTo(a), pb = pl.ClosestPointTo(b);
        if (pa.DistanceTo(pb) <= m.tolerance()) continue;
        t.addEdge(pa, pb);
    }
    std::vector<Poly> out;
    for (int g = 0; g < int(t.faces().size()); ++g) {
        if (!t.faces()[size_t(g)].alive) continue;
        if (t.faceArea(g) <= m.tolerance() * m.tolerance()) continue;
        if (!m.pointInFace(f, interiorPoint(t, g))) continue;
        Poly p = polyOf(t, g);
        p.normal = whole.normal;
        p.color = whole.color;
        out.push_back(std::move(p));
    }
    return out.empty() ? std::vector<Poly>{whole} : out;
}

// An edge with its flags, to give edges lying along it the same.
struct FlaggedSeg {
    ON_3dPoint a, b;
    bool soft = false, hidden = false;
    int curve = -1;
};

bool along(const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dPoint& a, const ON_3dPoint& b, double tol)
{
    return segDist(p, a, b) <= tol && segDist(q, a, b) <= tol;
}

}  // namespace

void SketchModel::insertVertexInEdge(int e, int w)
{
    const Edge E = m_e[size_t(e)];
    const int a = E.v[0], b = E.v[1];
    insertInLoops(a, b, w);
    killEdge(e);
    for (auto [x, y] : {std::pair{a, w}, std::pair{w, b}})
        if (findEdge(x, y) < 0) {
            const int ne = newEdgeRaw(x, y, E.curve);
            m_e[size_t(ne)].soft = E.soft;
            m_e[size_t(ne)].hidden = E.hidden;
        }
}

bool SketchModel::solidPushPull(int f, double d, PushPullResult& r, bool keepStart)
{
    const double tol = m_tol;
    const int faces0 = int(m_f.size()), edges0 = int(m_e.size()), verts0 = int(m_v.size());
    // Card 75F (F21): the model's sides, the faces at each point and the edges at each point, looked up once (the model's
    // own lookups scan every face or edge, which made a push on a Sketch of a few thousand faces take seconds).
    using Side = std::pair<int, int>;
    auto sideOf = [](int a, int b) { return a < b ? Side{a, b} : Side{b, a}; };
    std::map<Side, std::vector<int>> sideFaces;
    std::map<Side, int> sideEdge;
    std::vector<std::vector<int>> facesOfVertex(m_v.size()), edgesOfVertex(m_v.size());
    for (int g = 0; g < faces0; ++g) {
        if (!m_f[size_t(g)].alive) continue;
        for (const auto& loop : faceLoops(g))
            for (size_t i = 0; i < loop.size(); ++i) {
                auto& fs = sideFaces[sideOf(loop[i], loop[(i + 1) % loop.size()])];
                if (std::find(fs.begin(), fs.end(), g) == fs.end()) fs.push_back(g);
                auto& vf = facesOfVertex[size_t(loop[i])];
                if (vf.empty() || vf.back() != g) vf.push_back(g);
            }
    }
    for (int e = 0; e < edges0; ++e) {
        const Edge& E = m_e[size_t(e)];
        if (!E.alive) continue;
        sideEdge.emplace(sideOf(E.v[0], E.v[1]), e);
        edgesOfVertex[size_t(E.v[0])].push_back(e);
        edgesOfVertex[size_t(E.v[1])].push_back(e);
    }
    auto facesBefore = [&](int e) {
        const auto it = sideFaces.find(sideOf(m_e[size_t(e)].v[0], m_e[size_t(e)].v[1]));
        return it == sideFaces.end() ? std::vector<int>{} : it->second;
    };

    // The closed shell the face is on (everything joined to it through points and edges, as connected() finds it): every
    // side of its faces between exactly two of them.
    std::vector<char> inShell(size_t(faces0), 0);
    std::vector<int> shellFaces;
    {
        std::vector<char> seen(m_v.size(), 0);
        std::deque<int> todo;
        for (const auto& loop : faceLoops(f)) todo.insert(todo.end(), loop.begin(), loop.end());
        while (!todo.empty()) {
            const int v = todo.front();
            todo.pop_front();
            if (v < 0 || seen[size_t(v)]) continue;
            seen[size_t(v)] = 1;
            for (int e : edgesOfVertex[size_t(v)]) todo.push_back(m_e[size_t(e)].v[0] == v ? m_e[size_t(e)].v[1] : m_e[size_t(e)].v[0]);
            for (int g : facesOfVertex[size_t(v)])
                if (!inShell[size_t(g)]) {
                    inShell[size_t(g)] = 1;
                    shellFaces.push_back(g);
                    for (const auto& loop : faceLoops(g)) todo.insert(todo.end(), loop.begin(), loop.end());
                }
        }
    }
    for (int g : shellFaces)
        for (const auto& loop : faceLoops(g))
            for (size_t i = 0; i < loop.size(); ++i) {
                const Side s = sideOf(loop[i], loop[(i + 1) % loop.size()]);
                if (!sideEdge.count(s) || sideFaces[s].size() != 2) return false;
            }
    const ON_3dVector n = m_f[size_t(f)].normal;
    {
        // Facing out of the solid: just behind the face is inside it.
        const ON_3dPoint q = interiorPoint(*this, f);
        const double depth = std::max(10 * tol, 1e-4 * std::sqrt(std::max(faceArea(f), 0.0)));
        if (classify(*this, q - depth * n, n, &inShell) != Where::In) return false;
    }

    // The prism the face sweeps (P), as a model of its own.
    SketchModel P(m_tol, m_angleTol);
    const ON_3dVector off = d * n;
    const Poly start = polyOf(*this, f);
    std::vector<FlaggedSeg> prismFlags;
    {
        std::vector<std::vector<ON_3dPoint>> capLoops;
        for (const auto& l : start.loops) {
            capLoops.emplace_back();
            for (const auto& p : l) capLoops.back().push_back(p + off);
        }
        P.addFaceRaw(start.loops[0], {start.loops.begin() + 1, start.loops.end()}, d > 0 ? -n : n, start.color);
        P.addFaceRaw(capLoops[0], {capLoops.begin() + 1, capLoops.end()}, d > 0 ? n : -n, start.color);
        for (const auto& loop : faceLoops(f))
            for (size_t i = 0; i < loop.size(); ++i) {
                const int prev = loop[(i + loop.size() - 1) % loop.size()], a = loop[i], b = loop[(i + 1) % loop.size()];
                const ON_3dPoint pa = point(a), pb = point(b);
                ON_3dVector wn = ON_CrossProduct(pb - pa, n);
                if (!wn.Unitize()) continue;
                P.addFaceRaw({pa, pb, pb + off, pa + off}, {}, wn);
                const auto ie = sideEdge.find(sideOf(a, b)), ie0 = sideEdge.find(sideOf(prev, a));
                const int e = ie == sideEdge.end() ? -1 : ie->second, e0 = ie0 == sideEdge.end() ? -1 : ie0->second;
                const int curve = e >= 0 ? m_e[size_t(e)].curve : -1;
                prismFlags.push_back({pa, pb, false, false, curve});
                prismFlags.push_back({pa + off, pb + off, false, false, curve});
                const bool smooth = e >= 0 && e0 >= 0 && curve >= 0 && m_e[size_t(e0)].curve == curve;
                prismFlags.push_back({pa, pa + off, smooth, false, -1});
            }
    }
    std::vector<ON_BoundingBox> boxP;
    ON_BoundingBox prismBox;
    for (int j = 0; j < int(P.m_f.size()); ++j) {
        boxP.push_back(boxOf(P, j));
        prismBox.Union(boxP.back());
    }

    // Each face of the shell near the prism split where the prism's faces cross it (and, in one plane, along their sides),
    // and each face of the prism where the shell's faces cross it. Faces of the shell away from the prism stay as they are
    // (card 75F: a box test first, so a push touches only the faces round it).
    std::vector<int> near;
    std::vector<ON_BoundingBox> boxNear;
    for (int g : shellFaces) {
        const ON_BoundingBox b = boxOf(*this, g);
        if (!boxesMeet(b, prismBox, tol)) continue;
        near.push_back(g);
        boxNear.push_back(b);
    }
    std::vector<std::vector<Seg>> segA(near.size()), segP(P.m_f.size());
    for (size_t i = 0; i < near.size(); ++i) {
        const int g = near[i];
        for (int j = 0; j < int(P.m_f.size()); ++j) {
            if (!P.m_f[size_t(j)].alive || !boxesMeet(boxNear[i], boxP[size_t(j)], tol)) continue;
            if (samePlane(facePlane(g), P.facePlane(j))) {
                for (const auto& loop : P.faceLoops(j))
                    for (size_t k = 0; k < loop.size(); ++k) segA[i].emplace_back(P.point(loop[k]), P.point(loop[(k + 1) % loop.size()]));
                for (const auto& loop : faceLoops(g))
                    for (size_t k = 0; k < loop.size(); ++k) segP[size_t(j)].emplace_back(point(loop[k]), point(loop[(k + 1) % loop.size()]));
                continue;
            }
            for (const auto& s : faceFaceCut(*this, g, P, j)) {
                segA[i].push_back(s);
                segP[size_t(j)].push_back(s);
            }
        }
    }

    // The pieces kept: out, the solid's outside the prism and the prism's outside the solid (where they lie on each
    // other: one kept when they face the same way, none when they face each other); in, the solid's outside the prism
    // and the prism's inside the solid turned round. A face of the shell kept whole and uncut stays as it is.
    const bool add = d > 0;
    struct Kept {
        Poly poly;
        bool cap = false;
    };
    std::vector<Kept> kept;
    std::vector<int> replaced;  // faces of the shell cut, or dropped
    for (size_t i = 0; i < near.size(); ++i) {
        std::vector<Poly> pieces = splitFace(*this, near[i], segA[i]);
        std::vector<Kept> mine;
        for (Poly& p : pieces) {
            SketchModel t(m_tol, m_angleTol);
            const int g = t.addFaceRaw(p.loops[0], {p.loops.begin() + 1, p.loops.end()}, p.normal);
            if (g < 0) continue;
            const Where w = classify(P, interiorPoint(t, g), p.normal);
            if (w == Where::Out || (add ? w == Where::OnSame : w == Where::OnOpposite)) mine.push_back({std::move(p), false});
        }
        if (pieces.size() == 1 && mine.size() == 1) continue;  // whole, kept
        replaced.push_back(near[i]);
        for (Kept& k : mine) kept.push_back(std::move(k));
    }
    const int capFace = 1;
    for (int j = 0; j < int(P.m_f.size()); ++j) {
        if (!P.m_f[size_t(j)].alive) continue;
        for (Poly& p : splitFace(P, j, segP[size_t(j)])) {
            SketchModel t(m_tol, m_angleTol);
            const int g = t.addFaceRaw(p.loops[0], {p.loops.begin() + 1, p.loops.end()}, p.normal);
            if (g < 0) continue;
            const Where w = classify(*this, interiorPoint(t, g), p.normal, &inShell);
            if (add ? w != Where::Out : w != Where::In) continue;
            if (!add) p.normal = -p.normal;
            kept.push_back({std::move(p), j == capFace});
        }
    }

    // Where the model changes: the prism and the faces replaced (grown a little). Only points and edges in it are looked
    // at from here on.
    ON_BoundingBox region = prismBox;
    for (int g : replaced) region.Union(boxOf(*this, g));
    region.m_min -= ON_3dVector(10 * tol, 10 * tol, 10 * tol);
    region.m_max += ON_3dVector(10 * tol, 10 * tol, 10 * tol);
    auto pointIn = [&](const ON_3dPoint& p) { return region.IsPointIn(p); };
    auto edgeIn = [&](int e) {
        const Edge& E = m_e[size_t(e)];
        ON_BoundingBox b;
        b.Set(point(E.v[0]), false);
        b.Set(point(E.v[1]), true);
        return boxesMeet(b, region, 0);
    };
    // Flags from the edges they lie along: this model's first, then the prism's; lines the user drew between faces in one
    // plane facing one way stay (and with Ctrl, the pushed face's own sides: its old edges stay as a ring).
    std::vector<FlaggedSeg> mine;
    std::vector<FlaggedSeg> drawn;
    for (int e = 0; e < edges0; ++e) {
        const Edge& E = m_e[size_t(e)];
        if (!E.alive || !edgeIn(e)) continue;
        mine.push_back({point(E.v[0]), point(E.v[1]), E.soft, E.hidden, E.curve});
        const auto fs = facesBefore(e);
        if (fs.size() != 2) continue;
        const bool ofPushed = fs[0] == f || fs[1] == f;
        if (ofPushed ? keepStart : coplanar(fs[0], fs[1]) && m_f[size_t(fs[0])].normal * m_f[size_t(fs[1])].normal > 0)
            drawn.push_back(mine.back());
    }
    // Open sides in the region before (another shell's, a face on its own): the result may have no more.
    auto badEdges = [&](bool before) {
        int bad = 0;
        for (int e = 0; e < int(m_e.size()); ++e) {
            if (!m_e[size_t(e)].alive || !edgeIn(e)) continue;
            const size_t k = before ? facesBefore(e).size() : facesOfEdge(e).size();
            if (k != 0 && k != 2) ++bad;
        }
        return bad;
    };
    const int badBefore = badEdges(true);

    // Into this model: the faces replaced go, the pieces come in (their points joined to the points there).
    SketchModel backup = *this;
    for (int g : replaced) m_f[size_t(g)].alive = false;
    std::vector<ON_3dPoint> capPoints;
    for (Kept& k : kept) {
        const int g = addFaceRaw(k.poly.loops[0], {k.poly.loops.begin() + 1, k.poly.loops.end()}, k.poly.normal, k.poly.color);
        if (g >= 0 && k.cap) capPoints.push_back(interiorPoint(*this, g));
    }
    // A point on another piece's side splits it (the pieces meet point to point).
    for (bool changed = true; changed;) {
        changed = false;
        std::vector<int> es;
        for (int e = 0; e < int(m_e.size()); ++e)
            if (m_e[size_t(e)].alive && edgeIn(e)) es.push_back(e);
        for (int v = 0; v < int(m_v.size()) && !changed; ++v) {
            if (!m_v[size_t(v)].alive || !pointIn(point(v))) continue;
            const ON_3dPoint p = point(v);
            for (int e : es) {
                const Edge& E = m_e[size_t(e)];
                if (!E.alive || E.v[0] == v || E.v[1] == v) continue;
                const ON_3dPoint a = point(E.v[0]), b = point(E.v[1]);
                if (segDist(p, a, b) > tol || p.DistanceTo(a) <= tol || p.DistanceTo(b) <= tol) continue;
                insertVertexInEdge(e, v);
                changed = true;
                break;
            }
        }
    }
    // Pieces in one plane facing one way: merged across the new lines.
    for (bool changed = true; changed;) {
        changed = false;
        for (int e = 0; e < int(m_e.size()) && !changed; ++e) {
            if (!m_e[size_t(e)].alive || !edgeIn(e)) continue;
            const auto fs = facesOfEdge(e);
            if (fs.size() != 2 || !coplanar(fs[0], fs[1]) || m_f[size_t(fs[0])].normal * m_f[size_t(fs[1])].normal <= 0) continue;
            const ON_3dPoint a = point(m_e[size_t(e)].v[0]), b = point(m_e[size_t(e)].v[1]);
            if (std::any_of(drawn.begin(), drawn.end(), [&](const FlaggedSeg& s) { return along(a, b, s.a, s.b, tol); })) continue;
            deleteEdge(e);
            changed = true;
        }
    }
    // Sides that no face uses now go (of the faces replaced, or merged away; the user's loose lines stay).
    for (int e = 0; e < int(m_e.size()); ++e)
        if (m_e[size_t(e)].alive && edgeIn(e) && (e >= edges0 || !facesBefore(e).empty()) && facesOfEdge(e).empty()) killEdge(e);
    for (int e = edges0; e < int(m_e.size()); ++e) {
        Edge& E = m_e[size_t(e)];
        if (!E.alive) continue;
        const ON_3dPoint a = point(E.v[0]), b = point(E.v[1]);
        const FlaggedSeg* src = nullptr;
        for (const auto& s : mine)
            if (along(a, b, s.a, s.b, tol)) {
                src = &s;
                break;
            }
        if (!src)
            for (const auto& s : prismFlags)
                if (along(a, b, s.a, s.b, tol)) {
                    src = &s;
                    break;
                }
        if (!src) continue;
        E.soft = src->soft;
        E.hidden = src->hidden;
        E.curve = src->curve;
    }
    for (int v = 0; v < int(m_v.size()); ++v)
        if (m_v[size_t(v)].alive && (v >= verts0 || pointIn(point(v)))) healVertex(v);
    cleanDegenerate();

    // Closed as before: no side left with one face (or more than two) where there was none.
    if (badEdges(false) > badBefore) {
        *this = std::move(backup);
        return false;
    }

    r.ok = true;
    r.distance = d;
    r.face = -1;
    for (const auto& q : capPoints) {
        const int g = faceAt(q);
        if (g >= 0 && m_f[size_t(g)].normal * n > 0) {
            r.face = g;
            break;
        }
    }
    if (r.face < 0 && d < 0) r.through = true;
    if (r.through) r.face = -1;
    // Card SK-ROUND: indices stay as they were (SketchModel's promise, which callers holding a face index rely on: the
    // grooves after the first, an opening's face): each face that went (cut, dropped, merged) gives its index to the piece
    // holding its middle, else to the first piece of it left; the pushed face's index goes to where it ended up; the other
    // new faces come after. A face that went keeps what it had (a caller may still ask a face it split, by its old index,
    // for its plane: cutGrooves does).
    {
        const double cosTol = std::cos(m_angleTol);
        std::vector<int> gone;
        for (int g = 0; g < faces0; ++g)
            if (backup.m_f[size_t(g)].alive && !m_f[size_t(g)].alive) gone.push_back(g);
        std::vector<int> slotOf(m_f.size(), -1);  // new face -> the index it takes
        std::vector<char> taken(size_t(faces0), 0);
        if (r.face >= faces0) {
            slotOf[size_t(r.face)] = f;
            taken[size_t(f)] = 1;
        } else if (r.face >= 0) {
            taken[size_t(f)] = 1;
        }
        auto samePlaneAs = [&](int g, int k) {
            const ON_3dVector gn = backup.m_f[size_t(g)].normal;
            if (m_f[size_t(k)].normal * gn < cosTol) return false;
            const ON_3dPoint o = backup.point(backup.m_f[size_t(g)].outer.front());
            return std::abs((point(m_f[size_t(k)].outer.front()) - o) * gn) <= m_tol;
        };
        for (int pass = 0; pass < 2; ++pass)
            for (int g : gone) {
                if (taken[size_t(g)]) continue;
                const ON_3dPoint q = interiorPoint(backup, g);
                for (int k = faces0; k < int(m_f.size()); ++k) {
                    if (!m_f[size_t(k)].alive || slotOf[size_t(k)] >= 0 || !samePlaneAs(g, k)) continue;
                    if (pass == 0 ? !pointInFace(k, q) : !backup.pointInFace(g, interiorPoint(*this, k))) continue;
                    slotOf[size_t(k)] = g;
                    taken[size_t(g)] = 1;
                    break;
                }
            }
        std::vector<Face> faces(m_f.begin(), m_f.begin() + faces0);
        int movedFace = r.face >= 0 && r.face < faces0 ? r.face : -1;
        for (int k = faces0; k < int(m_f.size()); ++k) {
            if (!m_f[size_t(k)].alive) continue;
            int at = slotOf[size_t(k)];
            if (at < 0) {
                at = int(faces.size());
                faces.emplace_back();
            }
            faces[size_t(at)] = m_f[size_t(k)];
            if (k == r.face) movedFace = at;
        }
        m_f = std::move(faces);
        r.face = movedFace;
    }
    return true;
}

}  // namespace dn
