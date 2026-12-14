// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Inset.h"

#include <cmath>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Cutting.h"
#include "core/Offset.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

bool frontPlane(const ON_BrepFace& f, double tol, ON_Plane& pl)
{
    if (!f.SurfaceOf() || !f.SurfaceOf()->IsPlanar(&pl, tol)) return false;
    if (f.m_bRev) pl.Flip();
    return true;
}

std::unique_ptr<ON_Curve> loopCurve(const ON_BrepLoop& L, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (int i = 0; i < L.TrimCount(); ++i) {
        const ON_BrepTrim* t = L.Trim(i);
        const ON_BrepEdge* e = t ? t->Edge() : nullptr;
        if (!e) continue;
        std::unique_ptr<ON_Curve> c(e->DuplicateCurve());
        if (t->m_bRev3d) c->Reverse();
        parts.push_back(std::move(c));
    }
    if (parts.empty()) return nullptr;
    if (parts.size() == 1) return std::move(parts[0]);
    std::vector<const ON_Curve*> ptrs;
    for (const auto& p : parts) ptrs.push_back(p.get());
    JoinResult j = joinCurves(ptrs, 10 * tol);
    if (j.curves.size() != 1) return nullptr;
    return std::move(j.curves[0]);
}

std::vector<ON_2dPoint> polygonIn(const ON_Curve& c, const ON_Plane& pl)
{
    std::vector<ON_2dPoint> out;
    const int n = 256 * std::max(1, c.SpanCount());
    for (int i = 0; i < n; ++i) {
        double x, y;
        pl.ClosestPointTo(c.PointAt(c.Domain().ParameterAt(double(i) / n)), &x, &y);
        out.emplace_back(x, y);
    }
    return out;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > p.y) != (poly[j].y > p.y) &&
            p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

double signedArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) a += p[j].x * p[i].y - p[i].x * p[j].y;
    return 0.5 * a;
}

// Corners of a polyline-like closed curve (its segments' starts), or nothing when it has curved segments.
std::vector<ON_3dPoint> corners(const ON_Curve& c, double tol)
{
    std::vector<ON_3dPoint> out;
    for (const auto& seg : explodeCurve(c, tol)) {
        if (!seg->IsLinear(tol)) return {};
        out.push_back(seg->PointAtStart());
    }
    return out;
}

// The lines one face gets.
bool faceLines(const ON_Brep& b, int face, double distance, bool cornerLines, double tol, std::vector<std::unique_ptr<ON_Curve>>& out,
               std::string& why)
{
    const ON_BrepFace& f = b.m_F[face];
    ON_Plane pl;
    if (!frontPlane(f, tol, pl)) {
        why = "Only planar faces can be inset this time.";
        return false;
    }
    std::vector<std::unique_ptr<ON_Curve>> loops;
    for (int li = 0; li < f.LoopCount(); ++li) {
        auto c = loopCurve(*f.Loop(li), tol);
        if (!c || !c->IsClosed()) {
            why = "A face's edge could not be followed.";
            return false;
        }
        loops.push_back(std::move(c));
    }
    std::vector<std::vector<ON_2dPoint>> polys;
    for (const auto& l : loops) polys.push_back(polygonIn(*l, pl));
    ON_BoundingBox box = f.BoundingBox();
    const double eps = 2e-3 * box.Diagonal().Length() + tol;
    std::vector<std::unique_ptr<ON_Curve>> inner;
    for (size_t i = 0; i < loops.size(); ++i) {
        const ON_Curve& c = *loops[i];
        // Into the face: the side of the loop where the face is (even-odd over all its loops).
        const double t = c.Domain().ParameterAt(0.37);
        ON_3dVector left = ON_CrossProduct(pl.zaxis, c.TangentAt(t));
        left.Unitize();
        double x, y;
        pl.ClosestPointTo(c.PointAt(t) + eps * left, &x, &y);
        bool in = false;
        for (const auto& p : polys) in = in != insidePolygon(p, ON_2dPoint(x, y));
        OffsetResult o = offsetCurve(c, pl, in ? distance : -distance, OffsetCorner::Sharp, tol);
        if (o.curves.size() != 1 || !o.curves[0]->IsClosed()) {
            why = "That is too far: the inner edge would vanish or cross itself.";
            return false;
        }
        const double a0 = signedArea(polys[i]), a1 = signedArea(polygonIn(*o.curves[0], pl));
        if (a0 * a1 <= 0 || std::abs(a1) <= tol * tol) {
            why = "That is too far: the inner edge would vanish or cross itself.";
            return false;
        }
        if (cornerLines) {
            const auto from = corners(c, tol), to = corners(*o.curves[0], tol);
            if (!from.empty() && from.size() == to.size())
                for (const ON_3dPoint& p : from) {
                    // The inner corner it goes to: the nearest.
                    const ON_3dPoint* best = nullptr;
                    double bd = 1e300;
                    for (const ON_3dPoint& q : to)
                        if (p.DistanceTo(q) < bd) bd = p.DistanceTo(q), best = &q;
                    if (best) out.push_back(std::make_unique<ON_LineCurve>(p, *best));
                }
        }
        inner.push_back(std::move(o.curves[0]));
    }
    // The inner outlines must not run into one another (a hole grown into the shrunk outline).
    std::vector<const ON_Curve*> ptrs;
    for (const auto& c : inner) ptrs.push_back(c.get());
    if (planarSurfaces(ptrs, pl.zaxis, tol).breps.size() != 1) {
        why = "That is too far: the inner edges would run into each other.";
        return false;
    }
    for (auto& c : inner) out.push_back(std::move(c));
    return true;
}

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> insetLines(const ON_Brep& b, const std::vector<int>& faces, double distance,
                                                  bool cornerLines, double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (!(distance > tol)) {
        why = "The distance must be more than 0.";
        return out;
    }
    for (int f : faces)
        if (f < 0 || f >= b.m_F.Count() || !faceLines(b, f, distance, cornerLines, tol, out, why)) return {};
    return out;
}

InsetResult insetFaces(const ON_Brep& b, const std::vector<int>& faces, double distance, bool cornerLines, double tol)
{
    InsetResult r;
    if (faces.empty()) {
        r.why = "No faces picked.";
        return r;
    }
    // Each face's lines, cut into that face only: a thin blade standing on each line.
    std::vector<FaceCut> cuts;
    for (int f : faces) {
        std::vector<std::unique_ptr<ON_Curve>> lines;
        if (f < 0 || f >= b.m_F.Count() || !faceLines(b, f, distance, cornerLines, tol, lines, r.why)) return r;
        ON_Plane pl;
        frontPlane(b.m_F[f], tol, pl);
        const double h = 0.01 * b.m_F[f].BoundingBox().Diagonal().Length() + 10 * tol;
        for (const auto& line : lines) {
            std::unique_ptr<ON_Curve> low(line->DuplicateCurve());
            low->Translate(-h * pl.zaxis);
            std::string why;
            auto blade = extrudeCurve(*low, 2 * h * pl.zaxis, false, tol, why);
            if (!blade) {
                r.why = "A line could not be cut into the face.";
                return r;
            }
            BrepCuts bc = cutsBetween(b, *blade, tol);
            for (auto& fc : bc.cuts)
                if (fc.faceA == f && fc.curve && fc.uvA) cuts.push_back(std::move(fc));
        }
    }
    if (cuts.empty()) {
        r.why = "No lines could be cut into the faces.";
        return r;
    }
    BrepPieces bp = splitAlong(b, cuts, tol);
    if (!bp.whole || bp.whole->m_F.Count() <= b.m_F.Count()) {
        r.why = bp.warning.empty() ? "The faces could not be split." : bp.warning;
        return r;
    }
    if (b.IsSolid() && !bp.whole->IsSolid()) {
        r.why = "The faces could not be split cleanly.";
        return r;
    }
    r.brep = std::move(bp.whole);
    return r;
}

double distanceToFaceEdge(const ON_Brep& b, int face, const ON_3dPoint& p)
{
    if (face < 0 || face >= b.m_F.Count()) return -1;
    const ON_BrepLoop* outer = b.m_F[face].OuterLoop();
    if (!outer) return -1;
    double best = -1;
    for (int i = 0; i < outer->TrimCount(); ++i)
        if (const ON_BrepEdge* e = outer->Trim(i)->Edge()) {
            const double d = e->PointAt(closestParameter(*e, p)).DistanceTo(p);
            if (best < 0 || d < best) best = d;
        }
    return best;
}

}  // namespace dn
