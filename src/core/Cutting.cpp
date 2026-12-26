// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Cutting.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "core/CurveTools.h"
#include "core/Meshing.h"
#include "core/SplitBrep.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The point at a position (segment units) along `c`.
ON_3dPoint pointAtPosition(const ON_Curve& c, double pos, double tol)
{
    auto segs = explodeCurve(c, tol);
    if (segs.empty()) return ON_3dPoint::UnsetPoint;
    const int k = std::clamp(int(std::floor(pos)), 0, int(segs.size()) - 1);
    const ON_Interval d = segs[size_t(k)]->Domain();
    return segs[size_t(k)]->PointAt(d.ParameterAt(std::clamp(pos - k, 0.0, 1.0)));
}

// A flat face of `b` that `c` lies in and that `dir` runs along (seen edge-on): its normal. Then a
// sweep along `dir` would lie in the face and cut nothing; along the normal it cuts along the curve.
std::optional<ON_3dVector> edgeOnFaceNormal(const ON_Curve& c, const ON_Brep& b, const ON_3dVector& dir, double tol)
{
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        ON_Plane pl;
        if (!b.m_F[fi].IsPlanar(&pl, tol)) continue;
        if (std::abs(pl.zaxis * dir) > 0.1) continue;
        bool on = true;
        const ON_Interval d = c.Domain();
        for (int i = 0; i <= 8 && on; ++i) on = std::abs(pl.DistanceTo(c.PointAt(d.ParameterAt(i / 8.0)))) <= tol;
        if (on) return pl.zaxis;
    }
    return std::nullopt;
}

// The curve swept along `dir` from far behind to far beyond `target`: a blade.
std::unique_ptr<ON_Brep> blade(const ON_Curve& c, const ON_Brep& target, ON_3dVector dir, double tol)
{
    if (!dir.Unitize()) return nullptr;
    ON_BoundingBox box = c.BoundingBox();
    box.Union(target.BoundingBox());
    const double L = 2 * box.Diagonal().Length() + 1;
    std::unique_ptr<ON_Curve> back(c.DuplicateCurve());
    if (!back || !back->Translate(-L * dir)) return nullptr;
    std::string why;
    return extrudeCurve(*back, 2 * L * dir, false, tol, why);
}

// Distance from `p` to the nearest point of `c` (by its position search).
double distanceTo(const ON_Curve& c, const ON_3dPoint& p, double tol)
{
    return pointAtPosition(c, positionNear(c, p, tol), tol).DistanceTo(p);
}

// Nearest distance from `p` to a mesh's triangles (corners and edges included).
double distanceToMesh(const DisplayMesh& m, const ON_3dPoint& p)
{
    double best = 1e300;
    auto segment = [&](const ON_3dPoint& a, const ON_3dPoint& b) {
        const ON_3dVector ab = b - a;
        const double len2 = ab * ab;
        const double t = len2 > 0 ? std::clamp(((p - a) * ab) / len2, 0.0, 1.0) : 0.0;
        best = std::min(best, (a + t * ab).DistanceTo(p));
    };
    auto tri = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) {
        // A triangle with no area (two corners on one point, as at a sphere's pole): its edges. The region tests below
        // would divide 0 by 0 there, and openNURBS measures the resulting NaN point as 0 away (markup 20261111-232957:
        // Trim took the far half of a ball away).
        const double scale = std::max({(b - a).Length(), (c - a).Length(), (c - b).Length()});
        if (ON_CrossProduct(b - a, c - a).Length() <= 1e-12 * scale * scale) {
            segment(a, b), segment(b, c), segment(a, c);
            return;
        }
        // Closest point on a triangle (by region tests).
        const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
        const double d1 = ab * ap, d2 = ac * ap;
        ON_3dPoint q;
        if (d1 <= 0 && d2 <= 0) q = a;
        else {
            const ON_3dVector bp = p - b;
            const double d3 = ab * bp, d4 = ac * bp;
            const ON_3dVector cp = p - c;
            const double d5 = ab * cp, d6 = ac * cp;
            const double vc = d1 * d4 - d3 * d2, vb = d5 * d2 - d1 * d6, va = d3 * d6 - d5 * d4;
            if (d3 >= 0 && d4 <= d3) q = b;
            else if (vc <= 0 && d1 >= 0 && d3 <= 0) q = a + (d1 / (d1 - d3)) * ab;
            else if (d6 >= 0 && d5 <= d6) q = c;
            else if (vb <= 0 && d2 >= 0 && d6 <= 0) q = a + (d2 / (d2 - d6)) * ac;
            else if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) q = b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
            else {
                const double den = 1 / (va + vb + vc);
                q = a + (vb * den) * ab + (vc * den) * ac;
            }
        }
        best = std::min(best, q.DistanceTo(p));
    };
    for (const auto& f : m.faces) {
        tri(m.vertices[size_t(f[0])], m.vertices[size_t(f[1])], m.vertices[size_t(f[2])]);
        if (f[2] != f[3]) tri(m.vertices[size_t(f[0])], m.vertices[size_t(f[2])], m.vertices[size_t(f[3])]);
    }
    return best;
}

int findRoot(std::vector<int>& parent, int i)
{
    while (parent[size_t(i)] != i) i = parent[size_t(i)] = parent[size_t(parent[size_t(i)])];
    return i;
}

}  // namespace

std::vector<double> curveCutPositions(const ON_Curve& c, const std::vector<const ON_Geometry*>& cutters, double tol)
{
    std::vector<const ON_Curve*> curves;
    std::vector<double> at;
    for (const ON_Geometry* g : cutters) {
        if (const auto* cc = ON_Curve::Cast(g)) curves.push_back(cc);
        else if (const auto* b = ON_Brep::Cast(g)) {
            for (const ON_3dPoint& p : intersectCurveBrep(c, *b, tol)) at.push_back(positionNear(c, p, tol));
        } else if (const auto* pt = ON_Point::Cast(g)) {
            const double pos = positionNear(c, pt->point, tol);
            if (pointAtPosition(c, pos, tol).DistanceTo(pt->point) <= tol) at.push_back(pos);
        }
    }
    const auto fromCurves = cutPositions(c, curves, tol);
    at.insert(at.end(), fromCurves.begin(), fromCurves.end());
    std::sort(at.begin(), at.end());
    // Without duplicates: positions whose points coincide.
    std::vector<double> out;
    ON_3dPoint last = ON_3dPoint::UnsetPoint;
    for (double t : at) {
        const ON_3dPoint p = pointAtPosition(c, t, tol);
        if (!out.empty() && (t - out.back() < 1e-9 || p.DistanceTo(last) <= tol)) continue;
        out.push_back(t);
        last = p;
    }
    // A closed curve: the end is the start.
    if (c.IsClosed() && out.size() >= 2 && pointAtPosition(c, out.back(), tol).DistanceTo(pointAtPosition(c, out.front(), tol)) <= tol)
        out.pop_back();
    return out;
}

BrepPieces cutBrep(const ON_Brep& target, const std::vector<const ON_Geometry*>& cutters, const ON_3dVector& dir, double tol)
{
    BrepPieces out;
    std::vector<FaceCut> cuts;
    for (const ON_Geometry* g : cutters) {
        std::unique_ptr<ON_Brep> made;
        const ON_Brep* with = ON_Brep::Cast(g);
        if (const auto* c = ON_Curve::Cast(g)) {
            const auto normal = edgeOnFaceNormal(*c, target, dir, tol);
            made = blade(*c, target, normal ? *normal : dir, tol);
            with = made.get();
        }
        if (!with) continue;
        BrepCuts bc = cutsBetween(target, *with, tol);
        if (!bc.warning.empty() && out.warning.empty()) out.warning = bc.warning;
        for (auto& fc : bc.cuts)
            if (fc.curve && fc.uvA) cuts.push_back(std::move(fc));
    }
    BrepPieces r = splitAlong(target, cuts, tol, true);
    if (r.warning.empty()) r.warning = out.warning;
    return r;
}

namespace {
// A face's area in its surface's (u, v), from points along its trims (outer loops counterclockwise, holes clockwise).
double uvArea(const ON_BrepFace& f)
{
    double twice = 0;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        if (!loop || (loop->m_type != ON_BrepLoop::outer && loop->m_type != ON_BrepLoop::inner)) continue;
        std::vector<ON_3dPoint> p;
        for (int ti = 0; ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            if (!t) continue;
            const int n = t->IsLinear() ? 1 : std::clamp(8 * t->SpanCount(), 16, 4096);
            for (int i = 0; i < n; ++i) p.push_back(t->PointAt(t->Domain().ParameterAt(double(i) / n)));
        }
        for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) twice += (p[j].x - p[0].x) * (p[i].y - p[0].y) - (p[i].x - p[0].x) * (p[j].y - p[0].y);
    }
    return 0.5 * twice;
}
}  // namespace

BrepPieces splitAlong(const ON_Brep& target, const std::vector<FaceCut>& cuts, double tol, bool breakAtBorder)
{
    BrepPieces out;
    out.cut = !cuts.empty();
    std::vector<FaceCurve> fcs;
    for (const auto& fc : cuts) fcs.push_back({fc.faceA, fc.uvA.get(), fc.curve.get()});
    if (cuts.empty()) {
        out.whole = std::make_unique<ON_Brep>(target);
        out.fromFace.resize(size_t(target.m_F.Count()));
        std::iota(out.fromFace.begin(), out.fromFace.end(), 0);
    } else {
        SplitResult sr = splitFaces(target, fcs, tol, {}, breakAtBorder);
        if (!sr.brep) {
            out.warning = "The surface could not be cut there.";
            return out;
        }
        // Faces lost on the way (a cut that ends inside a face makes its loops fail): refuse.
        // Batch 34B (the node batch's leftover, 300 mapped cells): a face with hundreds of holes can be more than the
        // coarse mesh triangulates (it gives up on that face), so the meshes' areas differed though nothing was lost.
        // A lost piece comes from a walk round the face's pieces that did not close (a cut ending inside the face):
        // when every walk closed, the areas' difference is the mesh's, not the cut's.
        // Card 77N: so nothing is measured when every walk closed, and else in (u, v) first, face by face: a cut that folds
        // back on itself leaves a piece of hardly any area whose mesh ran away (Retrim: 14 to 45 s, then over the node
        // editor's limits). Only faces whose pieces do not make up their area are meshed, for what share of it was lost.
        if (sr.openWalks > 0) {
            std::vector<double> was(size_t(target.m_F.Count()), 0), now(was.size(), 0);
            for (int i = 0; i < target.m_F.Count(); ++i) was[size_t(i)] = uvArea(target.m_F[i]);
            for (int i = 0; i < sr.brep->m_F.Count(); ++i)
                if (const int from = sr.fromFace[size_t(i)]; from >= 0 && size_t(from) < now.size()) now[size_t(from)] += uvArea(sr.brep->m_F[i]);
            double lost = 0;
            MeshSettings coarse;
            coarse.maxDeviation = std::max(0.01, 1e-4 * target.BoundingBox().Diagonal().Length());
            for (size_t i = 0; i < was.size(); ++i) {
                if (!(std::abs(now[i] - was[i]) > 1e-3 * std::abs(was[i]))) continue;
                std::unique_ptr<ON_Brep> face(target.DuplicateFace(int(i), false));
                if (face && was[i] != 0) lost += std::abs(now[i] / was[i] - 1) * meshBrep(*face, coarse).area();
            }
            if (lost > 0 && lost > 5e-3 * meshBrep(target, coarse).area() + tol) {  // a lost piece is far more than sampling differences
                out.warning = "The cut must run from edge to edge, or close on itself.";
                return out;
            }
        }
        out.whole = std::move(sr.brep);
        out.fromFace = std::move(sr.fromFace);
    }
    // Regions: faces joined across edges, except edges that lie along a cut: new ones between pieces of
    // a face, and edges that were there already where a cut runs along them (a disc cut out earlier).
    const ON_Brep& w = *out.whole;
    std::vector<int> parent(size_t(w.m_F.Count()));
    std::iota(parent.begin(), parent.end(), 0);
    // Card NODEGAP (2-6, 200 cells on one face): each edge was measured against every cut, 7 points each (most of the
    // split's time). A cut whose box (grown by 100 tolerances) does not hold the edge's box cannot run along it.
    std::vector<ON_BoundingBox> cutBox;
    for (const auto& fc : cuts) {
        ON_BoundingBox bb = fc.curve->BoundingBox();
        bb.m_min -= ON_3dVector(100 * tol, 100 * tol, 100 * tol);
        bb.m_max += ON_3dVector(100 * tol, 100 * tol, 100 * tol);
        cutBox.push_back(bb);
    }
    for (int ei = 0; ei < w.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = w.m_E[ei];
        if (e.m_ti.Count() < 2) continue;
        const int f0 = w.m_T[e.m_ti[0]].FaceIndexOf();
        bool along = false;
        if (!cuts.empty()) {
            const ON_Interval d = e.Domain();
            const ON_BoundingBox eb = e.BoundingBox();
            for (int k = 0; k < e.m_ti.Count() && !along; ++k) {
                const int from = out.fromFace[size_t(w.m_T[e.m_ti[k]].FaceIndexOf())];
                for (size_t ci = 0; ci < cuts.size(); ++ci) {
                    const auto& fc = cuts[ci];
                    if (fc.faceA != from || !cutBox[ci].Includes(eb)) continue;
                    // Along the cut: points spread along the edge lie on it. Batch 34B (300 mapped cells): all but one of
                    // seven, the one left within 100 tolerances: the nearest-point search on a cell's polygon corner can
                    // miss by a little (0.0102 for a limit of 0.01), and the hole was taken for part of the face round it.
                    int on = 0, near = 0;
                    for (double t : {0.1, 0.25, 0.4, 0.5, 0.6, 0.75, 0.9}) {
                        const double dist = distanceTo(*fc.curve, e.PointAt(d.ParameterAt(t)), tol);
                        on += dist <= 10 * tol;
                        near += dist <= 100 * tol;
                    }
                    along = on >= 6 && near == 7;
                    if (along) break;
                }
            }
        }
        if (along) continue;
        for (int k = 1; k < e.m_ti.Count(); ++k) {
            const int a = findRoot(parent, f0), b = findRoot(parent, w.m_T[e.m_ti[k]].FaceIndexOf());
            if (a != b) parent[size_t(b)] = a;
        }
    }
    std::vector<int> index(parent.size(), -1);
    out.region.resize(parent.size());
    for (size_t i = 0; i < parent.size(); ++i) {
        const int r = findRoot(parent, int(i));
        if (index[size_t(r)] < 0) index[size_t(r)] = out.regions++;
        out.region[i] = index[size_t(r)];
    }
    return out;
}

std::unique_ptr<ON_Brep> regionBrep(const BrepPieces& p, int region)
{
    std::vector<int> faces;
    for (size_t i = 0; i < p.region.size(); ++i)
        if (p.region[i] == region) faces.push_back(int(i));
    if (faces.empty()) return nullptr;
    std::unique_ptr<ON_Brep> b(p.whole->DuplicateFaces(int(faces.size()), faces.data(), false));
    if (b) b->Compact();
    return b;
}

std::vector<std::unique_ptr<ON_Brep>> withoutRegion(const BrepPieces& p, int region)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    std::vector<int> faces;
    for (size_t i = 0; i < p.region.size(); ++i)
        if (p.region[i] != region) faces.push_back(int(i));
    if (faces.empty()) return out;
    std::unique_ptr<ON_Brep> rest(p.whole->DuplicateFaces(int(faces.size()), faces.data(), false));
    if (!rest) return out;
    rest->Compact();
    ON_SimpleArray<ON_Brep*> parts;
    if (rest->GetConnectedComponents(parts, false) == 0) {
        out.push_back(std::move(rest));
        return out;
    }
    for (int i = 0; i < parts.Count(); ++i) out.emplace_back(parts[i]);
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a->m_F.Count() > b->m_F.Count(); });
    return out;
}

int regionAt(const BrepPieces& p, int face, const ON_3dPoint& at)
{
    // The piece nearest the point; among pieces about as near (the point on an edge between them), one
    // of the face that was clicked.
    if (!p.whole) return -1;
    int best = -1;
    double bestD = 1e300;
    bool bestOnFace = false;
    for (size_t i = 0; i < p.fromFace.size(); ++i) {
        std::unique_ptr<ON_Brep> one(p.whole->DuplicateFace(int(i), false));
        if (!one) continue;
        // Card 77N: a piece of no area (a cut that folds back on itself) is never the one meant, and its mesh can run away.
        const ON_BrepFace& f = one->m_F[0];
        if (p.fromFace.size() > 1 && std::abs(uvArea(f)) <= 1e-9 * f.Domain(0).Length() * f.Domain(1).Length()) continue;
        const double d = distanceToMesh(meshBrep(*one), at);
        const bool onFace = p.fromFace[i] == face;
        const double slack = 1e-6 * (1 + bestD);
        if (d < bestD - slack || (d <= bestD + slack && onFace && !bestOnFace)) bestD = d, best = p.region[i], bestOnFace = onFace;
    }
    return best;
}

}  // namespace dn
