// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Boolean.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>

#include "core/CurveMath.h"
#include "core/DirectEdit.h"
#include "core/Interrupt.h"
#include "core/MergeFaces.h"
#include "core/Measure.h"
#include "core/Cutting.h"
#include "core/Meshing.h"
#include "core/SplitBrep.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// ---------------------------------------------------------------- inside or outside

// Winding number of a closed triangle mesh around p: about +-1 inside, 0 outside (sum of the solid
// angles the triangles span as seen from p).
double winding(const DisplayMesh& m, const ON_3dPoint& p)
{
    double sum = 0;
    auto tri = [&](int i, int j, int k) {
        const ON_3dVector a = m.vertices[size_t(i)] - p, b = m.vertices[size_t(j)] - p, c = m.vertices[size_t(k)] - p;
        const double la = a.Length(), lb = b.Length(), lc = c.Length();
        const double num = a * ON_CrossProduct(b, c);
        const double den = la * lb * lc + (a * b) * lc + (a * c) * lb + (b * c) * la;
        sum += 2 * std::atan2(num, den);
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return sum / (4 * ON_PI);
}

MeshSettings fineMesh(const ON_Brep& b, double tol)
{
    MeshSettings s;
    s.maxDeviation = std::max(tol, 2e-4 * b.BoundingBox().Diagonal().Length());
    s.maxAngle = 5;
    s.maxGridPoints = 100000;  // it is only asked which side of it a point is
    return s;
}

// Coarse enough to be quick, for points well away from the surface (most of them); points near it ask
// the fine mesh.
MeshSettings coarseMesh(const ON_Brep& b, double tol)
{
    MeshSettings s;
    s.maxDeviation = std::max(tol, 2e-3 * b.BoundingBox().Diagonal().Length());
    s.maxAngle = 12;
    return s;
}

// Signed volume of a closed mesh: positive when its faces face out.
double signedVolume(const DisplayMesh& m)
{
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)]));
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v / 6;
}

// A face's trims in its (u, v), as polygons.
std::vector<std::vector<ON_2dPoint>> trimPolygons(const ON_BrepFace& f)
{
    std::vector<std::vector<ON_2dPoint>> out;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        std::vector<ON_2dPoint> poly;
        for (int ti = 0; ti < l->TrimCount(); ++ti) {
            const ON_BrepTrim* t = l->Trim(ti);
            if (!t) continue;
            const ON_Interval d = t->Domain();
            const int n = 48;
            for (int i = 0; i < n; ++i) {
                const ON_3dPoint q = t->PointAt(d.ParameterAt(double(i) / n));
                poly.push_back(ON_2dPoint(q.x, q.y));
            }
        }
        if (poly.size() >= 3) out.push_back(std::move(poly));
    }
    return out;
}

bool insidePolys(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& q)
{
    bool in = false;
    for (const auto& poly : loops)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
            if ((poly[i].y > q.y) != (poly[j].y > q.y) &&
                q.x < (poly[j].x - poly[i].x) * (q.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                in = !in;
    return in;
}

ON_3dVector frontNormal(const ON_BrepFace& f, double u, double v)
{
    ON_3dVector n = f.SurfaceOf()->NormalAt(u, v);
    return f.m_bRev ? -n : n;
}

// A point well inside a face (away from its trims), with the face's normal there.
struct Probe {
    bool ok = false;
    ON_3dPoint p;
    ON_3dVector n;
};

Probe probe(const ON_BrepFace& f)
{
    Probe out;
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return out;
    const auto loops = trimPolygons(f);
    if (loops.empty()) return out;
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (const auto& poly : loops)
        for (const auto& q : poly) {
            lo.x = std::min(lo.x, q.x), lo.y = std::min(lo.y, q.y);
            hi.x = std::max(hi.x, q.x), hi.y = std::max(hi.y, q.y);
        }
    // Distances in (u, v) scaled to space (roughly), so "far from the trims" means far on the surface.
    double su = 0, sv = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            ON_3dPoint p;
            ON_3dVector du, dv;
            s->Ev1Der(lo.x + (hi.x - lo.x) * (i + 0.5) / 3, lo.y + (hi.y - lo.y) * (j + 0.5) / 3, p, du, dv);
            su = std::max(su, du.Length());
            sv = std::max(sv, dv.Length());
        }
    if (su <= 0) su = 1;
    if (sv <= 0) sv = 1;
    auto clearance = [&](const ON_2dPoint& q) {
        double best = 1e300;
        for (const auto& poly : loops)
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
                const ON_2dPoint a((poly[j].x - q.x) * su, (poly[j].y - q.y) * sv), b((poly[i].x - q.x) * su, (poly[i].y - q.y) * sv);
                const ON_2dVector d = b - a;
                const double l2 = d * d;
                const double t = l2 > 0 ? std::clamp(-(ON_2dVector(a) * d) / l2, 0.0, 1.0) : 0.0;
                best = std::min(best, (ON_2dVector(a) + t * d).Length());
            }
        return best;
    };
    double bestC = -1;
    ON_2dPoint bestQ;
    for (int n : {24, 96}) {
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                const ON_2dPoint q(lo.x + (hi.x - lo.x) * (i + 0.5) / n, lo.y + (hi.y - lo.y) * (j + 0.5) / n);
                if (!insidePolys(loops, q)) continue;
                const double c = clearance(q);
                if (c > bestC) bestC = c, bestQ = q;
            }
        if (bestC > 0) break;
    }
    if (bestC <= 0) {
        // Card DCUT-4: a long thin piece (the strip a groove round an object leaves on a big face) falls between the grid's
        // points: try points stepped in, a little and less, from the middle of each side of its trims.
        for (const auto& poly : loops)
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
                const ON_2dVector d((poly[i].x - poly[j].x) * su, (poly[i].y - poly[j].y) * sv);
                const double len = d.Length();
                if (!(len > 0)) continue;
                const ON_2dPoint m(0.5 * (poly[i].x + poly[j].x), 0.5 * (poly[i].y + poly[j].y));
                for (const double f : {0.2, 0.05, 0.01, 0.002})
                    for (const double sg : {1.0, -1.0}) {
                        const ON_2dPoint q(m.x - sg * d.y * f / su, m.y + sg * d.x * f / sv);
                        if (!insidePolys(loops, q)) continue;
                        const double c = clearance(q);
                        if (c > bestC) bestC = c, bestQ = q;
                    }
            }
    }
    if (bestC <= 0) return out;
    out.ok = true;
    out.p = s->PointAt(bestQ.x, bestQ.y);
    out.n = frontNormal(f, bestQ.x, bestQ.y);
    out.n.Unitize();
    return out;
}

enum class Side { Outside, Inside, OnSame, OnOpposite, Unknown };

// The other solid, ready for asking where points are.
struct Solid {
    const ON_Brep* b = nullptr;
    double tol = 0;
    DisplayMesh mesh;   // coarse
    double deviation = 0;  // how far the coarse mesh may be from the surface
    std::optional<DisplayMesh> fine;  // made when a point near the surface needs it
    std::vector<std::vector<std::vector<ON_2dPoint>>> polys;  // per face, made when first needed
    std::vector<bool> polysMade;
};

// 2026-12-25 (card HARD, 12_sliver_walls). A piece within ten tolerances of a face of the other solid, facing the same
// way, is taken to lie ON it: faces meant to be one are often a few tolerances apart (a building worked out in metres
// and scaled to millimetres; two surfaces fitted to one shape). So a wall thinner than ten tolerances is taken for
// lying on the cutter and dropped. Taking two flat faces more than 1.5 tolerances apart as apart was tried: the test
// groups passed, and the thin walls were still not made (their pieces do not close up: points within ten tolerances
// are one point when a face is split and when the pieces are joined), so the classing is left as it was. What is new
// is that the case is seen and said: beyond this distance two faces are not in one plane, and a difference that leaves
// nothing while faces lay that far off the cutter is an error (a pocket that left walls 0.002 thick at tolerance 0.001
// gave nothing and no error; the command said "Nothing is left" and removed both solids).
double inOnePlaneWithin(double tol) { return 1.5 * tol; }

// Card 77L: a piece touching surface `g` along a line or at a point only (a groove's flat floor and the round floor of a
// ring of the same depth crossing it): the point of the piece farthest off `g`, when it is clearly off. False when the
// piece lies on `g` all over.
bool clearlyOff(const ON_BrepFace& piece, const ON_Surface& g, double tol, Probe& at)
{
    const ON_Surface* s = piece.SurfaceOf();
    if (!s || (s->IsPlanar(nullptr, tol) && g.IsPlanar(nullptr, tol))) return false;
    const auto loops = trimPolygons(piece);
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (const auto& poly : loops)
        for (const ON_2dPoint& q : poly) lo.x = std::min(lo.x, q.x), lo.y = std::min(lo.y, q.y), hi.x = std::max(hi.x, q.x), hi.y = std::max(hi.y, q.y);
    double far = 20 * tol;
    bool found = false;
    const int n = 12;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            const ON_2dPoint q(lo.x + (hi.x - lo.x) * (i + 0.5) / n, lo.y + (hi.y - lo.y) * (j + 0.5) / n);
            if (!insidePolys(loops, q)) continue;
            const ON_3dPoint p = s->PointAt(q.x, q.y);
            double u = 0, v = 0;
            const double d = nearestOnSurface(g, p, u, v);
            if (d <= far) continue;
            far = d, found = true;
            at.p = p, at.n = frontNormal(piece, q.x, q.y);
            at.n.Unitize();
        }
    return found;
}

Side sideOf(const ON_BrepFace& piece, Solid& other, double tol, double* onAt = nullptr)
{
    Probe pr = probe(piece);
    if (!pr.ok) return Side::Unknown;
    bool moved = false;

    // Lying on one of the other solid's faces (in the same plane): which way the two face.
    const double near = std::max(10 * tol, 3 * other.deviation);  // closer than this: the fine mesh decides
    double closest = 1e300;
    for (int gi = 0; gi < other.b->m_F.Count(); ++gi) {
        const ON_BrepFace& g = other.b->m_F[gi];
        ON_BoundingBox box = g.BoundingBox();
        box.m_min -= ON_3dVector(near, near, near);
        box.m_max += ON_3dVector(near, near, near);
        if (!box.IsPointIn(pr.p)) continue;
        double u = 0, v = 0;
        const double d = nearestOnSurface(*g.SurfaceOf(), pr.p, u, v);
        closest = std::min(closest, d);
        if (d > 10 * tol) continue;
        ON_3dVector ng = frontNormal(g, u, v);
        ng.Unitize();
        if (std::abs(ng * pr.n) < 0.99) continue;
        if (!other.polysMade[size_t(gi)]) {
            other.polys[size_t(gi)] = trimPolygons(g);
            other.polysMade[size_t(gi)] = true;
        }
        if (!insidePolys(other.polys[size_t(gi)], ON_2dPoint(u, v))) continue;
        if (!moved && clearlyOff(piece, *g.SurfaceOf(), tol, pr)) {  // it only touches there: asked at another point
            moved = true, closest = 1e300, gi = -1;
            continue;
        }
        if (onAt) *onAt = d;
        return ng * pr.n > 0 ? Side::OnSame : Side::OnOpposite;
    }
    if (closest < near) {
        if (!other.fine) other.fine = meshBrep(*other.b, fineMesh(*other.b, other.tol));
        return std::abs(winding(*other.fine, pr.p)) > 0.5 ? Side::Inside : Side::Outside;
    }
    return std::abs(winding(other.mesh, pr.p)) > 0.5 ? Side::Inside : Side::Outside;
}

bool keepFromA(Side s, BooleanOp op)
{
    switch (op) {
    case BooleanOp::Union: return s == Side::Outside || s == Side::OnSame;
    case BooleanOp::Intersection: return s == Side::Inside || s == Side::OnSame;
    case BooleanOp::Difference: return s == Side::Outside || s == Side::OnOpposite;
    }
    return false;
}
// Faces of b on a's boundary are never kept: where they are wanted, a's copy is.
bool keepFromB(Side s, BooleanOp op)
{
    if (op == BooleanOp::Union) return s == Side::Outside;
    return s == Side::Inside;
}

// The brep with only the faces marked.
ON_Brep onlyFaces(const ON_Brep& b, const std::vector<bool>& keep)
{
    ON_Brep r(b);
    for (int i = r.m_F.Count() - 1; i >= 0; --i)
        if (!keep[size_t(i)]) r.DeleteFace(r.m_F[i], true);
    r.Compact();
    return r;
}

std::unique_ptr<ON_Brep> copyOf(const ON_Brep& b) { return std::make_unique<ON_Brep>(b); }

}  // namespace

bool insideSolid(const ON_Brep& b, const ON_3dPoint& p)
{
    return std::abs(winding(meshBrep(b, fineMesh(b, 0.001)), p)) > 0.5;
}

namespace {

// ---- Card 77L: faces of the two solids in one plane, cut along each other's edges.
// Two faces in one plane do not meet in curves, so cutsBetween gives nothing for them, and where a neighbour of one ends
// exactly on the other its curve is found by luck only (two grooves of one depth crossing at 60 degrees: the second
// cutter's bottom lies on the first groove's floor; square on they went through, at any other angle nothing closed).
// Here the edges of the one are laid on the other, cut to the parts inside it: exact curves in space and in (u, v).
struct Imprint {
    int face = -1;
    std::unique_ptr<ON_Curve> uv, curve;
};

// The flat face's plane coordinates are its (u, v) up to an affine map: uv = o + M (p - P0).
bool affineUv(const ON_Surface& s, ON_Xform& toUv, double tol)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    ON_3dPoint P;
    ON_3dVector su, sv;
    if (!s.Ev1Der(du.Mid(), dv.Mid(), P, su, sv)) return false;
    const double a = su * su, b = su * sv, c = sv * sv, det = a * c - b * b;
    if (!(det > 1e-12 * a * c)) return false;
    const ON_3dVector ru = (c * su - b * sv) / det, rv = (a * sv - b * su) / det;  // ru . su = 1, ru . sv = 0 ...
    toUv = ON_Xform::IdentityTransformation;
    for (int k = 0; k < 3; ++k) toUv.m_xform[0][k] = ru[k], toUv.m_xform[1][k] = rv[k], toUv.m_xform[2][k] = 0;
    const ON_3dVector p0(P);
    toUv.m_xform[0][3] = du.Mid() - ru * p0, toUv.m_xform[1][3] = dv.Mid() - rv * p0, toUv.m_xform[2][3] = 0;
    for (double x : {0.0, 0.3, 1.0})
        for (double y : {0.0, 0.7, 1.0}) {
            const ON_3dPoint uv(du.ParameterAt(x), dv.ParameterAt(y), 0), q = toUv * s.PointAt(uv.x, uv.y);
            if (s.PointAt(q.x, q.y).DistanceTo(s.PointAt(uv.x, uv.y)) > 0.1 * tol) return false;  // (u, v) not affine
        }
    return true;
}

// The edges of `g`'s face gi, the parts of them inside `f`'s face fi.
void imprintOn(const ON_Brep& f, int fi, const ON_Brep& g, int gi, double tol, std::vector<Imprint>& out)
{
    const ON_BrepFace& F = f.m_F[fi];
    const ON_BrepFace& G = g.m_F[gi];
    ON_Xform toUv;
    ON_Plane pl;
    if (!affineUv(*F.SurfaceOf(), toUv, tol) || !F.SurfaceOf()->IsPlanar(&pl, tol)) return;
    std::vector<const ON_BrepEdge*> bounds;
    for (int li = 0; li < F.LoopCount(); ++li)
        for (int ti = 0; F.Loop(li) && ti < F.Loop(li)->TrimCount(); ++ti)
            if (const ON_BrepTrim* t = F.Loop(li)->Trim(ti); t && t->Edge()) bounds.push_back(t->Edge());
    const auto polys = trimPolygons(F);
    ON_Xform flat;
    flat.PlanarProjection(pl);  // within tolerance of the plane already: exactly on it
    for (int li = 0; li < G.LoopCount(); ++li)
        for (int ti = 0; G.Loop(li) && ti < G.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepTrim* t = G.Loop(li)->Trim(ti);
            const ON_BrepEdge* e = t ? t->Edge() : nullptr;
            if (!e) continue;
            ON_NurbsCurve c;
            if (!e->GetNurbForm(c) || !c.Transform(flat)) continue;
            const ON_Interval dom = c.Domain();
            std::vector<double> at{dom.Min(), dom.Max()};
            ON_BoundingBox box = c.BoundingBox();
            box.m_min -= ON_3dVector(10 * tol, 10 * tol, 10 * tol), box.m_max += ON_3dVector(10 * tol, 10 * tol, 10 * tol);
            for (const ON_BrepEdge* x : bounds) {
                ON_BoundingBox both;
                if (!both.Intersection(box, x->BoundingBox())) continue;
                for (const CurveHit& h : intersectCurves(c, *x, tol)) at.push_back(std::clamp(h.ta, dom.Min(), dom.Max()));
                for (const ON_3dPoint& p : {x->PointAtStart(), x->PointAtEnd()}) {  // where it runs along the edge, its ends
                    const double k = closestParameter(c, p);
                    if (c.PointAt(k).DistanceTo(p) <= 10 * tol) at.push_back(k);
                }
            }
            std::sort(at.begin(), at.end());
            double from = at.front();
            for (size_t k = 1; k < at.size(); ++k) {
                const double to = at[k];
                if (to - from <= 1e-9 * dom.Length() || (c.PointAt(from).DistanceTo(c.PointAt(to)) <= 10 * tol && to - from < 0.5 * dom.Length())) continue;
                const ON_3dPoint m = c.PointAt(0.5 * (from + to)), q = toUv * m;
                bool onBorder = false;
                for (const ON_BrepEdge* x : bounds)
                    onBorder = onBorder || (x->BoundingBox().MinimumDistanceTo(m) <= 10 * tol && x->PointAt(closestParameter(*x, m)).DistanceTo(m) <= 10 * tol);
                if (!onBorder && insidePolys(polys, ON_2dPoint(q.x, q.y))) {
                    auto piece = std::make_unique<ON_NurbsCurve>(c);
                    if ((from <= dom.Min() && to >= dom.Max()) || piece->Trim(ON_Interval(from, to))) {
                        auto uv = std::make_unique<ON_NurbsCurve>(*piece);
                        if (uv->Transform(toUv) && uv->ChangeDimension(2)) out.push_back({fi, std::move(uv), std::move(piece)});
                    }
                }
                from = to;
            }
        }
}

// Whether a curve lies along one of a face's edges (its ends and middle on it).
bool runsAlongEdgeOf(const ON_Curve& c, const ON_Brep& g, int gi, double tol)
{
    const ON_BrepFace& G = g.m_F[gi];
    const ON_Interval d = c.Domain();
    for (int li = 0; li < G.LoopCount(); ++li)
        for (int ti = 0; G.Loop(li) && ti < G.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepTrim* t = G.Loop(li)->Trim(ti);
            const ON_BrepEdge* e = t ? t->Edge() : nullptr;
            if (!e) continue;
            bool on = true;
            for (double x : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                const ON_3dPoint p = c.PointAt(d.ParameterAt(x));
                if (!(on = on && e->PointAt(closestParameter(*e, p)).DistanceTo(p) <= 10 * tol)) break;
            }
            if (on) return true;
        }
    return false;
}

// `coplanar`: pairs of faces (a's, b's) in one plane, imprinted on each other (none: as the solids' curves come).
BooleanResult ownBooleanSolids(const ON_Brep& a, const ON_Brep& b, BooleanOp op, double tol, const std::vector<std::pair<int, int>>& coplanar = {})
{
    BooleanResult out;
    if (!a.IsSolid() || !b.IsSolid()) {
        out.error = "Boolean operations need closed solids.";
        return out;
    }
    BrepCuts cuts = cutsBetween(a, b, tol);
    if (!cuts.warning.empty()) {
        out.error = "The solids touch tangentially; the result could not be made reliably.";
        return out;
    }
    std::vector<FaceCurve> ca, cb;
    std::vector<Imprint> onA, onB;
    for (const auto& [fa, fb] : coplanar) {
        imprintOn(a, fa, b, fb, tol, onA);
        imprintOn(b, fb, a, fa, tol, onB);
    }
    for (const auto& c : cuts.cuts) {
        // A curve along an imprinted edge is that edge, found less well (in pieces, with ends where there are none): the
        // imprint takes its place, on the faces in one plane and on the edge's other face, whose border it is.
        bool drop = false;
        for (const auto& [fa, fb] : coplanar)
            drop = drop || (c.faceA == fa && runsAlongEdgeOf(*c.curve, b, fb, tol)) || (c.faceB == fb && runsAlongEdgeOf(*c.curve, a, fa, tol));
        if (drop) continue;
        ca.push_back({c.faceA, c.uvA.get(), c.curve.get()});
        cb.push_back({c.faceB, c.uvB.get(), c.curve.get()});
    }
    for (const Imprint& i : onA) ca.push_back({i.face, i.uv.get(), i.curve.get()});
    for (const Imprint& i : onB) cb.push_back({i.face, i.uv.get(), i.curve.get()});
    SplitResult sa = splitFaces(a, ca, tol), sb = splitFaces(b, cb, tol);
    if (!sa.brep || !sb.brep) {
        out.error = "The solids could not be cut where they meet.";
        return out;
    }
    Solid solidA{&a, tol, meshBrep(a, coarseMesh(a, tol)), coarseMesh(a, tol).maxDeviation, std::nullopt, {}, {}};
    Solid solidB{&b, tol, meshBrep(b, coarseMesh(b, tol)), coarseMesh(b, tol).maxDeviation, std::nullopt, {}, {}};
    // The pieces keep their solid's direction (b's are turned for a difference), so the result faces
    // out when both inputs do. One facing in is turned first.
    if (signedVolume(solidA.mesh) < 0 || signedVolume(solidB.mesh) < 0) {
        ON_Brep fa(a), fb(b);
        if (signedVolume(solidA.mesh) < 0) fa.Flip();
        if (signedVolume(solidB.mesh) < 0) fb.Flip();
        return ownBooleanSolids(fa, fb, op, tol, coplanar);
    }
    solidA.polys.resize(size_t(a.m_F.Count()));
    solidA.polysMade.assign(size_t(a.m_F.Count()), false);
    solidB.polys.resize(size_t(b.m_F.Count()));
    solidB.polysMade.assign(size_t(b.m_F.Count()), false);
    out.meet = !cuts.cuts.empty();
    std::vector<bool> keepA(size_t(sa.brep->m_F.Count())), keepB(size_t(sb.brep->m_F.Count()));
    double onFarthest = 0;  // of the pieces taken to lie on the other solid's faces: the farthest off
    for (int i = 0; i < sa.brep->m_F.Count(); ++i) {
        double onAt = 0;
        const Side s = sideOf(sa.brep->m_F[i], solidB, tol, &onAt);
        onFarthest = std::max(onFarthest, onAt);
        if (s == Side::Unknown) {
            out.error = "A piece of the first solid could not be placed inside or outside the second.";
            return out;
        }
        out.meet = out.meet || s == Side::OnSame || s == Side::OnOpposite;
        keepA[size_t(i)] = keepFromA(s, op);
    }
    for (int i = 0; i < sb.brep->m_F.Count(); ++i) {
        const Side s = sideOf(sb.brep->m_F[i], solidA, tol);
        if (s == Side::Unknown) {
            out.error = "A piece of the second solid could not be placed inside or outside the first.";
            return out;
        }
        out.meet = out.meet || s == Side::OnSame || s == Side::OnOpposite;
        keepB[size_t(i)] = keepFromB(s, op);
    }
    // 2026-12-25 (card HARD, 12_void_inside): the second solid wholly inside the first, taken out, leaves a hollow: the
    // first solid's faces and the second's turned, two closed parts that share no edge, put together as one solid below.
    // (Refused until now: "a hollow inside a solid is not made yet".) The two do meet: the first is not as it was.
    if (op == BooleanOp::Difference && !out.meet && std::find(keepB.begin(), keepB.end(), true) != keepB.end()) out.meet = true;
    ON_Brep joined = onlyFaces(*sa.brep, keepA);
    ON_Brep fromB = onlyFaces(*sb.brep, keepB);
    if (op == BooleanOp::Difference) fromB.Flip();
    joined.Append(fromB);
    if (joined.m_F.Count() == 0) {
        // Nothing left (solids that do not overlap, intersected; a solid wholly inside its cutter). Not when the first
        // solid's faces were only taken to lie on the cutter's while they are more than a tolerance off them (curved
        // walls thinner than ten tolerances): that is not nothing, and it is said.
        if (op == BooleanOp::Difference && onFarthest > inOnePlaneWithin(tol)) {
            char text[64];
            std::snprintf(text, sizeof text, "%.6g", onFarthest);
            out.error = std::string("What would be left is thinner than ten tolerances: faces of the first solid lie ") + text +
                        " from the second's. Make the walls thicker, or the model's tolerance finer.";
        }
        return out;
    }
    weld(joined, 10 * tol);
    joined.SetTrimTypeFlags(true);
    for (int i = 0; i < joined.m_E.Count(); ++i) joined.m_E[i].m_tolerance = std::max(joined.m_E[i].m_tolerance, tol);
    for (int i = 0; i < joined.m_V.Count(); ++i) joined.m_V[i].m_tolerance = std::max(joined.m_V[i].m_tolerance, tol);
    ON_SimpleArray<ON_Brep*> parts;
    if (joined.GetConnectedComponents(parts, false) == 0) parts.Append(new ON_Brep(joined));
    for (int i = 0; i < parts.Count(); ++i) {
        std::unique_ptr<ON_Brep> p(parts[i]);
        if (!p) continue;
        if (!p->IsSolid()) {
            out.error = "The result could not be joined into a closed solid.";
            out.breps.clear();
            for (int j = i + 1; j < parts.Count(); ++j) delete parts[j];
            return out;
        }
        // Closed, yet not a valid brep (a trim marked as it was before its edge was welded): the document refuses it, and
        // BooleanDifference then said "Nothing is left". Marked again; still not valid: an error, and OCCT's Boolean is asked.
        if (!p->IsValid()) p->SetTrimTypeFlags(false);
        if (!p->IsValid()) {
            out.error = "The result could not be joined into a valid solid.";
            out.breps.clear();
            for (int j = i + 1; j < parts.Count(); ++j) delete parts[j];
            return out;
        }
        p->SetSolidOrientationForExperts(1);  // faces out: see the inputs' check above
        out.breps.push_back(std::move(p));
    }
    // A closed part whose faces face in is not a solid of its own: it is a hollow of the part it lies in (the hollow
    // above; a union of walls, floor and roof that close off a room). It was given as a second solid, inside out.
    if (out.breps.size() > 1) {
        std::vector<DisplayMesh> meshes;
        std::vector<double> volume;
        for (const auto& p : out.breps) {
            meshes.push_back(meshBrep(*p, coarseMesh(*p, tol)));
            volume.push_back(signedVolume(meshes.back()));
        }
        std::vector<int> into(out.breps.size(), -1);
        bool any = false;
        for (size_t i = 0; i < out.breps.size(); ++i) {
            if (!(volume[i] < 0) || out.breps[i]->m_V.Count() == 0) continue;
            const ON_3dPoint at = out.breps[i]->m_V[0].point;
            for (size_t j = 0; j < out.breps.size(); ++j)  // the smallest solid that holds it
                if (volume[j] > 0 && std::abs(winding(meshes[j], at)) > 0.5 && (into[i] < 0 || volume[j] < volume[size_t(into[i])])) into[i] = int(j);
            if (into[i] < 0) {
                out.error = "The result has a closed part facing in that lies in no solid.";
                out.breps.clear();
                return out;
            }
            any = true;
        }
        if (any) {
            for (size_t i = 0; i < out.breps.size(); ++i)
                if (into[i] >= 0) out.breps[size_t(into[i])]->Append(*out.breps[i]);
            std::vector<std::unique_ptr<ON_Brep>> kept;
            for (size_t i = 0; i < out.breps.size(); ++i) {
                if (into[i] >= 0) continue;
                out.breps[i]->SetSolidOrientationForExperts(1);
                kept.push_back(std::move(out.breps[i]));
            }
            out.breps = std::move(kept);
        }
    }
    return out;
}

}  // namespace

// Batch 32A (docs/commands/ai_native_features.md): a union DNURBS's own Boolean cannot make (coaxial parts whose faces
// lie exactly on each other: a tube and the plug filling its bore), or makes with neighbouring faces left in one plane
// (two coaxial cylinders on one base: the base in two pieces, the seam an approximate circle), is made by the Boolean
// installed with OCCT (fuse, then faces in one surface merged), when one is installed and its result is one valid
// closed solid of the same volume. Without OCCT the own result's coplanar faces are merged.
namespace {
std::atomic<bool> g_unionTidies{true};
}  // namespace
void setUnionTidies(bool on) { g_unionTidies = on; }
bool unionTidies() { return g_unionTidies; }

// ---- Card 42D (batch42_plan.md, item 1): faces in one plane.
// A cutter whose face lies exactly on a face of the solid (the "lower the south wing" box ending at the courtyard's wall,
// a split box ending at an opening's head) is where DNURBS's own Boolean most often fails: the faces in one plane are not
// cut along each other's edges, so the pieces do not join. Then (1) OCCT's Boolean, when the program has it (it treats
// faces in one plane exactly); else (2) the second solid moved a hair along its faces' outward normals (the cutter grows
// past the face) and the own Boolean tried again, said in the answer; else (3) the error says which faces and how to fix it.
namespace {

struct CoplanarFace {
    int fa = -1, fb = -1;
    ON_3dVector out;  // b's face's outward normal
    ON_Plane plane;
    double apart = 0;  // how far a's face lies from b's plane
};

bool planeOfFace(const ON_BrepFace& f, double tol, ON_Plane& pl)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s || !s->IsPlanar(&pl, tol)) return false;
    if (f.m_bRev) pl.Flip();
    return true;
}

std::vector<CoplanarFace> coplanarFaces(const ON_Brep& a, const ON_Brep& b, double tol)
{
    std::vector<CoplanarFace> out;
    const double near = 10 * tol;
    const int orient = b.SolidOrientation() < 0 ? -1 : 1;
    std::vector<std::optional<ON_Plane>> pa(size_t(a.m_F.Count()));
    for (int i = 0; i < a.m_F.Count(); ++i) {
        ON_Plane pl;
        if (planeOfFace(a.m_F[i], tol, pl)) pa[size_t(i)] = pl;
    }
    for (int j = 0; j < b.m_F.Count(); ++j) {
        ON_Plane pb;
        if (!planeOfFace(b.m_F[j], tol, pb)) continue;
        ON_BoundingBox bj = b.m_F[j].BoundingBox();
        for (int i = 0; i < a.m_F.Count(); ++i) {
            if (!pa[size_t(i)]) continue;
            const ON_Plane& p = *pa[size_t(i)];
            if (std::abs(p.zaxis * pb.zaxis) < 1 - 1e-9) continue;
            if (std::abs(p.DistanceTo(pb.origin)) > near) continue;
            ON_BoundingBox bi = a.m_F[i].BoundingBox();
            bool overlap = true;
            for (int k = 0; k < 3; ++k)
                if (bi.m_min[k] > bj.m_max[k] + near || bj.m_min[k] > bi.m_max[k] + near) overlap = false;
            if (!overlap) continue;
            ON_3dVector n = pb.zaxis * double(orient);
            n.Unitize();
            out.push_back({i, j, n, pb, std::abs(p.DistanceTo(pb.origin))});
        }
    }
    return out;
}

// "y = 12000" for a plane square to an axis, else the plane through a point with its normal.
std::string planeText(const ON_Plane& pl)
{
    char buf[160];
    const char* axis[] = {"x", "y", "z"};
    for (int k = 0; k < 3; ++k)
        if (std::abs(pl.zaxis[k]) > 1 - 1e-9) {
            std::snprintf(buf, sizeof buf, "%s = %g", axis[k], pl.origin[k]);
            return buf;
        }
    std::snprintf(buf, sizeof buf, "the plane through %g,%g,%g facing %.3g,%.3g,%.3g", pl.origin.x, pl.origin.y, pl.origin.z, pl.zaxis.x,
                  pl.zaxis.y, pl.zaxis.z);
    return buf;
}

std::string directionText(const ON_3dVector& v)
{
    const char* axis[] = {"x", "y", "z"};
    std::string out;
    for (int k = 0; k < 3; ++k)
        if (std::abs(v[k]) > 1e-9) {
            if (!out.empty()) out += " and ";
            out += (v[k] > 0 ? "+" : "-");
            out += axis[k];
        }
    return out;
}

std::string coplanarText(const std::vector<CoplanarFace>& c)
{
    std::string out;
    const size_t shown = std::min<size_t>(c.size(), 3);
    for (size_t i = 0; i < shown; ++i) {
        if (i) out += "; ";
        out += "face " + std::to_string(c[i].fb) + " of the second solid lies on face " + std::to_string(c[i].fa) + " of the first (" +
               planeText(c[i].plane) + ")";
    }
    if (c.size() > shown) out += "; and " + std::to_string(c.size() - shown) + " more";
    return out;
}

// The moves to try: along every coplanar face's outward normal together, then along each alone.
std::vector<ON_3dVector> nudgesFor(const std::vector<CoplanarFace>& c)
{
    std::vector<ON_3dVector> dirs;
    for (const auto& f : c) {
        bool seen = false;
        for (const auto& d : dirs) seen = seen || (d - f.out).Length() < 1e-6;
        if (!seen) dirs.push_back(f.out);
    }
    std::vector<ON_3dVector> out;
    if (dirs.size() > 1) {
        ON_3dVector sum(0, 0, 0);
        for (const auto& d : dirs) sum += d;
        if (sum.Length() > 1e-6) out.push_back(sum);
    }
    for (const auto& d : dirs) out.push_back(d);
    return out;
}

// How far the hair is: past the Boolean's own "near" (10 tol), far below anything drawn.
double nudgeLength(double tol) { return 50 * tol; }

DirectBooleanOp directOpOf(BooleanOp op)
{
    return op == BooleanOp::Union ? DirectBooleanOp::Union : op == BooleanOp::Difference ? DirectBooleanOp::Difference : DirectBooleanOp::Intersection;
}

bool allClosed(const std::vector<std::unique_ptr<ON_Brep>>& v)
{
    for (const auto& b : v)
        if (!b || !b->IsSolid() || !b->IsValid()) return false;
    return true;
}

// Errors worth trying again for: those faces in one plane cause (not open inputs, not a hollow).
bool retryable(const std::string& error)
{
    return error.find("closed solids") == std::string::npos && error.find("hollow") == std::string::npos;
}

std::string lengthText(double d)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", d);
    return buf;
}

// The own Boolean, and when it fails with faces in one plane, again with those imprinted on each other (card 77L).
BooleanResult ownWithImprints(const ON_Brep& a, const ON_Brep& b, BooleanOp op, double tol)
{
    BooleanResult own = ownBooleanSolids(a, b, op, tol);
    if (own.error.empty() || !retryable(own.error) || interrupted()) return own;
    std::vector<std::pair<int, int>> pairs;
    for (const CoplanarFace& c : coplanarFaces(a, b, tol)) pairs.push_back({c.fa, c.fb});
    if (pairs.empty() || pairs.size() > 200) return own;
    BooleanResult again = ownBooleanSolids(a, b, op, tol, pairs);
    again.imprinted = true;
    return again.error.empty() && allClosed(again.breps) ? std::move(again) : std::move(own);
}

}  // namespace

BooleanResult booleanSolids(const ON_Brep& a, const ON_Brep& b, BooleanOp op, double tol)
{
    if (op != BooleanOp::Union) {
        BooleanResult own = ownWithImprints(a, b, op, tol);
        if (own.error.empty() || !retryable(own.error)) return own;
        const std::vector<CoplanarFace> cop = coplanarFaces(a, b, tol);
        if (cop.empty()) {
            // Card FORMFIX: no faces in one plane, yet the pieces did not close up (a bowl carved into a body of many
            // curved patches: a cut curve along a seam between two patches left a sliver open). OCCT's Boolean, when
            // installed, is tried: kept only when every piece it gives is one valid closed solid.
            if (solidBooleaningInstalled()) {
                std::string why;
                auto r = directBoolean(a, b, directOpOf(op), tol, why);
                bool good = !r.empty() && allClosed(r);
                for (const auto& x : r) good = good && x && x->IsValid();
                if (good) {
                    BooleanResult out;
                    out.meet = true;
                    out.breps = std::move(r);
                    // (An own Boolean that left nothing because of thin walls says what it found; "make the walls
                    // thicker" is advice for when nothing is made.)
                    const size_t thinAt = own.error.find(" Make the walls thicker");
                    out.note = own.error.find("thinner than ten tolerances") != std::string::npos
                                   ? "The own Boolean does not make this (" + own.error.substr(0, thinAt) + "); made with OCCT's Boolean instead."
                                   : "The pieces did not close up (" + own.error + "); made with OCCT's Boolean instead.";
                    return out;
                }
            }
            return own;
        }
        // 2026-12-25 (card HARD, 12_sliver_walls): flat faces near each other and not in one plane (a wall or a gap
        // thinner than ten tolerances): said as that, and not nudged (a nudge is for faces in one plane).
        double nearest = 1e300, inOnePlane = 0;
        for (const CoplanarFace& c : cop) {
            if (c.apart <= inOnePlaneWithin(tol)) ++inOnePlane;
            else nearest = std::min(nearest, c.apart);
        }
        const bool thin = inOnePlane == 0;
        const std::string thinText = thin ? "faces of the two solids lie " + lengthText(nearest) + " apart, a wall or a gap thinner than ten tolerances (" +
                                                lengthText(10 * tol) + ")"
                                          : std::string();
        if (solidBooleaningInstalled()) {
            std::string why;
            auto r = directBoolean(a, b, directOpOf(op), tol, why);
            if (!r.empty() && allClosed(r)) {
                BooleanResult out;
                out.meet = true;
                out.breps = std::move(r);
                out.note = thin ? "The own Boolean does not make this: " + thinText + "; made with OCCT's Boolean instead."
                                : "Faces lay in one plane (" + coplanarText(cop) + "); made with OCCT's Boolean, which takes them exactly.";
                return out;
            }
        }
        if (thin) {
            if (own.error.find("thinner than ten tolerances") == std::string::npos)
                own.error += " The likely cause: " + thinText + ". Make it thicker, or the model's tolerance finer, then try again.";
            return own;
        }
        const double d = nudgeLength(tol);
        for (const ON_3dVector& v : nudgesFor(cop)) {
            ON_Brep moved(b);
            moved.Translate(d * v);
            BooleanResult r = ownBooleanSolids(a, moved, op, tol);
            if (!r.error.empty()) continue;
            r.note = "Faces lay in one plane (" + coplanarText(cop) + "); the second solid was moved " + lengthText(d) + " along " +
                     directionText(v) + " and the Boolean done again (a step that small does not show).";
            return r;
        }
        own.error += " Faces in one plane are the likely cause: " + coplanarText(cop) +
                     ". Move or size the second solid so that face passes beyond (or stops short of) the first solid's face, then try again.";
        return own;
    }
    BooleanResult own = ownWithImprints(a, b, op, tol);
    if (!unionTidies()) return own;
    // Card 77L: solids reaching only a tolerance into each other: the own Boolean leaves them apart, touching; OCCT, when it
    // makes one solid of them, is right (the kernel ladder's 02_near_tangent_1e-3).
    if (own.error.empty() && own.imprinted && own.breps.size() > 1 && solidBooleaningInstalled()) {
        std::string why;
        auto r = directBoolean(a, b, DirectBooleanOp::Union, tol, why);
        if (r.size() == 1 && allClosed(r)) {
            BooleanResult out;
            out.meet = true;
            out.breps = std::move(r);
            return out;
        }
    }
    std::unique_ptr<ON_Brep> merged;
    if (own.error.empty()) {
        if (own.breps.size() != 1) return own;  // apart: nothing to unite
        MergeFacesResult m = mergeCoplanarFaces(*own.breps[0], tol);
        if (!m.brep || m.merged == 0) return own;
        merged = std::move(m.brep);
    }
    if (solidBooleaningInstalled()) {
        std::string why;
        auto r = directBoolean(a, b, DirectBooleanOp::Union, tol, why);
        if (r.size() == 1 && r[0] && r[0]->IsSolid() && r[0]->IsValid()) {
            const double v = std::abs(brepVolumeProperties(*r[0]).size);
            const double want = own.error.empty() ? std::abs(brepVolumeProperties(*own.breps[0]).size) : v;
            if (v > 0 && std::abs(v - want) <= 1e-4 * std::max(v, want)) {
                BooleanResult out;
                out.meet = true;
                out.breps.push_back(std::move(r[0]));
                return out;
            }
        }
    }
    if (merged && merged->IsSolid() && merged->IsValid()) own.breps[0] = std::move(merged);
    return own;
}

namespace {
// Card 39C1 (39C item 6): solids whose boxes are apart (by more than `gap`) cannot meet: no need to cut them against each
// other (nine floor slabs chosen first for BooleanIntersection were united pairwise, 36 full Booleans, 8 s).
bool boxesApart(const ON_Brep& a, const ON_Brep& b, double gap)
{
    const ON_BoundingBox x = a.BoundingBox(), y = b.BoundingBox();
    if (!x.IsValid() || !y.IsValid()) return false;
    for (int k = 0; k < 3; ++k)
        if (x.m_min[k] > y.m_max[k] + gap || y.m_min[k] > x.m_max[k] + gap) return true;
    return false;
}
}  // namespace

BooleanResult booleanSets(const std::vector<const ON_Brep*>& first, const std::vector<const ON_Brep*>& second,
                          BooleanOp op, double tol)
{
    BooleanResult out;
    std::string notes;  // card 42D: how results were made when faces lay in one plane
    auto noted = [&](const std::string& n) {
        if (!n.empty() && notes.find(n) == std::string::npos) notes += (notes.empty() ? "" : " ") + n;
    };
    // Solids with the input each one still is (-1 once changed).
    struct Item {
        std::unique_ptr<ON_Brep> b;
        int from = -1;
    };
    auto items = [](const std::vector<const ON_Brep*>& v, int offset) {
        std::vector<Item> c;
        for (size_t i = 0; i < v.size(); ++i) c.push_back({copyOf(*v[i]), offset + int(i)});
        return c;
    };
    auto unite = [&](std::vector<Item> in, bool& meet, std::string& error) {
        std::vector<Item> acc;
        for (auto& item : in) {
            Item pending = std::move(item);
            // Merge it into each solid so far that it meets; those it does not meet stay as they are.
            std::vector<Item> rest;
            for (auto& r : acc) {
                if (boxesApart(*r.b, *pending.b, 10 * tol)) {
                    rest.push_back(std::move(r));
                    continue;
                }
                BooleanResult u = booleanSolids(*r.b, *pending.b, BooleanOp::Union, tol);
                noted(u.note);
                if (!u.error.empty()) {
                    error = u.error;
                    return std::vector<Item>{};
                }
                if (u.breps.size() == 1) {
                    meet = true;
                    pending = {std::move(u.breps[0]), -1};
                } else {
                    rest.push_back(std::move(r));
                }
            }
            rest.push_back(std::move(pending));
            acc = std::move(rest);
        }
        return acc;
    };
    auto finish = [&](std::vector<Item> v) {
        for (auto& i : v) {
            out.breps.push_back(std::move(i.b));
            out.unchanged.push_back(i.from);
        }
        out.note = notes;
    };
    if (op == BooleanOp::Union) {
        std::vector<Item> all = items(first, 0), more = items(second, int(first.size()));
        for (auto& m : more) all.push_back(std::move(m));
        auto r = unite(std::move(all), out.meet, out.error);
        if (out.error.empty()) finish(std::move(r));
        return out;
    }
    if (op == BooleanOp::Difference) {
        // Each cutter in turn from every solid; the error of the first that fails, nothing changed.
        auto cutEach = [&](const std::vector<const ON_Brep*>& cutters, bool& meet, std::string& error) {
            std::vector<Item> acc = items(first, 0);
            for (const ON_Brep* cutter : cutters) {
                std::vector<Item> next;
                for (auto& a : acc) {
                    if (boxesApart(*a.b, *cutter, 10 * tol)) {
                        next.push_back(std::move(a));  // out of reach: as it was
                        continue;
                    }
                    BooleanResult d = booleanSolids(*a.b, *cutter, BooleanOp::Difference, tol);
                    noted(d.note);
                    if (!d.error.empty()) {
                        error = d.error;
                        return std::vector<Item>{};
                    }
                    meet = meet || d.meet;
                    if (!d.meet && d.breps.size() == 1) {
                        next.push_back(std::move(a));  // untouched: keep it as it was
                        continue;
                    }
                    for (auto& r : d.breps) next.push_back({std::move(r), -1});
                }
                acc = std::move(next);
            }
            return acc;
        };
        // Batch 31C (docs/commands/ai_native_plan_check.md): several cutters are united first, so cutters that touch
        // or overlap (a slot: a box and two cylinders tangent to it) cut as one, and cutters that only together reach
        // out of the solid (a room's inside with its door and window openings) are not taken for a hollow. When the
        // cutters cannot be united, or the united cutter fails, they cut one by one as before.
        if (second.size() > 1) {
            bool unitedMeet = false;
            std::string unitedError;
            std::vector<Item> united = unite(items(second, int(first.size())), unitedMeet, unitedError);
            if (unitedError.empty() && united.size() > 1) {
                // Card 75B (L99): many separate cutters (a perforated plate, stone seats) cut one after another made each
                // cut slower than the last (30 holes: about 12 s); all of them as one brep of many solids are taken in one
                // Boolean (under 2 s). Each solid gets the cutters within its reach; when that fails, one by one below.
                std::vector<Item> acc;
                bool meet = false, ok = true;
                for (auto& a : items(first, 0)) {
                    ON_Brep together;
                    int reach = 0;
                    for (const auto& u : united)
                        if (!boxesApart(*a.b, *u.b, 10 * tol)) together.Append(*u.b), ++reach;
                    if (reach == 0) {
                        acc.push_back(std::move(a));  // out of reach: as it was
                        continue;
                    }
                    BooleanResult d = booleanSolids(*a.b, together, BooleanOp::Difference, tol);
                    if (!d.error.empty() || !allClosed(d.breps)) {
                        ok = false;
                        break;
                    }
                    noted(d.note);
                    meet = meet || d.meet;
                    if (!d.meet && d.breps.size() == 1) {
                        acc.push_back(std::move(a));
                        continue;
                    }
                    for (auto& r : d.breps) acc.push_back({std::move(r), -1});
                }
                if (ok) {
                    out.meet = meet;
                    finish(std::move(acc));
                    return out;
                }
            }
            if (unitedError.empty() && !united.empty()) {
                std::vector<const ON_Brep*> cutters;
                for (const auto& u : united) cutters.push_back(u.b.get());
                bool meet = false;
                std::string error;
                std::vector<Item> acc = cutEach(cutters, meet, error);
                if (error.empty()) {
                    out.meet = meet;
                    finish(std::move(acc));
                    return out;
                }
            }
        }
        bool meet = false;
        std::string error;
        std::vector<Item> acc = cutEach(second, meet, error);
        if (!error.empty()) {
            out.error = error;
            return out;
        }
        out.meet = meet;
        finish(std::move(acc));
        return out;
    }
    bool m1 = false, m2 = false;
    auto u1 = unite(items(first, 0), m1, out.error);
    if (!out.error.empty()) return out;
    auto u2 = unite(items(second, int(first.size())), m2, out.error);
    if (!out.error.empty()) return out;
    std::vector<Item> made;
    for (auto& x : u1)
        for (auto& y : u2) {
            if (boxesApart(*x.b, *y.b, 10 * tol)) continue;  // nothing in both
            BooleanResult r = booleanSolids(*x.b, *y.b, BooleanOp::Intersection, tol);
            noted(r.note);
            if (!r.error.empty()) {
                out.error = r.error;
                return out;
            }
            out.meet = out.meet || r.meet || !r.breps.empty();
            for (auto& b : r.breps) made.push_back({std::move(b), -1});
        }
    finish(std::move(made));
    return out;
}

namespace {

std::unique_ptr<ON_Curve> dup(const ON_Curve* c) { return c ? std::unique_ptr<ON_Curve>(c->DuplicateCurve()) : nullptr; }

double toEdge(const ON_BrepEdge& e, const ON_3dPoint& p)
{
    return p.DistanceTo(e.PointAt(closestParameter(e, p)));
}

// One side of an open cutter: region `faces` of a, closed by the cap pieces along its open edges.
std::unique_ptr<ON_Brep> closeRegion(const ON_Brep& region, const std::vector<std::unique_ptr<ON_Brep>>& caps, double tol)
{
    const double near = 10 * tol;
    std::vector<const ON_BrepEdge*> open;
    for (int i = 0; i < region.m_E.Count(); ++i)
        if (region.m_E[i].m_ti.Count() == 1) open.push_back(&region.m_E[i]);
    if (open.empty()) return nullptr;
    ON_Brep joined(region);
    const int own = joined.m_F.Count();
    for (const auto& cap : caps) {
        bool touches = false;
        for (int i = 0; i < cap->m_E.Count() && !touches; ++i) {
            const ON_BrepEdge& e = cap->m_E[i];
            const ON_3dPoint mid = e.PointAt(e.Domain().Mid());
            for (const ON_BrepEdge* o : open)
                if (toEdge(*o, mid) < near) {
                    touches = true;
                    break;
                }
        }
        if (touches) joined.Append(*cap);
    }
    if (joined.m_F.Count() == own) return nullptr;
    weld(joined, near);
    // The cap pieces face whichever way the cutter did: turn each to agree with the faces it is joined to.
    std::vector<bool> settled(size_t(joined.m_F.Count()), false);
    for (int i = 0; i < own; ++i) settled[size_t(i)] = true;
    auto turned = [&](const ON_BrepTrim& t) { return t.m_bRev3d != joined.m_F[joined.m_L[t.m_li].m_fi].m_bRev; };
    for (bool changed = true; changed;) {
        changed = false;
        for (int ei = 0; ei < joined.m_E.Count(); ++ei) {
            const ON_BrepEdge& e = joined.m_E[ei];
            if (e.m_ti.Count() != 2) continue;
            const ON_BrepTrim& t0 = joined.m_T[e.m_ti[0]];
            const ON_BrepTrim& t1 = joined.m_T[e.m_ti[1]];
            const int f0 = joined.m_L[t0.m_li].m_fi, f1 = joined.m_L[t1.m_li].m_fi;
            if (settled[size_t(f0)] == settled[size_t(f1)]) continue;
            const int loose = settled[size_t(f0)] ? f1 : f0;
            if (turned(t0) == turned(t1)) joined.FlipFace(joined.m_F[loose]);
            settled[size_t(loose)] = true;
            changed = true;
        }
    }
    joined.SetTrimTypeFlags(true);
    for (int i = 0; i < joined.m_E.Count(); ++i) joined.m_E[i].m_tolerance = std::max(joined.m_E[i].m_tolerance, tol);
    for (int i = 0; i < joined.m_V.Count(); ++i) joined.m_V[i].m_tolerance = std::max(joined.m_V[i].m_tolerance, tol);
    if (!joined.IsSolid()) return nullptr;
    joined.SetSolidOrientationForExperts(1);
    return std::make_unique<ON_Brep>(joined);
}

}  // namespace

BooleanResult booleanSplit(const ON_Brep& a, const ON_Brep& cutter, double tol)
{
    BooleanResult out;
    if (!a.IsSolid()) {
        out.error = "Only closed solids can be split.";
        return out;
    }
    if (cutter.IsSolid()) {
        BooleanResult in = ownBooleanSolids(a, cutter, BooleanOp::Intersection, tol);
        BooleanResult rest = in.error.empty() ? ownBooleanSolids(a, cutter, BooleanOp::Difference, tol) : BooleanResult{};
        // Card 42D: faces in one plane: both halves made the same way (OCCT's, or the cutter moved the same hair), so they fit.
        if (!in.error.empty() || !rest.error.empty()) {
            const std::string failed = !in.error.empty() ? in.error : rest.error;
            const std::vector<CoplanarFace> cop = retryable(failed) ? coplanarFaces(a, cutter, tol) : std::vector<CoplanarFace>{};
            bool made = false;
            if (!cop.empty() && solidBooleaningInstalled()) {
                std::string why;
                auto i = directBoolean(a, cutter, DirectBooleanOp::Intersection, tol, why);
                auto d = directBoolean(a, cutter, DirectBooleanOp::Difference, tol, why);
                if (!i.empty() && !d.empty() && allClosed(i) && allClosed(d)) {
                    in = BooleanResult{}, rest = BooleanResult{};
                    in.meet = rest.meet = true;
                    in.breps = std::move(i), rest.breps = std::move(d);
                    out.note = "Faces lay in one plane (" + coplanarText(cop) + "); split with OCCT's Boolean, which takes them exactly.";
                    made = true;
                }
            }
            for (const ON_3dVector& v : made ? std::vector<ON_3dVector>{} : nudgesFor(cop)) {
                ON_Brep moved(cutter);
                moved.Translate(nudgeLength(tol) * v);
                BooleanResult i = ownBooleanSolids(a, moved, BooleanOp::Intersection, tol);
                if (!i.error.empty()) continue;
                BooleanResult d = ownBooleanSolids(a, moved, BooleanOp::Difference, tol);
                if (!d.error.empty()) continue;
                in = std::move(i), rest = std::move(d);
                out.note = "Faces lay in one plane (" + coplanarText(cop) + "); the cutter was moved " + lengthText(nudgeLength(tol)) + " along " +
                           directionText(v) + " and the split done again (a step that small does not show).";
                made = true;
                break;
            }
            if (!made) {
                out.error = failed;
                if (!cop.empty())
                    out.error += " Faces in one plane are the likely cause: " + coplanarText(cop) +
                                 ". Move or size the cutter so that face passes beyond (or stops short of) the solid's face, then try again.";
                out.meet = true;
                return out;
            }
        }
        out.meet = in.meet || rest.meet;
        if (!out.meet || in.breps.empty() || rest.breps.empty()) {
            out.error = "The cutter does not divide it.";
            return out;
        }
        for (auto& b : in.breps) out.breps.push_back(std::move(b));
        for (auto& b : rest.breps) out.breps.push_back(std::move(b));
        return out;
    }
    BrepCuts cuts = cutsBetween(a, cutter, tol);
    if (!cuts.warning.empty()) {
        out.error = "The cutter touches it tangentially; it could not be split reliably.";
        return out;
    }
    if (cuts.cuts.empty()) {
        out.error = "The cutter does not meet it.";
        return out;
    }
    out.meet = true;
    // Faces facing in: turn the solid first (its pieces then face out).
    {
        const MeshSettings s = coarseMesh(a, tol);
        if (signedVolume(meshBrep(a, s)) < 0) {
            ON_Brep fa(a);
            fa.Flip();
            return booleanSplit(fa, cutter, tol);
        }
    }
    std::vector<FaceCut> ca, cb;
    for (const auto& c : cuts.cuts) {
        FaceCut x;
        x.faceA = c.faceA;
        x.curve = dup(c.curve.get());
        x.uvA = dup(c.uvA.get());
        ca.push_back(std::move(x));
        FaceCut y;
        y.faceA = c.faceB;
        y.curve = dup(c.curve.get());
        y.uvA = dup(c.uvB.get());
        cb.push_back(std::move(y));
    }
    const BrepPieces pa = splitAlong(a, ca, tol), pb = splitAlong(cutter, cb, tol);
    if (!pa.whole || !pb.whole) {
        // Mostly a cut that ends partway across a face: the cutter stops inside.
        out.error = "The cutter does not divide it completely.";
        return out;
    }
    if (pa.regions < 2) {
        out.error = "The cutter does not divide it completely.";
        return out;
    }
    // The cutter's pieces inside a close the sides.
    Solid solidA{&a, tol, meshBrep(a, coarseMesh(a, tol)), coarseMesh(a, tol).maxDeviation, std::nullopt, {}, {}};
    solidA.polys.resize(size_t(a.m_F.Count()));
    solidA.polysMade.assign(size_t(a.m_F.Count()), false);
    std::vector<std::unique_ptr<ON_Brep>> caps;
    for (int i = 0; i < pb.whole->m_F.Count(); ++i) {
        const Side s = sideOf(pb.whole->m_F[i], solidA, tol);
        if (s == Side::Unknown) {
            out.error = "A piece of the cutter could not be placed inside or outside the solid.";
            return out;
        }
        if (s != Side::Inside) continue;
        if (ON_Brep* f = pb.whole->DuplicateFace(i, false)) caps.emplace_back(f);
    }
    if (caps.empty()) {
        out.error = "The cutter does not divide it completely.";
        return out;
    }
    for (int r = 0; r < pa.regions; ++r) {
        std::unique_ptr<ON_Brep> region = regionBrep(pa, r);
        std::unique_ptr<ON_Brep> closed = region ? closeRegion(*region, caps, tol) : nullptr;
        if (!closed) {
            out.error = "The cutter does not divide it completely.";
            out.breps.clear();
            return out;
        }
        out.breps.push_back(std::move(closed));
    }
    return out;
}

BooleanResult boolean2(const ON_Brep& a, const ON_Brep& b, Boolean2Result kind, double tol)
{
    switch (kind) {
    case Boolean2Result::Union: return booleanSolids(a, b, BooleanOp::Union, tol);
    case Boolean2Result::AMinusB: return booleanSolids(a, b, BooleanOp::Difference, tol);
    case Boolean2Result::BMinusA: return booleanSolids(b, a, BooleanOp::Difference, tol);
    case Boolean2Result::Intersection: return booleanSolids(a, b, BooleanOp::Intersection, tol);
    case Boolean2Result::Split: break;
    }
    BooleanResult out;
    for (Boolean2Result k : {Boolean2Result::AMinusB, Boolean2Result::BMinusA, Boolean2Result::Intersection}) {
        BooleanResult r = boolean2(a, b, k, tol);
        out.meet = out.meet || r.meet;
        if (!r.error.empty()) {
            out.error = r.error;
            out.breps.clear();
            return out;
        }
        for (auto& p : r.breps) out.breps.push_back(std::move(p));
    }
    return out;
}

std::vector<HeightPiece> splitAtHeights(const ON_Brep& a, std::vector<double> zs, double tol, std::string& why, std::string* note)
{
    std::vector<HeightPiece> out;
    const ON_BoundingBox bb = a.BoundingBox();
    std::sort(zs.begin(), zs.end());
    std::vector<double> cuts;
    for (double z : zs)
        if (z > bb.m_min.z + 10 * tol && z < bb.m_max.z - 10 * tol && (cuts.empty() || z > cuts.back() + 10 * tol)) cuts.push_back(z);
    auto bandOf = [&](const ON_Brep& b) {
        const ON_BoundingBox pb = b.BoundingBox();
        const double mid = 0.5 * (pb.m_min.z + pb.m_max.z);
        int n = 0;
        for (double z : zs)
            if (z < mid) ++n;
        return n;
    };
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    pieces.push_back(std::make_unique<ON_Brep>(a));
    const double m = std::max(1.0, bb.Diagonal().Length()) * 0.05 + 1;
    std::string notes;
    for (double z : cuts) {
        std::vector<std::unique_ptr<ON_Brep>> next;
        for (auto& p : pieces) {
            const ON_BoundingBox pb = p->BoundingBox();
            if (!(z > pb.m_min.z + 10 * tol && z < pb.m_max.z - 10 * tol)) {
                next.push_back(std::move(p));
                continue;
            }
            // A box from below the piece to the height: the closed cutter, so faces in one plane go to OCCT's Boolean.
            ON_Polyline pl;
            const double x0 = pb.m_min.x - m, y0 = pb.m_min.y - m, x1 = pb.m_max.x + m, y1 = pb.m_max.y + m, zb = pb.m_min.z - m;
            for (const ON_3dPoint& q : {ON_3dPoint(x0, y0, zb), ON_3dPoint(x1, y0, zb), ON_3dPoint(x1, y1, zb), ON_3dPoint(x0, y1, zb), ON_3dPoint(x0, y0, zb)})
                pl.Append(q);
            std::string w;
            std::unique_ptr<ON_Brep> cutter = extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z - zb), true, tol, w);
            if (!cutter) {
                why = "the cutting box could not be made: " + w;
                return {};
            }
            BooleanResult r = booleanSplit(*p, *cutter, tol);
            if (!r.error.empty() || r.breps.size() < 2) {
                char buf[64];
                std::snprintf(buf, sizeof buf, "%g", z);
                why = std::string("the cut at z = ") + buf + " failed: " + (r.error.empty() ? "it did not divide the solid." : r.error);
                return {};
            }
            if (!r.note.empty() && notes.find(r.note) == std::string::npos) notes += (notes.empty() ? "" : " ") + r.note;
            for (auto& q : r.breps) next.push_back(std::move(q));
        }
        pieces = std::move(next);
    }
    for (auto& p : pieces) {
        const int band = bandOf(*p);
        out.push_back({std::move(p), band});
    }
    std::stable_sort(out.begin(), out.end(), [](const HeightPiece& x, const HeightPiece& y) { return x.band < y.band; });
    if (note) *note = notes;
    return out;
}

}  // namespace dn
