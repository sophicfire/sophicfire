// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Unroll.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Measure.h"
#include "core/OffsetSrf.h"
#include "core/Rebuild.h"
#include "core/Squish.h"
#include "core/SquishBack.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

struct Grid {
    int nu = 0, nv = 0;  // cells
    std::vector<double> us, vs;
    std::vector<ON_3dPoint> P;  // (nu + 1) x (nv + 1), index i * (nv + 1) + j
    std::vector<ON_2dPoint> Q;
    double stretch = 0;
    ON_3dPoint& p(int i, int j) { return P[size_t(i * (nv + 1) + j)]; }
    ON_2dPoint& q(int i, int j) { return Q[size_t(i * (nv + 1) + j)]; }
};

// x placed from a and b (already placed) at distances ra, rb, on the side that keeps the triangle (a, b, x) turning
// the way `turn` says (+1 anticlockwise in the plane).
ON_2dPoint placeFrom(const ON_2dPoint& a, const ON_2dPoint& b, double ra, double rb, double turn)
{
    const ON_2dVector ab = b - a;
    const double d = ab.Length();
    if (d < 1e-300) return a;
    const double x = (ra * ra - rb * rb + d * d) / (2 * d);
    const double h = std::sqrt(std::max(0.0, ra * ra - x * x));
    const ON_2dVector e = ab / d, n(-e.y, e.x);
    return a + x * e + (turn >= 0 ? h : -h) * n;
}

void unfold(const ON_Surface& s, Grid& g)
{
    g.Q.assign(g.P.size(), ON_2dPoint::Origin);
    // Which way a triangle of the surface turns, seen from its normal: +1 for (i,j)->(i+1,j)->(i,j+1) when the normal
    // is Su x Sv. Placing every triangle anticlockwise in the plane keeps the layout from folding.
    auto turnOf = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& x, double u, double v) {
        const ON_3dVector n = s.NormalAt(u, v);
        return ON_CrossProduct(b - a, x - a) * n >= 0 ? 1.0 : -1.0;
    };
    g.q(0, 0) = ON_2dPoint(0, 0);
    g.q(1, 0) = ON_2dPoint(g.p(1, 0).DistanceTo(g.p(0, 0)), 0);
    for (int j = 0; j < g.nv; ++j) {
        for (int i = 0; i < g.nu; ++i) {
            const double um = 0.5 * (g.us[size_t(i)] + g.us[size_t(i + 1)]), vm = 0.5 * (g.vs[size_t(j)] + g.vs[size_t(j + 1)]);
            // The bottom edge of the cell is placed already ((i,j) and (i+1,j)); its left top (i,j+1) too unless i == 0.
            if (i == 0) {
                const ON_3dPoint &a = g.p(0, j), &b = g.p(1, j), &x = g.p(0, j + 1);
                g.q(0, j + 1) = placeFrom(g.q(0, j), g.q(1, j), x.DistanceTo(a), x.DistanceTo(b), turnOf(a, b, x, um, vm));
            }
            if (j == 0 && i > 0) {
                // The bottom row: (i+1, 0) from (i, 0) and (i, 1).
                const ON_3dPoint &a = g.p(i, 1), &b = g.p(i, 0), &x = g.p(i + 1, 0);
                g.q(i + 1, 0) = placeFrom(g.q(i, 1), g.q(i, 0), x.DistanceTo(a), x.DistanceTo(b), turnOf(a, b, x, um, vm));
            }
            // The top right (i+1, j+1) from (i+1, j) and (i, j+1).
            const ON_3dPoint &a = g.p(i + 1, j), &b = g.p(i, j + 1), &x = g.p(i + 1, j + 1);
            g.q(i + 1, j + 1) = placeFrom(g.q(i + 1, j), g.q(i, j + 1), x.DistanceTo(a), x.DistanceTo(b), turnOf(a, b, x, um, vm));
        }
    }
    // How far the edges' lengths drifted (the edges not used to place a point show it).
    g.stretch = 0;
    auto check = [&](int i0, int j0, int i1, int j1) {
        const double l3 = g.p(i0, j0).DistanceTo(g.p(i1, j1));
        if (l3 > 1e-12) g.stretch = std::max(g.stretch, std::abs(g.q(i0, j0).DistanceTo(g.q(i1, j1)) - l3) / l3);
    };
    for (int i = 0; i <= g.nu; ++i)
        for (int j = 0; j <= g.nv; ++j) {
            if (i < g.nu) check(i, j, i + 1, j);
            if (j < g.nv) check(i, j, i, j + 1);
            if (i < g.nu && j < g.nv) check(i, j, i + 1, j + 1), check(i + 1, j, i, j + 1);
        }
}

Grid gridOn(const ON_Surface& s, int nu, int nv)
{
    Grid g;
    g.nu = nu, g.nv = nv;
    for (int i = 0; i <= nu; ++i) g.us.push_back(s.Domain(0).ParameterAt(double(i) / nu));
    for (int j = 0; j <= nv; ++j) g.vs.push_back(s.Domain(1).ParameterAt(double(j) / nv));
    g.P.resize(size_t((nu + 1) * (nv + 1)));
    // A side shrunk to a point (a cone's tip, a sphere's pole): its row has nothing to lay the next one out from, so
    // the grid there is taken a hair inside; afterwards the row is put at the one point it is.
    const bool south = s.IsSingular(0), east = s.IsSingular(1), north = s.IsSingular(2), west = s.IsSingular(3);
    const double eu = 1e-5 * s.Domain(0).Length(), ev = 1e-5 * s.Domain(1).Length();
    for (int i = 0; i <= nu; ++i)
        for (int j = 0; j <= nv; ++j) {
            double u = g.us[size_t(i)], v = g.vs[size_t(j)];
            if (west && i == 0) u += eu;
            if (east && i == nu) u -= eu;
            if (south && j == 0) v += ev;
            if (north && j == nv) v -= ev;
            g.p(i, j) = s.PointAt(u, v);
        }
    unfold(s, g);
    auto collapse = [&](bool alongU, int k) {
        ON_2dVector sum(0, 0);
        const int count = alongU ? nu + 1 : nv + 1;
        for (int m = 0; m < count; ++m) sum += ON_2dVector(alongU ? g.q(m, k) : g.q(k, m));
        const ON_2dPoint mid(sum.x / count, sum.y / count);
        for (int m = 0; m < count; ++m) (alongU ? g.q(m, k) : g.q(k, m)) = mid;
    };
    if (south) collapse(true, 0);
    if (north) collapse(true, nv);
    if (west) collapse(false, 0);
    if (east) collapse(false, nu);
    return g;
}

// The layout of s on a grid fine enough to have settled: from 16 x 16, finer until its corners and middle move less
// than tol between two sizes (256 x 256 at most). `far` is set, and the coarse grid returned, where the surface is far
// from developable (a sphere: its lengths change by more than a tenth on the coarse grid already).
Grid settledGrid(const ON_Surface& s, double tol, bool& far)
{
    Grid g = gridOn(s, 16, 16);
    far = g.stretch > 0.1;
    if (far) return g;
    for (int n = 32; n <= 256; n *= 2) {
        Grid h = gridOn(s, n, n);
        double moved = 0;
        for (int i = 0; i <= g.nu; i += std::max(1, g.nu / 4))
            for (int j = 0; j <= g.nv; j += std::max(1, g.nv / 4))
                moved = std::max(moved, g.q(i, j).DistanceTo(h.q(2 * i, 2 * j)));
        g = std::move(h);
        if (moved <= tol) break;
    }
    return g;
}

// The edge over a trim on surface s: points of s along the trim, a curve through them, more points until it lies within
// tol of s along the trim between them.
std::unique_ptr<ON_Curve> edgeOver(const ON_Surface& s, const ON_Curve& trim, double tol)
{
    const ON_Interval d = trim.Domain();
    auto at = [&](double t) {
        const ON_3dPoint uv = trim.PointAt(t);
        return s.PointAt(uv.x, uv.y);
    };
    for (int n = 8; n <= 4096; n *= 2) {
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i <= n; ++i) pts.push_back(at(d.ParameterAt(double(i) / n)));
        auto c = curveThroughPoints(pts, n >= 3 ? 3 : 1, false);
        if (!c) continue;
        double worst = 0;
        for (int i = 0; i < n && worst <= tol; ++i) {
            const ON_3dPoint q = at(d.ParameterAt((i + 0.5) / n));
            worst = std::max(worst, q.DistanceTo(c->PointAt(closestParameter(*c, q))));
        }
        if (worst <= tol || n == 4096) return c;
    }
    return nullptr;
}

// A new single face on `s` with the loops of face `f` (same (u, v) trims), every trim with its own edge: the two sides
// of a seam become two edges (a cylinder unrolled has a left and a right side where it had one seam).
std::unique_ptr<ON_Brep> faceWithLoops(const ON_BrepFace& f, std::unique_ptr<ON_Surface> s, double tol)
{
    auto r = std::make_unique<ON_Brep>();
    const ON_Surface* srf = s.get();
    const int si = r->AddSurface(s.release());
    const int fi = r->NewFace(si).m_face_index;
    r->m_F[fi].m_bRev = f.m_bRev;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* L = f.Loop(li);
        if (!L) continue;
        const int nli = r->NewLoop(L->m_type, r->m_F[fi]).m_loop_index;
        const int n = L->TrimCount();
        // A trim whose edge shrinks to a point on the flat surface (a cone's tip) is a singular trim at one vertex.
        std::vector<bool> point(size_t(n), false);
        for (int i = 0; i < n; ++i) {
            const ON_Curve* c2 = L->Trim(i) ? L->Trim(i)->TrimCurveOf() : nullptr;
            if (!c2) return nullptr;
            double len = 0;
            ON_3dPoint prev = srf->PointAt(c2->PointAtStart().x, c2->PointAtStart().y);
            for (int k = 1; k <= 16; ++k) {
                const ON_3dPoint uv = c2->PointAt(c2->Domain().ParameterAt(k / 16.0)), q = srf->PointAt(uv.x, uv.y);
                len += q.DistanceTo(prev);
                prev = q;
            }
            point[size_t(i)] = len <= tol;
        }
        std::vector<int> vs;
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint uv = L->Trim(i)->PointAtStart();
            vs.push_back(r->NewVertex(srf->PointAt(uv.x, uv.y), 0.0).m_vertex_index);
        }
        for (int i = 0; i < n; ++i)
            if (point[size_t(i)]) vs[size_t((i + 1) % n)] = vs[size_t(i)];
        for (int i = 0; i < n; ++i) {
            const ON_BrepTrim* t = L->Trim(i);
            const ON_Curve* c2 = t ? t->TrimCurveOf() : nullptr;
            if (!c2) return nullptr;
            if (point[size_t(i)]) {
                const int c2i = r->AddTrimCurve(c2->DuplicateCurve());
                r->NewSingularTrim(r->m_V[vs[size_t(i)]], r->m_L[nli], ON_Surface::not_iso, c2i);
                continue;
            }
            auto c3 = edgeOver(*srf, *c2, tol);
            if (!c3) return nullptr;
            const int c3i = r->AddEdgeCurve(c3.release());
            const int c2i = r->AddTrimCurve(c2->DuplicateCurve());
            ON_BrepEdge& ne = r->NewEdge(r->m_V[vs[size_t(i)]], r->m_V[vs[size_t((i + 1) % n)]], c3i);
            ne.m_tolerance = tol;
            ON_BrepTrim& nt = r->NewTrim(ne, false, r->m_L[nli], c2i);
            nt.m_type = ON_BrepTrim::boundary;
            nt.m_tolerance[0] = nt.m_tolerance[1] = 0;
        }
    }
    r->Compact();
    r->SetTrimIsoFlags();
    r->SetTrimTypeFlags(false);
    return r->IsValid() ? std::move(r) : nullptr;
}

}  // namespace

std::unique_ptr<ON_Brep> flatFaceThrough(const ON_BrepFace& face, const std::vector<double>& us, const std::vector<double>& vs,
                                         const std::vector<std::vector<ON_3dPoint>>& Q, double tol)
{
    const int gnu = int(us.size()) - 1, gnv = int(vs.size()) - 1;
    // As few control points as keep it within tol of the layout (a cylinder's rectangle needs 4 x 4): the same count
    // both ways until it fits, then each way cut back as far as it still does.
    const int counts[] = {4, 6, 10, 18, 34, 66, 130};
    auto fitWith = [&](int cu, int cv, double& worst) {
        cu = std::min(cu, gnu / 2 + 1), cv = std::min(cv, gnv / 2 + 1);  // two grid points a span at least: no swinging between them
        auto f = fitSurfaceToGrid(us, vs, Q, cu, cv, 3);
        worst = 1e300;
        if (!f) return f;
        worst = 0;
        for (int i = 0; i <= gnu; ++i)
            for (int j = 0; j <= gnv; ++j)
                worst = std::max(worst, f->PointAt(us[size_t(i)], vs[size_t(j)]).DistanceTo(Q[size_t(i)][size_t(j)]));
        return f;
    };
    int ku = 0;
    double worst = 0, best = 1e300;
    std::unique_ptr<ON_NurbsSurface> flat;
    for (; ku < 7; ++ku) {
        auto f = fitWith(counts[ku], counts[ku], worst);
        if (f && worst < best) flat = std::move(f), best = worst;  // nothing within tol (Squish): the nearest
        if (flat && worst <= tol) break;
    }
    if (ku == 7) ku = 6;
    int kv = ku;
    for (int k = ku - 1; k >= 0; --k) {  // fewer across v?
        auto f = fitWith(counts[ku], counts[k], worst);
        if (!f || worst > tol) break;
        flat = std::move(f), kv = k;
    }
    for (int k = ku - 1; k >= 0; --k) {  // fewer across u?
        auto f = fitWith(counts[k], counts[kv], worst);
        if (!f || worst > tol) break;
        flat = std::move(f);
    }
    if (!flat) return nullptr;
    return faceWithLoops(face, std::move(flat), tol);
}

namespace {
// unrollFace, for trying a cut as well (cutIntoStrips), where only "can it be laid out, and with how much stretch" is
// asked: `areas` false leaves the two areas out (the area of the flat surface through a twisted strip's grid, 130 x 130
// control points, took 0.2 to 0.4 s: 430 tries on one example's two faces were 75 of the 87 s one changed value
// cost), and a face whose stretch is `giveUpAt` or more is not laid out at all (no brep; stretch says how much).
UnrollResult unrollFaceWith(const ON_Brep& b, int face, double tol, bool areas, double giveUpAt);
}  // namespace

UnrollResult unrollFace(const ON_Brep& b, int face, double tol) { return unrollFaceWith(b, face, tol, true, ON_DBL_MAX); }

namespace {
// 2026-12-25: the area of a one-face brep lying flat, from its loops' outlines (the area inside the outer one less
// the holes'): an integral along the edges, where brepAreaProperties goes over every span of the surface. For a flat
// surface of very many control points (a twisted strip's layout: 130 x 130, 0.4 s the other way). False where an
// outline is not closed or not flat.
bool flatFaceArea(const ON_Brep& flat, double tol, double& area)
{
    if (flat.m_F.Count() != 1) return false;
    const ON_BrepFace& f = flat.m_F[0];
    area = 0;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        std::unique_ptr<ON_Curve> c(loop ? flat.Loop3dCurve(*loop, false) : nullptr);
        MassProperties m;
        if (!c || !curveAreaProperties(*c, tol, m)) return false;
        area += loop->m_type == ON_BrepLoop::inner ? -m.size : m.size;
    }
    return area > 0;
}

UnrollResult unrollFaceWith(const ON_Brep& b, int face, double tol, bool areas, double giveUpAt)
{
    UnrollResult r;
    if (face < 0 || face >= b.m_F.Count()) return r;
    std::unique_ptr<ON_Brep> one(b.DuplicateFace(face, false));
    const ON_Surface* s = one ? one->m_F[0].SurfaceOf() : nullptr;
    if (!s) {
        r.why = "That face could not be read.";
        return r;
    }
    // Card NODEGAP: a flat face is only turned and moved into the world XY plane (its own (u, v) kept, its normal up):
    // no grid to lay out and no surface to fit (the faces of a lofted pyramid took seconds each that way).
    if (ON_Plane pl; s->IsPlanar(&pl, tol)) {
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        ON_3dPoint P;
        ON_3dVector Du, Dv;
        if (s->Ev1Der(du.Mid(), dv.Mid(), P, Du, Dv)) {
            ON_3dVector z = ON_CrossProduct(Du, Dv);
            ON_3dVector x = Du;
            if (z.Unitize() && x.Unitize()) {
                const ON_Plane frame(P, x, ON_CrossProduct(z, x));
                ON_Xform toXY;
                toXY.ChangeBasis(ON_Plane::World_xy, frame);
                auto flat = std::make_unique<ON_Brep>(*one);
                if (flat->Transform(toXY)) {
                    markSquished(*flat, 0, *s);
                    if (areas) r.areaBefore = brepAreaProperties(*one).size;
                    r.areaAfter = r.areaBefore;
                    r.brep = std::move(flat);
                    return r;
                }
            }
        }
    }
    // Finer until the layout settles: the corners and middle of the grid move less than tol between two sizes.
    bool far = false;
    Grid g = settledGrid(*s, tol, far);
    // Far from developable (a sphere): no layout keeps its lengths; said rather than laid out torn.
    if (far) {
        r.stretch = g.stretch;
        r.why = "That is not a developable surface: it cannot be unrolled without tearing or stretching. Squish can press it flat (with some stretch).";
        return r;
    }
    r.stretch = g.stretch;
    if (r.stretch >= giveUpAt) {
        r.why = "Not laid out: the lengths would change too much.";
        return r;
    }
    std::vector<std::vector<ON_3dPoint>> Q(size_t(g.nu + 1), std::vector<ON_3dPoint>(size_t(g.nv + 1)));
    for (int i = 0; i <= g.nu; ++i)
        for (int j = 0; j <= g.nv; ++j) Q[size_t(i)][size_t(j)] = ON_3dPoint(g.q(i, j).x, g.q(i, j).y, 0);
    r.brep = flatFaceThrough(one->m_F[0], g.us, g.vs, Q, tol);
    if (!r.brep) {
        r.why = r.stretch > 0.01 ? "That is not a developable surface: it cannot be unrolled without tearing or stretching. Squish can press it flat (with some stretch)."
                                 : "The flat surface could not take the face's trims.";
        return r;
    }
    markSquished(*r.brep, 0, *s);  // for SquishBack (docs/commands/squish_back.md)
    if (areas) {
        r.areaBefore = brepAreaProperties(*one).size;
        const ON_NurbsSurface* fitted = ON_NurbsSurface::Cast(r.brep->m_F[0].SurfaceOf());
        const bool large = fitted && fitted->CVCount(0) * fitted->CVCount(1) > 1500;
        if (!large || !flatFaceArea(*r.brep, tol, r.areaAfter)) r.areaAfter = brepAreaProperties(*r.brep).size;
    }
    return r;
}
}  // namespace

// ---- whole polysurfaces

namespace {

struct Laid {
    std::unique_ptr<ON_Brep> flat;  // the face unrolled, in its own place (world XY)
    ON_Xform where = ON_Xform::IdentityTransformation;  // from its own place to where it is laid
    int piece = -1;
    std::vector<ON_2dPoint> outline;  // its outer loop, laid
};

ON_2dPoint flat2(const ON_Brep& flat, double u, double v, const ON_Xform& x)
{
    ON_3dPoint p = flat.m_F[0].SurfaceOf()->PointAt(u, v);
    p.Transform(x);
    return ON_2dPoint(p.x, p.y);
}

std::vector<ON_2dPoint> outlineOf(const ON_BrepFace& f, const ON_Brep& flat, const ON_Xform& x)
{
    std::vector<ON_2dPoint> out;
    const ON_BrepLoop* L = f.OuterLoop();
    if (!L) return out;
    for (int i = 0; i < L->TrimCount(); ++i) {
        const ON_Curve* c = L->Trim(i)->TrimCurveOf();
        if (!c) continue;
        for (int k = 0; k < 16; ++k) {
            const ON_3dPoint uv = c->PointAt(c->Domain().ParameterAt(k / 16.0));
            out.push_back(flat2(flat, uv.x, uv.y, x));
        }
    }
    return out;
}

bool inside(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > p.y) != (poly[j].y > p.y) &&
            p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

// Whether two laid faces overlap (beyond touching along an edge): points of each pulled a little towards its middle
// lying inside the other.
bool overlaps(const std::vector<ON_2dPoint>& a, const std::vector<ON_2dPoint>& b)
{
    auto pulledIn = [](const std::vector<ON_2dPoint>& p) {
        ON_2dPoint c(0, 0);
        for (const auto& q : p) c += ON_2dVector(q) / double(p.size());
        std::vector<ON_2dPoint> out;
        for (const auto& q : p) out.push_back(q + 0.02 * (c - q));
        out.push_back(c);
        return out;
    };
    for (const auto& q : pulledIn(a))
        if (inside(b, q)) return true;
    for (const auto& q : pulledIn(b))
        if (inside(a, q)) return true;
    return false;
}

// The rotation and move that take p0 to q0 and the direction p0->p1 to q0->q1 (in the XY plane).
ON_Xform rigid(const ON_2dPoint& p0, const ON_2dPoint& p1, const ON_2dPoint& q0, const ON_2dPoint& q1)
{
    const double a = std::atan2(q1.y - q0.y, q1.x - q0.x) - std::atan2(p1.y - p0.y, p1.x - p0.x);
    ON_Xform turn;
    turn.Rotation(a, ON_3dVector::ZAxis, ON_3dPoint(p0.x, p0.y, 0));
    return ON_Xform::TranslationTransformation(q0.x - p0.x, q0.y - p0.y, 0) * turn;
}

// The (u, v) where trim t of b starts or ends at the end of its edge `edgeEnd` (0 the edge's start).
ON_2dPoint uvAtEdgeEnd(const ON_BrepTrim& t, int edgeEnd)
{
    const bool atTrimStart = (edgeEnd == 0) != t.m_bRev3d;
    const ON_3dPoint uv = atTrimStart ? t.PointAtStart() : t.PointAtEnd();
    return ON_2dPoint(uv.x, uv.y);
}

}  // namespace

namespace {
// Card NODEGAP: an untrimmed face that bends sharply along a line (a straight loft between two polygons: the sides of a
// pyramid unit in one face) is no smooth surface to lay out: its grid, made finer to 256 x 256, took a second and still
// failed. Such faces are cut at their kinks into strips (each flat or smooth), joined back with the other faces.
std::unique_ptr<ON_Brep> splitAtKinks(const ON_Brep& b, double tol)
{
    std::vector<std::unique_ptr<ON_Brep>> parts;
    bool any = false;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        std::vector<std::unique_ptr<ON_Surface>> strips;
        if (s && b.FaceIsSurface(fi)) {
            strips.emplace_back(s->DuplicateSurface());
            for (int dir = 0; dir < 2; ++dir) {
                std::vector<double> at;
                const ON_Interval d = s->Domain(dir);
                double t = d.Min();
                int hint[2] = {0, 0};  // a surface wants two
                while (at.size() < 256 && s->GetNextDiscontinuity(dir, ON::continuity::G1_locus_continuous, t, d.Max(), &t, hint)) at.push_back(t);
                if (at.empty()) continue;
                std::vector<std::unique_ptr<ON_Surface>> cut;
                for (auto& piece : strips) {
                    std::unique_ptr<ON_Surface> rest = std::move(piece);
                    for (double c : at) {
                        const ON_Interval pd = rest->Domain(dir);
                        if (!(c > pd.Min() + 1e-9 * pd.Length() && c < pd.Max() - 1e-9 * pd.Length())) continue;
                        ON_Surface *lo = nullptr, *hi = nullptr;
                        if (!rest->Split(dir, c, lo, hi) || !lo || !hi) {
                            delete lo;
                            delete hi;
                            continue;
                        }
                        cut.emplace_back(lo);
                        rest.reset(hi);
                    }
                    cut.push_back(std::move(rest));
                }
                strips = std::move(cut);
            }
        }
        if (strips.size() > 1) {
            any = true;
            for (auto& st : strips) {
                ON_Surface* raw = st.release();
                auto one = std::make_unique<ON_Brep>();
                if (!one->Create(raw)) {
                    delete raw;
                    return nullptr;
                }
                if (f.m_bRev) one->FlipFace(one->m_F[0]);
                parts.push_back(std::move(one));
            }
        } else {
            std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
            if (!one) return nullptr;
            parts.push_back(std::move(one));
        }
    }
    if (!any) return nullptr;
    std::vector<const ON_Brep*> raws;
    for (const auto& p : parts) raws.push_back(p.get());
    JoinBrepsResult j = joinBreps(raws, std::max(tol, 1e-6));
    if (j.breps.size() != 1 || j.used[0].size() != parts.size()) return nullptr;
    return std::move(j.breps[0]);
}
}  // namespace

namespace {
// Card NODEGAP2: a face no layout keeps the lengths of (9-5's lofted unit whose top turned against its base: a twisted
// strip) was left out. It is cut into strips, more each try and across either direction, until every strip lays out
// within kStripStretch (a narrow strip of a twisted surface is nearly developable: its stretch falls with the square of
// its width); the strips are joined back with the other faces and laid out with them. The stretch measured is reported.
constexpr double kStripStretch = 0.005;

struct Cut {
    std::unique_ptr<ON_Brep> brep;
    int faces = 0, strips = 0;
};

Cut cutIntoStrips(const ON_Brep& b, const std::vector<int>& refused, double tol)
{
    Cut out;
    std::vector<std::unique_ptr<ON_Brep>> parts;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        const bool cut = s && b.FaceIsSurface(fi) && std::find(refused.begin(), refused.end(), fi) != refused.end();
        std::vector<std::unique_ptr<ON_Brep>> best;
        double bestWorst = ON_DBL_MAX;
        if (cut)
            for (int k : {2, 3, 4, 6, 8, 12, 16, 24, 32}) {
                for (int dir = 0; dir < 2; ++dir) {
                    std::vector<std::unique_ptr<ON_Brep>> strips;
                    double worst = 0;
                    const ON_Interval d = s->Domain(dir);
                    // A try that is already no better than the best one so far is given up (it would not be taken).
                    for (int i = 0; i < k && worst < bestWorst; ++i) {
                        std::unique_ptr<ON_Surface> piece(s->DuplicateSurface());
                        if (!piece || !piece->Trim(dir, ON_Interval(d.ParameterAt(double(i) / k), d.ParameterAt(double(i + 1) / k)))) {
                            worst = ON_DBL_MAX;
                            break;
                        }
                        auto one = std::make_unique<ON_Brep>();
                        ON_Surface* raw = piece.release();
                        if (!one->Create(raw)) {
                            delete raw;
                            worst = ON_DBL_MAX;
                            break;
                        }
                        if (f.m_bRev) one->FlipFace(one->m_F[0]);
                        // No areas, and no flat surface for a strip that already makes this try no better than
                        // the best one: the same choice as with unrollFace, without what the choice does not use.
                        const UnrollResult u = unrollFaceWith(*one, 0, tol, false, bestWorst);
                        if (!u.brep) worst = ON_DBL_MAX;
                        else worst = std::max(worst, u.stretch);
                        strips.push_back(std::move(one));
                    }
                    if (worst < bestWorst) bestWorst = worst, best = std::move(strips);
                }
                if (bestWorst <= kStripStretch) break;
            }
        if (!best.empty()) {
            ++out.faces;
            out.strips += int(best.size());
            for (auto& st : best) parts.push_back(std::move(st));
        } else {
            std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
            if (!one) return {};
            parts.push_back(std::move(one));
        }
    }
    if (!out.faces) return {};
    std::vector<const ON_Brep*> raws;
    for (const auto& p : parts) raws.push_back(p.get());
    JoinBrepsResult j = joinBreps(raws, std::max(tol, 1e-6));
    if (j.breps.size() != 1 || j.used[0].size() != parts.size()) return {};
    out.brep = std::move(j.breps[0]);
    return out;
}

// approx: 0 refuses faces that are not developable, 1 squishes them, 2 first cuts them into strips.
UnrollAllResult unrollImpl(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, bool explode, double tol, int approx);
}  // namespace

UnrollAllResult unrollBrep(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, bool explode, double tol, bool approximate)
{
    return unrollImpl(b, curves, explode, tol, approximate ? 2 : 0);
}

namespace {
UnrollAllResult unrollImpl(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, bool explode, double tol, int approx)
{
    if (auto strips = splitAtKinks(b, tol)) return unrollImpl(*strips, curves, explode, tol, approx);
    UnrollAllResult r;
    const int nf = b.m_F.Count();
    std::vector<Laid> laid(static_cast<size_t>(nf));
    std::vector<int> refused;
    std::vector<std::string> whys;
    for (int f = 0; f < nf; ++f) {
        UnrollResult u = unrollFace(b, f, tol);
        if (!u.brep) {
            refused.push_back(f);
            whys.push_back(u.why);
            continue;
        }
        r.areaBefore += u.areaBefore, r.areaAfter += u.areaAfter, r.stretch = std::max(r.stretch, u.stretch);
        laid[size_t(f)].flat = std::move(u.brep);
        // Seen from outside: a face showing the other side of its surface is laid out mirrored.
        if (b.m_F[f].m_bRev) laid[size_t(f)].where.Mirror(ON_3dPoint::Origin, ON_3dVector::XAxis);
        ++r.faces;
    }
    // Card NODEGAP2: faces not developable cut into strips that are nearly so (then everything is laid out again) ...
    if (approx >= 2 && !refused.empty()) {
        Cut cut = cutIntoStrips(b, refused, tol);
        if (cut.brep) {
            UnrollAllResult again = unrollImpl(*cut.brep, curves, explode, tol, 1);
            again.cutFaces += cut.faces;
            again.strips += cut.strips;
            again.approxStretch = std::max(again.approxStretch, again.stretch);
            return again;
        }
    }
    // ... and the rest (trimmed, or not even in strips) pressed flat with the least stretch (Squish), measured.
    for (size_t k = 0; k < refused.size(); ++k) {
        const int f = refused[k];
        std::unique_ptr<ON_Brep> one(approx >= 1 ? b.DuplicateFace(f, false) : nullptr);
        SquishResult sq = one ? squishBrep(*one, {}, {}, SquishMode::Squish, tol) : SquishResult{};
        if (sq.faces.empty() || sq.folded) {
            ++r.refused;
            r.why = whys[k];
            continue;
        }
        const ON_BoundingBox bb = sq.faces[0]->BoundingBox();
        sq.faces[0]->Transform(ON_Xform::TranslationTransformation(-bb.m_min.x, -bb.m_min.y, 0));
        laid[size_t(f)].flat = std::move(sq.faces[0]);  // seen from its normal's side already: no mirror
        r.areaBefore += sq.areaBefore, r.areaAfter += sq.areaAfter;
        const double stretch = std::max(sq.longer, sq.shorter);
        r.stretch = std::max(r.stretch, stretch);
        r.approxStretch = std::max(r.approxStretch, stretch);
        ++r.squished;
        ++r.faces;
    }
    // Pieces: from the first face not yet laid, outwards across shared edges.
    int pieces = 0;
    for (int seed = 0; seed < nf; ++seed) {
        if (!laid[size_t(seed)].flat || laid[size_t(seed)].piece >= 0) continue;
        const int piece = pieces++;
        Laid& s = laid[size_t(seed)];
        s.piece = piece;
        s.outline = outlineOf(b.m_F[seed], *s.flat, s.where);
        if (explode) continue;
        std::vector<int> queue{seed};
        for (size_t qi = 0; qi < queue.size(); ++qi) {
            const int fa = queue[qi];
            const ON_BrepFace& A = b.m_F[fa];
            for (int li = 0; li < A.LoopCount(); ++li)
                for (int ti = 0; ti < A.Loop(li)->TrimCount(); ++ti) {
                    const ON_BrepTrim& ta = *A.Loop(li)->Trim(ti);
                    const ON_BrepEdge* e = ta.Edge();
                    if (!e || e->m_ti.Count() != 2) continue;
                    const ON_BrepTrim& tb = b.m_T[e->m_ti[0] == ta.m_trim_index ? e->m_ti[1] : e->m_ti[0]];
                    const int fb = tb.FaceIndexOf();
                    if (fb < 0 || fb == fa || !laid[size_t(fb)].flat || laid[size_t(fb)].piece >= 0) continue;
                    Laid &la = laid[size_t(fa)], &lb = laid[size_t(fb)];
                    // The edge's two ends as laid in A, and as unrolled in B: B turned and moved onto them.
                    const ON_2dPoint a0 = uvAtEdgeEnd(ta, 0), a1 = uvAtEdgeEnd(ta, 1), b0 = uvAtEdgeEnd(tb, 0), b1 = uvAtEdgeEnd(tb, 1);
                    const ON_2dPoint q0 = flat2(*la.flat, a0.x, a0.y, la.where), q1 = flat2(*la.flat, a1.x, a1.y, la.where);
                    const ON_2dPoint p0 = flat2(*lb.flat, b0.x, b0.y, lb.where), p1 = flat2(*lb.flat, b1.x, b1.y, lb.where);
                    if (q0.DistanceTo(q1) <= tol || p0.DistanceTo(p1) <= tol) continue;
                    const ON_Xform where = rigid(p0, p1, q0, q1) * lb.where;
                    const std::vector<ON_2dPoint> outline = outlineOf(b.m_F[fb], *lb.flat, where);
                    bool clash = false;
                    for (const Laid& o : laid)
                        if (o.piece == piece && overlaps(o.outline, outline)) clash = true;
                    if (clash) continue;  // perhaps along another edge later
                    lb.where = where, lb.outline = outline, lb.piece = piece;
                    queue.push_back(fb);
                }
        }
    }
    // Each piece put together and placed in a row.
    double x = 0, gap = 0;
    std::vector<ON_BoundingBox> boxes(static_cast<size_t>(pieces));
    for (const Laid& l : laid)
        if (l.flat) {
            std::unique_ptr<ON_Brep> c(l.flat->Duplicate());
            c->Transform(l.where);
            boxes[size_t(l.piece)].Union(c->BoundingBox());
        }
    for (const auto& bb : boxes) gap = std::max(gap, 0.1 * std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y));
    std::vector<ON_Xform> shift(static_cast<size_t>(pieces));
    for (int p = 0; p < pieces; ++p) {
        const ON_BoundingBox& bb = boxes[size_t(p)];
        shift[size_t(p)] = ON_Xform::TranslationTransformation(x - bb.m_min.x, -bb.m_min.y, 0);
        x += (bb.m_max.x - bb.m_min.x) + gap;
    }
    for (int p = 0; p < pieces; ++p) {
        std::vector<std::unique_ptr<ON_Brep>> faces;
        for (Laid& l : laid)
            if (l.flat && l.piece == p) {
                std::unique_ptr<ON_Brep> c(l.flat->Duplicate());
                c->Transform(shift[size_t(p)] * l.where);
                faces.push_back(std::move(c));
            }
        if (faces.size() == 1) {
            r.pieces.push_back(std::move(faces[0]));
            continue;
        }
        std::vector<const ON_Brep*> ptrs;
        for (const auto& f : faces) ptrs.push_back(f.get());
        JoinBrepsResult j = joinBreps(ptrs, 10 * tol);
        std::vector<bool> used(faces.size(), false);
        for (size_t k = 0; k < j.breps.size(); ++k) {
            std::vector<const ON_Brep*> from;
            for (int i : j.used[k]) used[size_t(i)] = true, from.push_back(faces[size_t(i)].get());
            carrySquished(*j.breps[k], from);
            r.pieces.push_back(std::move(j.breps[k]));
        }
        for (size_t i = 0; i < faces.size(); ++i)
            if (!used[i]) r.pieces.push_back(std::move(faces[i]));
    }
    // Curves: each point found on a face (inside its trims), taken to that face's place; runs within one piece.
    // 2026-12-25: a point farther than 10 tol from a face's box cannot lie on that face (its nearest point on the
    // face's surface would be outside the box, so outside the trims): the search on that face is left out. Before,
    // every point was searched for on every face (one example: 60 curves x 201 points x 360 faces, 10 s).
    std::vector<ON_BoundingBox> faceBox(static_cast<size_t>(nf));
    if (!curves.empty())
        for (int f = 0; f < nf; ++f)
            if (laid[size_t(f)].flat) faceBox[size_t(f)] = b.m_F[f].BoundingBox();
    for (const ON_Curve* c : curves) {
        const int n = 200;
        // Every face each point lies on (a point on a shared edge lies on two, often laid apart), as laid.
        std::vector<std::vector<std::pair<int, ON_3dPoint>>> cands;  // piece, laid point
        std::vector<ON_3dPoint> on;                                  // the points on the surface
        bool off = false;
        for (int i = 0; i <= n && !off; ++i) {
            const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(double(i) / n));
            on.push_back(p);
            std::vector<std::pair<int, ON_3dPoint>> here;
            for (int f = 0; f < nf; ++f) {
                if (!laid[size_t(f)].flat) continue;
                if (faceBox[size_t(f)].IsValid() && faceBox[size_t(f)].MinimumDistanceTo(p) > 10 * tol) continue;
                const ON_Surface* s = b.m_F[f].SurfaceOf();
                double u = 0, v = 0;
                nearestOnSurface(*s, p, u, v);
                const double d = nearestOnSurfaceSeeded(*s, p, u, v);
                if (d > 10 * tol || !insideTrims(b.m_F[f], u, v)) continue;
                const Laid& l = laid[size_t(f)];
                ON_3dPoint q = l.flat->m_F[0].SurfaceOf()->PointAt(u, v);
                q.Transform(shift[size_t(l.piece)] * l.where);
                here.emplace_back(l.piece, q);
            }
            if (here.empty()) off = true;
            cands.push_back(std::move(here));
        }
        if (off) {
            ++r.curvesSkipped;
            continue;
        }
        // Where there is a choice, the face keeping the point next to its neighbour on the layout.
        std::vector<std::pair<int, ON_3dPoint>> pts(cands.size());
        auto nearestTo = [](const std::vector<std::pair<int, ON_3dPoint>>& cs, const ON_3dPoint& q) {
            size_t best = 0;
            for (size_t k = 1; k < cs.size(); ++k)
                if (cs[k].second.DistanceTo(q) < cs[best].second.DistanceTo(q)) best = k;
            return cs[best];
        };
        const size_t first = cands.size() > 1 ? 1 : 0;
        pts[first] = cands[first][0];
        if (first == 1) pts[0] = nearestTo(cands[0], pts[1].second);
        for (size_t i = first + 1; i < cands.size(); ++i) pts[i] = nearestTo(cands[i], pts[i - 1].second);
        std::vector<std::vector<ON_3dPoint>> runs;
        auto near = [&](size_t a, size_t b, const ON_3dPoint& qa, const ON_3dPoint& qb) {
            return qa.DistanceTo(qb) <= 3 * on[a].DistanceTo(on[b]) + 10 * tol;
        };
        // A point next to a cut, on the edge the cut runs along, lies on both sides: each run gets its own copy of it.
        auto onSide = [&](size_t k, int piece, size_t nb) -> const ON_3dPoint* {
            for (const auto& cand : cands[k])
                if (cand.first == piece && near(k, nb, cand.second, pts[nb].second)) return &cand.second;
            return nullptr;
        };
        for (size_t i = 0; i < pts.size();) {
            size_t j = i;
            std::vector<ON_3dPoint> run;
            if (i > 0)
                if (const ON_3dPoint* q = onSide(i - 1, pts[i].first, i)) run.push_back(*q);
            // A run stays in one piece and does not jump: two faces next to each other on the surface may lie apart
            // in the layout (a box's sides round its bottom), and the curve is cut there.
            while (j < pts.size() && pts[j].first == pts[i].first && (j == i || near(j, j - 1, pts[j].second, pts[j - 1].second)))
                run.push_back(pts[j++].second);
            if (j < pts.size())
                if (const ON_3dPoint* q = onSide(j, pts[i].first, j - 1)) run.push_back(*q);
            runs.push_back(std::move(run));
            i = j;
        }
        // A closed curve cut only where the layout is cut: its last run carries straight on into its first.
        if (c->IsClosed() && runs.size() >= 2 && pts.back().first == pts.front().first &&
            runs.back().back().DistanceTo(runs.front().front()) <= 10 * tol) {
            std::vector<ON_3dPoint> joined = runs.back();
            joined.insert(joined.end(), runs.front().begin() + 1, runs.front().end());
            runs.front() = std::move(joined);
            runs.pop_back();
        }
        for (const auto& run : runs)
            if (run.size() >= 2)
                if (auto k = curveThroughPoints(run, run.size() >= 4 ? 3 : 1, false)) r.curves.push_back(std::move(k));
    }
    return r;
}
}  // namespace

}  // namespace dn
