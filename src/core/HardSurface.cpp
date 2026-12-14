// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34D (docs/commands/ai_freeform.md, 硬表面): grooves, recesses, Boolean seams, edge chains and what rounding made
// (see HardSurface.h).
#include "HardSurface.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>

#include "core/Boolean.h"
#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/DiffGrowth.h"
#include "core/FilletEdge.h"
#include "core/Interrupt.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/Offset.h"
#include "core/SurfaceQuality.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

std::string fmt(double v)
{
    char buf[48];
    if (std::abs(v) < 5e-10) return "0";
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// The face's normal at (u, v) pointing out of the solid (its reversal and the brep's orientation applied).
ON_3dVector outwardNormal(const ON_Brep& b, int face, double u, double v)
{
    const ON_BrepFace& F = b.m_F[face];
    ON_3dVector n = F.SurfaceOf()->NormalAt(u, v);
    if (F.m_bRev) n = -n;
    if (b.SolidOrientation() == -1) n = -n;
    n.Unitize();
    return n;
}

bool onBrep(const ON_Brep& b, const ON_3dPoint& p, double reach)
{
    if (!b.BoundingBox().IsPointIn(p, false) && b.BoundingBox().MinimumDistanceTo(p) > reach) return false;
    return nearestOnBrep(b, p, reach).distance <= reach;
}

std::unique_ptr<ON_Brep> brepOfSurface(ON_Surface* s)
{
    auto b = std::make_unique<ON_Brep>();
    if (!b->Create(s)) {
        delete s;
        return nullptr;
    }
    return b;
}

// A ruled surface between two curves with the same knots (degree 1 across, theirs along).
ON_NurbsSurface* ruledBetween(const ON_NurbsCurve& a, const ON_NurbsCurve& b)
{
    if (a.CVCount() != b.CVCount() || a.Order() != b.Order()) return nullptr;
    auto* s = new ON_NurbsSurface(3, false, 2, a.Order(), 2, a.CVCount());
    s->SetKnot(0, 0, 0.0);
    s->SetKnot(0, 1, 1.0);
    for (int i = 0; i < a.KnotCount(); ++i) s->SetKnot(1, i, a.Knot(i));
    for (int j = 0; j < a.CVCount(); ++j) {
        ON_3dPoint p, q;
        a.GetCV(j, p);
        b.GetCV(j, q);
        s->SetCV(0, j, p);
        s->SetCV(1, j, q);
    }
    return s;
}

ON_NurbsSurface* flatQuad(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->SetKnot(0, 0, 0.0), s->SetKnot(0, 1, 1.0), s->SetKnot(1, 0, 0.0), s->SetKnot(1, 1, 1.0);
    s->SetCV(0, 0, a), s->SetCV(1, 0, b), s->SetCV(1, 1, c), s->SetCV(0, 1, d);
    return s;
}

// The joined pieces as one closed solid; null when they do not close up.
std::unique_ptr<ON_Brep> joinedSolid(const std::vector<std::unique_ptr<ON_Brep>>& parts, double tol)
{
    std::vector<const ON_Brep*> ptrs;
    for (const auto& p : parts)
        if (p) ptrs.push_back(p.get());
    JoinBrepsResult j = joinBreps(ptrs, tol);
    if (j.breps.size() != 1 || !j.breps[0] || !j.breps[0]->IsSolid()) return nullptr;
    return std::move(j.breps[0]);
}

// Rays against a brep's mesh (closedMesh: every face, trimmed or not), each hit moved onto its face along the ray.
class RayCaster {
public:
    explicit RayCaster(const ON_Brep& b) : m_b(b)
    {
        MeshSettings s = meshQuality(b, 2);
        m_mesh = closedMesh(b, s, nullptr, &m_src);
    }
    double cast(const ON_3dPoint& o, const ON_3dVector& d, double reach) const
    {
        double best = -1;
        int bestFace = -1;
        ON_2dPoint bestUv;
        const int nf = m_mesh.m_F.Count();
        for (int fi = 0; fi < nf; ++fi) {
            const ON_MeshFace& f = m_mesh.m_F[fi];
            const int tris = f.IsQuad() ? 2 : 1;
            for (int t = 0; t < tris; ++t) {
                const int i0 = f.vi[0], i1 = t == 0 ? f.vi[1] : f.vi[2], i2 = t == 0 ? f.vi[2] : f.vi[3];
                const ON_3dPoint A(m_mesh.m_V[i0]), B(m_mesh.m_V[i1]), C(m_mesh.m_V[i2]);
                const ON_3dVector e1 = B - A, e2 = C - A, pv = ON_CrossProduct(d, e2);
                const double det = e1 * pv;
                if (std::abs(det) < 1e-300) continue;
                const ON_3dVector tv = o - A;
                const double uu = (tv * pv) / det;
                if (uu < -1e-9 || uu > 1 + 1e-9) continue;
                const ON_3dVector qv = ON_CrossProduct(tv, e1);
                const double vv = (d * qv) / det;
                if (vv < -1e-9 || uu + vv > 1 + 1e-9) continue;
                const double dist = (e2 * qv) / det;
                if (dist < 0 || dist > reach) continue;
                if (best < 0 || dist < best) {
                    best = dist;
                    if (size_t(i0) < m_src.size()) {
                        bestFace = m_src[size_t(i0)].face;
                        const ON_2dPoint a = m_src[size_t(i0)].uv, bb = m_src[size_t(i1)].uv, c = m_src[size_t(i2)].uv;
                        bestUv = ON_2dPoint(a.x + uu * (bb.x - a.x) + vv * (c.x - a.x), a.y + uu * (bb.y - a.y) + vv * (c.y - a.y));
                    }
                }
            }
        }
        if (best >= 0 && bestFace >= 0 && bestFace < m_b.m_F.Count()) {
            double u = bestUv.x, v = bestUv.y;
            const ON_Surface& s = *m_b.m_F[bestFace].SurfaceOf();
            if (surfaceOnLine(s, ON_Line(o, o + d), u, v)) {
                const double exact = (s.PointAt(u, v) - o) * d;
                if (std::abs(exact - best) < 0.05 * reach + 1e-9) best = exact;
            }
        }
        return best;
    }

private:
    const ON_Brep& m_b;
    ON_Mesh m_mesh;
    std::vector<MeshSource> m_src;
};

// Points well inside each face (on its surface, from its mesh's triangles), up to `per` a face.
std::vector<std::vector<ON_3dPoint>> facePoints(const ON_Brep& b, int per)
{
    std::vector<std::vector<ON_3dPoint>> out(size_t(b.m_F.Count()));
    std::vector<MeshSource> src;
    const ON_Mesh m = closedMesh(b, meshQuality(b, 1), nullptr, &src);
    std::vector<std::vector<int>> byFace(out.size());
    for (int fi = 0; fi < m.m_F.Count(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        if (size_t(f.vi[0]) >= src.size()) continue;
        const int face = src[size_t(f.vi[0])].face;
        if (face >= 0 && size_t(face) < out.size()) byFace[size_t(face)].push_back(fi);
    }
    for (size_t face = 0; face < out.size(); ++face) {
        const auto& tris = byFace[face];
        if (tris.empty()) continue;
        const ON_Surface& s = *b.m_F[int(face)].SurfaceOf();
        for (int k = 0; k < per; ++k) {
            const ON_MeshFace& f = m.m_F[tris[(size_t(k) * tris.size()) / size_t(per) + tris.size() / size_t(2 * per)]];
            ON_2dPoint uv(0, 0);
            for (int c = 0; c < 3; ++c) uv += src[size_t(f.vi[c])].uv;
            uv /= 3.0;
            out[face].push_back(s.PointAt(uv.x, uv.y));
        }
    }
    return out;
}

double pointToEdges(const ON_Brep& b, const ON_3dPoint& p)
{
    double best = 1e300;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_Curve* c = b.m_E[i].EdgeCurveOf();
        if (!c) continue;
        if (c->BoundingBox().MinimumDistanceTo(p) > best) continue;
        best = std::min(best, c->PointAt(closestParameter(*c, p)).DistanceTo(p));
    }
    return best;
}

// The edges of `r` on `cutter` (at their middle and quarters), split into those also on `body` (lips: where the cut
// meets the old surface) and those not (floor and end edges, inside the cut).
void cutEdges(const ON_Brep& r, const ON_Brep& body, const ON_Brep& cutter, double tol, std::vector<int>& lips, std::vector<int>& floor)
{
    const double reach = 10 * tol;
    for (int i = 0; i < r.m_E.Count(); ++i) {
        const ON_BrepEdge& e = r.m_E[i];
        if (e.m_ti.Count() != 2) continue;
        bool onCutter = true, onBody = true;
        for (double f : {0.25, 0.5, 0.75}) {
            const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(f));
            onCutter = onCutter && onBrep(cutter, p, reach);
            onBody = onBody && onBrep(body, p, reach);
        }
        if (!onCutter) continue;
        (onBody ? lips : floor).push_back(i);
    }
}

}  // namespace

const char* edgeFinishName(EdgeFinish f)
{
    switch (f) {
    case EdgeFinish::None: return "None";
    case EdgeFinish::Fillet: return "Fillet";
    case EdgeFinish::Chamfer: return "Chamfer";
    case EdgeFinish::Blend: return "Blend";
    }
    return "None";
}

bool parseEdgeFinish(const std::string& s, EdgeFinish& out)
{
    const std::string t = lower(s);
    if (t == "none" || t == "sharp" || t == "no") out = EdgeFinish::None;
    else if (t == "fillet" || t == "round" || t == "g1") out = EdgeFinish::Fillet;
    else if (t == "chamfer" || t == "bevel") out = EdgeFinish::Chamfer;
    else if (t == "blend" || t == "g2" || t == "curvature") out = EdgeFinish::Blend;
    else return false;
    return true;
}

std::string RoundingReport::text() const
{
    if (!faces) return "no new faces";
    std::string s = std::to_string(faces) + (faces == 1 ? " new face" : " new faces");
    if (flat == faces) s += ", flat (chamfers)";
    else {
        s += ", smallest radius " + fmt(radiusMin);
        if (!flat && radiusMax > radiusMin * (1 + 1e-3) && radiusMax <= 1.5 * radiusMin) s += " .. " + fmt(radiusMax);
        if (flat) s += ", " + std::to_string(flat) + " flat";
    }
    s += "; their " + std::to_string(seams) + " seams: " + std::to_string(g2) + " G2, " + std::to_string(g1) + " G1, " +
         std::to_string(g0) + " G0";
    if (gaps) s += ", " + std::to_string(gaps) + " gaps";
    if (g0 || gaps) s += " (worst kink " + fmt(worstAngle) + " deg)";
    return s;
}

std::vector<int> newFaces(const ON_Brep& before, const ON_Brep& after, double tol)
{
    const auto pts = facePoints(after, 16);
    const double reach = 20 * tol;
    std::vector<int> fresh;
    for (int f = 0; f < after.m_F.Count(); ++f) {
        const auto& ps = pts[size_t(f)];
        if (ps.empty()) continue;
        int off = 0;
        for (const auto& p : ps) off += onBrep(before, p, reach) ? 0 : 1;
        // A face of `before` (trimmed or not) has every point on it; a new one (fillet, chamfer) has some off it (its
        // middle: the points near its sides are close to the faces it meets).
        if (off >= 1 && off * 4 >= int(ps.size())) fresh.push_back(f);
    }
    return fresh;
}

std::string ChamferReport::text() const
{
    if (!faces) return "no chamfer faces";
    std::string s;
    if (planar) {
        s = std::to_string(planar) + " flat (" + fmt(widthMin) + (widthMax - widthMin > 1e-3 * std::max(1.0, widthMax) ? " .. " + fmt(widthMax) : "") +
            " wide, " + fmt(angleMin) + (angleMax - angleMin > 0.05 ? " .. " + fmt(angleMax) : "") + " deg to the faces either side)";
    }
    if (curved) s += (s.empty() ? "" : ", ") + std::to_string(curved) + " curved (not flat)";
    return s;
}

ChamferReport chamferReport(const ON_Brep& before, const ON_Brep& after, double tol)
{
    ChamferReport r;
    const std::vector<int> fresh = newFaces(before, after, tol);
    r.faces = int(fresh.size());
    bool first = true, firstAngle = true;
    for (int f : fresh) {
        const ON_BrepFace& F = after.m_F[f];
        const ON_Surface* srf = F.SurfaceOf();
        ON_Plane plane;
        const double size = F.BoundingBox().Diagonal().Length();
        if (!srf || !srf->IsPlanar(&plane, std::max(tol, 1e-7 * size))) {
            ++r.curved;
            continue;
        }
        ++r.planar;
        // Width across: the strip's area and perimeter (a long rectangle L x w: P = 2L + 2w, A = Lw).
        double perimeter = 0;
        std::vector<int> loopEdges;
        if (F.m_li.Count() > 0) {
            const ON_BrepLoop& L = after.m_L[F.m_li[0]];
            for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
                const int e = after.m_T[L.m_ti[ti]].m_ei;
                if (e < 0) continue;
                const ON_BrepEdge& E = after.m_E[e];
                perimeter += arcLength(E, E.Domain().Min(), E.Domain().Max());
                loopEdges.push_back(e);
            }
        }
        double area = 0;
        if (std::unique_ptr<ON_Brep> one(after.DuplicateFace(f, false)); one) area = std::abs(brepAreaProperties(*one).size);
        const double disc = perimeter * perimeter - 16 * area;
        const double w = disc >= 0 ? 0.25 * (perimeter - std::sqrt(disc)) : 0.25 * perimeter;
        if (first) r.widthMin = r.widthMax = w, first = false;
        r.widthMin = std::min(r.widthMin, w), r.widthMax = std::max(r.widthMax, w);
        // The angle to the faces along its long sides (the ends, short, meet the next chamfer or a wall).
        ON_3dVector n = plane.zaxis;
        for (int e : loopEdges) {
            const ON_BrepEdge& E = after.m_E[e];
            if (arcLength(E, E.Domain().Min(), E.Domain().Max()) < 2 * w || E.m_ti.Count() != 2) continue;
            for (int k = 0; k < 2; ++k) {
                const int g = after.m_T[E.m_ti[k]].FaceIndexOf();
                if (g == f || g < 0) continue;
                const ON_Surface* gs = after.m_F[g].SurfaceOf();
                double u = 0, v = 0;
                const ON_3dPoint mid = E.PointAt(E.Domain().Mid());
                if (!gs || nearestOnSurface(*gs, mid, u, v) > 100 * std::max(tol, 1e-6)) continue;
                ON_3dVector m = gs->NormalAt(u, v);
                if (!m.Unitize()) continue;
                const double a = std::acos(std::min(1.0, std::abs(n * m))) * 180 / ON_PI;
                if (firstAngle) r.angleMin = r.angleMax = a, firstAngle = false;
                r.angleMin = std::min(r.angleMin, a), r.angleMax = std::max(r.angleMax, a);
            }
        }
    }
    return r;
}

RoundingReport roundingReport(const ON_Brep& before, const ON_Brep& after, double tol)
{
    RoundingReport r;
    const std::vector<int> fresh = newFaces(before, after, tol);
    r.faces = int(fresh.size());
    if (fresh.empty()) return r;
    const int outward = outwardSign(after);
    bool first = true;
    std::set<int> edges;
    for (int f : fresh) {
        const FaceCurvature c = faceCurvature(after, f, 8, 0, outward);
        const double rad = c.measured ? c.radiusMin : 0;
        if (rad <= 0) ++r.flat;
        else if (first) r.radiusMin = r.radiusMax = rad, first = false;
        else r.radiusMin = std::min(r.radiusMin, rad), r.radiusMax = std::max(r.radiusMax, rad);
        const ON_BrepFace& F = after.m_F[f];
        for (int li = 0; li < F.m_li.Count(); ++li) {
            const ON_BrepLoop& L = after.m_L[F.m_li[li]];
            for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
                const int e = after.m_T[L.m_ti[ti]].m_ei;
                if (e >= 0) edges.insert(e);
            }
        }
    }
    QualityLimits lim;
    lim.distance = std::max(tol, 1e-9);
    lim.size = after.BoundingBox().Diagonal().Length();
    for (int e : edges) {
        const SeamQuality q = edgeQuality(after, e, lim, 9);
        if (q.open || !q.measured) continue;
        ++r.seams;
        if (q.level == "G2") ++r.g2;
        else if (q.level == "G1") ++r.g1;
        else if (q.level == "G0") ++r.g0;
        else ++r.gaps;
        // (A seam folding right back, 179 degrees or more, is a degenerate edge at a corner patch's point, not a kink.)
        if (q.level != "G2" && q.level != "G1" && q.angle < 179) r.worstAngle = std::max(r.worstAngle, q.angle);
    }
    return r;
}

EdgeRoundResult finishEdges(const ON_Brep& b, const std::vector<int>& edges, EdgeFinish finish, double size, double tol)
{
    EdgeRoundResult out;
    if (finish == EdgeFinish::None || edges.empty()) {
        out.brep = std::make_unique<ON_Brep>(b);
        return out;
    }
    if (finish == EdgeFinish::Blend) {
        static_cast<FilletResult&>(out) = blendEdges(b, edges, size, tol);
        out.kernel = "Sophicfire";
        // Card 37B (a_hard_12): separate chains the blend did not do together (a tower's four corners) are blended one
        // chain at a time, each on the result of the one before.
        if ((!out.brep || !out.failed.empty()) && separateChains(b, edges).size() > 1) {
            EdgeRoundResult byChain = finishByChains(b, edges, tol, [&](const ON_Brep& cur, const std::vector<int>& now) {
                EdgeRoundResult one;
                static_cast<FilletResult&>(one) = blendEdges(cur, now, size, tol);
                one.kernel = "Sophicfire";
                return one;
            });
            if (byChain.brep && byChain.failed.empty()) return byChain;
        }
        return out;
    }
    EdgeRoundResult r = roundEdges(b, edges, size, finish == EdgeFinish::Chamfer, tol);
    // Card 37B (a_hard_15): OCCT may make a chamfer along a chain of edges as curved faces (lips round a pod with rounded
    // corners came out curved where the sides are flat). With Kernel=Auto, DNURBS's chamfer is taken instead when it has
    // fewer curved faces (it makes a flat face along each straight edge between flat faces).
    if (finish == EdgeFinish::Chamfer && r.brep && r.failed.empty() && r.kernel == "OCCT" && solidKernel() == SolidKernel::Auto) {
        const ChamferReport occt = chamferReport(b, *r.brep, tol);
        if (occt.curved > 0) {
            EdgeRoundResult own = roundEdges(b, edges, size, true, tol, SolidKernel::DNURBS);
            if (own.brep && own.failed.empty() && checkRounded(b, *own.brep, tol).empty()) {
                const ChamferReport mine = chamferReport(b, *own.brep, tol);
                if (mine.curved < occt.curved) {
                    own.fallback = "OCCT's chamfer had " + std::to_string(occt.curved) + " curved faces, Sophicfire's " + std::to_string(mine.curved);
                    own.notes.push_back("chamfered by Sophicfire: " + own.fallback);
                    return own;
                }
            }
        }
    }
    return r;
}

std::vector<int> edgesOnBoth(const ON_Brep& result, const std::vector<const ON_Brep*>& a, const std::vector<const ON_Brep*>& b,
                             double tol)
{
    const double reach = 10 * tol;
    auto onAny = [&](const std::vector<const ON_Brep*>& set, const ON_3dPoint& p) {
        for (const ON_Brep* x : set)
            if (x && onBrep(*x, p, reach)) return true;
        return false;
    };
    std::vector<int> out;
    for (int i = 0; i < result.m_E.Count(); ++i) {
        const ON_BrepEdge& e = result.m_E[i];
        if (e.m_ti.Count() != 2) continue;
        bool both = true;
        for (double f : {0.25, 0.5, 0.75}) {
            const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(f));
            both = both && onAny(a, p) && onAny(b, p);
            if (!both) break;
        }
        if (both) out.push_back(i);
    }
    return out;
}

std::vector<int> edgesWhereMet(const ON_Brep& result, const std::vector<const ON_Brep*>& inputs, double tol)
{
    const double reach = 10 * tol;
    std::vector<int> out;
    for (int i = 0; i < result.m_E.Count(); ++i) {
        const ON_BrepEdge& e = result.m_E[i];
        if (e.m_ti.Count() != 2) continue;
        int on = 0;
        for (const ON_Brep* x : inputs) {
            bool all = x != nullptr;
            for (double f : {0.25, 0.5, 0.75})
                if (all) all = onBrep(*x, e.PointAt(e.Domain().ParameterAt(f)), reach);
            if (all) ++on;
        }
        if (on >= 2) out.push_back(i);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------- groove
std::unique_ptr<ON_Brep> grooveCutter(const ON_Brep& body, const ON_Curve& path, double width, double depth, double tol,
                                      std::string& why, int* facesCrossed)
{
    if (!(width > 2 * tol) || !(depth > tol)) {
        why = "The width and the depth must be larger than the tolerance.";
        return nullptr;
    }
    const double L = arcLength(path, path.Domain().Min(), path.Domain().Max());
    if (!(L > width * 0.5)) {
        why = "The path is shorter than half the groove's width.";
        return nullptr;
    }
    const bool closed = path.IsClosed() != 0;
    const int M = std::clamp(int(std::ceil(L / (0.25 * width))), 16, 400);
    std::vector<double> lengths;
    for (int i = 0; i < M; ++i) lengths.push_back(L * double(i) / (closed ? M : M - 1));
    const std::vector<double> ts = parametersAtLengths(path, lengths);
    if (ts.size() != lengths.size()) {
        why = "Points along the path could not be found.";
        return nullptr;
    }
    std::vector<ON_3dPoint> P(static_cast<size_t>(M));
    std::vector<ON_3dVector> N(static_cast<size_t>(M)), N0(static_cast<size_t>(M));
    std::set<int> faces;
    double farthest = 0;
    std::vector<ON_3dPoint> onPath(static_cast<size_t>(M));
    std::vector<double> away(static_cast<size_t>(M), 0.0);
    for (int i = 0; i < M; ++i) {
        const ON_3dPoint c = path.PointAt(ts[size_t(i)]);
        const BrepNearest nb = nearestOnBrep(body, c, tol);
        if (nb.face < 0) {
            why = "The path's points could not be put on the solid.";
            return nullptr;
        }
        farthest = std::max(farthest, nb.distance);
        onPath[size_t(i)] = c;
        away[size_t(i)] = nb.distance;
        P[size_t(i)] = nb.point;
        N0[size_t(i)] = outwardNormal(body, nb.face, nb.u, nb.v);
        faces.insert(nb.face);
    }
    // Card FORMFIX: a path drawn on the surface before another cut (a groove across the body, its path the contour of the
    // body before a groove along a loop was cut) passes over that cut's gap: there its points are well off the surface
    // while the rest lie on it. Put on the surface they dropped into the first groove and climbed out (the cutter
    // twisted there and did not close up). Over such a gap the path is kept as it is (it bridges the gap: the first cut
    // has taken that material away already), its normals carried over from the points either side. Not for a path
    // that floats off the surface all along (its points are put on the surface as before).
    {
        std::vector<double> sorted = away;
        std::sort(sorted.begin(), sorted.end());
        const double typical = sorted[sorted.size() / 2];
        const double off = typical + std::max(5 * tol, 0.1 * std::min(width, depth));
        std::vector<char> gap(static_cast<size_t>(M), 0);
        int gaps = 0;
        for (int i = 0; i < M; ++i)
            if (away[size_t(i)] > off) gap[size_t(i)] = 1, ++gaps;
        // Card 77L (A4, crossing grooves): the points beside a gap belong to it while they are off the surface at all (a
        // path crossing a groove at a slant has points a little inside its lip: they were moved sideways onto the lip),
        // and while the surface there turns away sharply from the next point's (a point on the lip found the groove's
        // wall, whose normal lies flat: the cutter twisted over the crossing and could not be cut).
        if (gaps > 0) {
            const std::vector<char> core = gap;
            for (int i = 0; i < M; ++i) {
                if (!core[size_t(i)]) continue;
                for (int way : {-1, 1})
                    for (int k = 1; k < M; ++k) {
                        const int at = closed ? (i + way * k + M) % M : i + way * k;
                        const int next = closed ? (at + way + M) % M : at + way;
                        if (at < 0 || at >= M || core[size_t(at)]) break;
                        const bool off2 = away[size_t(at)] > typical + 2 * tol;
                        const bool turned = k <= 2 && next >= 0 && next < M && N0[size_t(at)] * N0[size_t(next)] < 0.85;
                        if (!off2 && !turned) break;
                        if (!gap[size_t(at)]) gap[size_t(at)] = 1, ++gaps;
                    }
            }
        }
        if (gaps > 0 && gaps <= M / 3) {
            for (int i = 0; i < M; ++i) {
                if (!gap[size_t(i)]) continue;
                // The nearest points either side that are on the surface, and their normals mixed by the distance.
                int lo = -1, hi = -1;
                for (int k = 1; k < M && (lo < 0 || hi < 0); ++k) {
                    const int a = closed ? (i - k + M) % M : i - k, b = closed ? (i + k) % M : i + k;
                    if (lo < 0 && a >= 0 && !gap[size_t(a)]) lo = a;
                    if (hi < 0 && b < M && !gap[size_t(b)]) hi = b;
                    if (!closed && a < 0 && b >= M) break;
                }
                ON_3dVector n(0, 0, 0);
                if (lo >= 0 && hi >= 0) {
                    const double dl = std::abs(lo - i) > M / 2 ? M - std::abs(lo - i) : std::abs(lo - i);
                    const double dh = std::abs(hi - i) > M / 2 ? M - std::abs(hi - i) : std::abs(hi - i);
                    n = (dh / (dl + dh)) * N0[size_t(lo)] + (dl / (dl + dh)) * N0[size_t(hi)];
                } else if (lo >= 0 || hi >= 0) {
                    n = N0[size_t(lo >= 0 ? lo : hi)];
                }
                if (!n.Unitize()) continue;
                P[size_t(i)] = onPath[size_t(i)] - typical * n;
                N0[size_t(i)] = n;
            }
            farthest = typical;
        }
    }
    if (farthest > std::max(width, depth)) {
        char buf[200];
        std::snprintf(buf, sizeof buf, "The path is up to %s away from the solid's surface; draw it on the surface (or Pull / Project it onto it) first.",
                      fmt(farthest).c_str());
        why = buf;
        return nullptr;
    }
    if (facesCrossed) *facesCrossed = int(faces.size());
    // The normals smoothed over about a width (so the section turns round a sharp edge instead of flipping there).
    const double half = 0.5 * width;
    for (int i = 0; i < M; ++i) {
        ON_3dVector sum(0, 0, 0);
        for (int j = 0; j < M; ++j) {
            double d = std::abs(lengths[size_t(i)] - lengths[size_t(j)]);
            if (closed) d = std::min(d, L - d);
            if (d > half) continue;
            sum += (1.0 - d / (half + 1e-12)) * N0[size_t(j)];
        }
        if (!sum.Unitize()) sum = N0[size_t(i)];
        N[size_t(i)] = sum;
    }
    // Tangents along the path's points, square to the normal; the side direction across.
    std::vector<ON_3dVector> S(static_cast<size_t>(M));
    for (int i = 0; i < M; ++i) {
        const int a = closed ? (i - 1 + M) % M : std::max(0, i - 1), b = closed ? (i + 1) % M : std::min(M - 1, i + 1);
        ON_3dVector t = P[size_t(b)] - P[size_t(a)];
        if (t.Length() < 1e-12) t = path.TangentAt(ts[size_t(i)]);
        t = t - (t * N[size_t(i)]) * N[size_t(i)];
        if (!t.Unitize()) {
            why = "The path runs along the surface's normal somewhere; it must run along the surface.";
            return nullptr;
        }
        S[size_t(i)] = ON_CrossProduct(t, N[size_t(i)]);
        S[size_t(i)].Unitize();
    }
    // Open ends near an edge of the solid run on a width past it (so the cut opens out of the side cleanly).
    if (!closed) {
        for (int end = 0; end < 2; ++end) {
            const size_t i = end == 0 ? 0 : P.size() - 1;
            if (pointToEdges(body, P[i]) > width) continue;
            const size_t j = end == 0 ? 1 : P.size() - 2;
            ON_3dVector out = P[i] - P[j];
            out = out - (out * N[i]) * N[i];
            if (!out.Unitize()) continue;
            const ON_3dPoint q = P[i] + width * out;
            if (end == 0) {
                P.insert(P.begin(), q), N.insert(N.begin(), N[0]), S.insert(S.begin(), S[0]);
            } else {
                P.push_back(q), N.push_back(N.back()), S.push_back(S.back());
            }
        }
    }
    const double h = std::max(width, depth);
    std::vector<ON_3dPoint> tl, tr, br, bl;
    for (size_t i = 0; i < P.size(); ++i) {
        tl.push_back(P[i] + half * S[i] + h * N[i]);
        tr.push_back(P[i] - half * S[i] + h * N[i]);
        br.push_back(P[i] - half * S[i] - depth * N[i]);
        bl.push_back(P[i] + half * S[i] - depth * N[i]);
    }
    auto cTL = uniformInterpolation(tl, closed), cTR = uniformInterpolation(tr, closed), cBR = uniformInterpolation(br, closed),
         cBL = uniformInterpolation(bl, closed);
    if (!cTL || !cTR || !cBR || !cBL) {
        why = "The groove's walls could not be made.";
        return nullptr;
    }
    // Whether a row of points runs straight on (the points are asked, not the curve through them: unevenly spaced at the
    // ends and over a gap, the smooth curve through points on a line may run back on itself a little and is no line).
    auto straight = [&](const std::vector<ON_3dPoint>& q) {
        ON_3dVector d = q.back() - q.front();
        if (closed || !d.Unitize()) return false;
        double at = 0;
        for (size_t i = 1; i < q.size(); ++i) {
            const ON_3dVector v = q[i] - q.front();
            const double now = v * d;
            if (now <= at || (v - now * d).Length() > 0.1 * tol) return false;
            at = now;
        }
        return true;
    };
    const bool lTL = straight(tl), lTR = straight(tr), lBR = straight(br), lBL = straight(bl);
    std::vector<std::unique_ptr<ON_Brep>> parts;
    for (auto [a, b, flat] : {std::tuple{cTL.get(), cTR.get(), lTL && lTR}, std::tuple{cTR.get(), cBR.get(), lTR && lBR},
                              std::tuple{cBR.get(), cBL.get(), lBR && lBL}, std::tuple{cBL.get(), cTL.get(), lBL && lTL}}) {
        // Between two straight tracks (a straight path on a flat face): a plane, 2 x 2 points (lighter, and what the
        // fillets after it handle best).
        ON_NurbsSurface* s = flat
                                 ? flatQuad(a->PointAtStart(), b->PointAtStart(), b->PointAtEnd(), a->PointAtEnd())
                                 : ruledBetween(*a, *b);
        if (!s) {
            why = "The groove's walls could not be made.";
            return nullptr;
        }
        parts.push_back(brepOfSurface(s));
    }
    if (!closed) {
        parts.push_back(brepOfSurface(flatQuad(tl.front(), tr.front(), br.front(), bl.front())));
        parts.push_back(brepOfSurface(flatQuad(tl.back(), tr.back(), br.back(), bl.back())));
    }
    auto cutter = joinedSolid(parts, tol);
    if (!cutter) {
        why = "The groove's cutter did not close up into a solid (the path may turn too tightly for the width).";
        return nullptr;
    }
    return cutter;
}

std::string GrooveResult::text() const
{
    std::string s = "groove " + std::string(closedPath ? "round a closed path" : "along the path") + " " + fmt(pathLength) +
                    " long over " + std::to_string(facesCrossed) + (facesCrossed == 1 ? " face" : " faces");
    if (stationsCut) {
        s += "; measured at " + std::to_string(stationsCut) + " stations: width " + fmt(widthMin) +
             (widthMax - widthMin > 1e-6 * std::max(1.0, widthMax) ? " .. " + fmt(widthMax) : "") + ", depth " + fmt(depthMin) +
             (depthMax - depthMin > 1e-6 * std::max(1.0, depthMax) ? " .. " + fmt(depthMax) : "");
    }
    if (stations > stationsCut) s += " (" + std::to_string(stations - stationsCut) + " stations not cut)";
    return s;
}

namespace {
std::unique_ptr<ON_Curve> offsetInward(const ON_Curve& c, const ON_Plane& plane, double d, double tol);
std::unique_ptr<ON_Brep> frustum(const ON_Curve& bottom, const ON_Curve& top, const ON_3dVector& up, double tol);
}  // namespace

std::unique_ptr<ON_Brep> planarRingCutter(const ON_Brep& body, const ON_Curve& path, double width, double depth, double tol, std::string& why,
                                          int* facesCrossed)
{
    // Batch 35 (34F issue 2): a closed path in one plane running round the solid's sides (the surface's normal lies in
    // the path's plane all along: a parting line round a box or a block) is cut as a flat ring: the path offset in its
    // plane inward by the depth (the floor) and outward past the surface, both stood up the width across the plane, the
    // ring between them taken away. Sharp corners stay sharp (the inward offset keeps them), every face is flat on a box,
    // and the cut is one Boolean of light pieces (the swept cutter at a box's sharp corners did not join, and at 40000
    // mm took over 90 s). Null (no `why`) when the path is not such a ring: the swept cutter is used then.
    if (!path.IsClosed() || !(width > 2 * tol) || !(depth > tol)) return nullptr;
    ON_Plane plane;
    if (!path.IsPlanar(&plane, tol)) return nullptr;
    const ON_Interval dom = path.Domain();
    const int K = 64;
    std::set<int> faces;
    for (int i = 0; i < K; ++i) {
        const BrepNearest nb = nearestOnBrep(body, path.PointAt(dom.ParameterAt(double(i) / K)), tol);
        if (nb.face < 0 || nb.distance > std::max(10 * tol, 1e-3 * width)) return nullptr;
        // The normal lies in the plane (within 5 degrees) everywhere along it.
        if (std::abs(outwardNormal(body, nb.face, nb.u, nb.v) * plane.zaxis) > std::sin(5 * ON_PI / 180)) return nullptr;
        faces.insert(nb.face);
    }
    const double h = std::max(width, depth);
    auto inner = offsetInward(path, plane, depth, tol), outer = offsetInward(path, plane, -h, tol);
    if (!inner || !outer) return nullptr;
    auto prism = [&](const ON_Curve& c) -> std::unique_ptr<ON_Brep> {
        std::unique_ptr<ON_Curve> lo(c.DuplicateCurve()), hi(c.DuplicateCurve());
        lo->Translate(-0.5 * width * plane.zaxis);
        hi->Translate(0.5 * width * plane.zaxis);
        return frustum(*lo, *hi, plane.zaxis, tol);
    };
    auto pIn = prism(*inner), pOut = prism(*outer);
    if (!pIn || !pOut) return nullptr;
    BooleanResult ring = booleanSolids(*pOut, *pIn, BooleanOp::Difference, tol);
    if (!ring.error.empty() || ring.breps.size() != 1) return nullptr;
    if (facesCrossed) *facesCrossed = int(faces.size());
    why.clear();
    return std::move(ring.breps[0]);
}

namespace {
GrooveResult cutGrooveAt(const ON_Brep& body, const ON_Curve& path, const GrooveOptions& o, double tol)
{
    GrooveResult r;
    if (!body.IsSolid()) {
        r.why = "Grooves are cut in closed solids; give a closed polysurface (OffsetSrf Solid=Yes thickens a surface).";
        return r;
    }
    r.closedPath = path.IsClosed() != 0;
    r.pathLength = arcLength(path, path.Domain().Min(), path.Domain().Max());
    auto cutter = planarRingCutter(body, path, o.width, o.depth, tol, r.why, &r.facesCrossed);
    if (cutter) r.notes.push_back("cut as a flat ring in the path's plane (the path runs round the sides)");
    if (!cutter) cutter = grooveCutter(body, path, o.width, o.depth, tol, r.why, &r.facesCrossed);
    if (!cutter) return r;
    BooleanResult b = booleanSolids(body, *cutter, BooleanOp::Difference, tol);
    if (!b.error.empty() || b.breps.empty()) {
        r.why = b.error.empty() ? "The groove cut nothing away." : "The groove could not be cut: " + b.error;
        return r;
    }
    if (!b.meet) {
        r.why = "The groove does not reach the solid.";
        return r;
    }
    if (b.breps.size() > 1) r.notes.push_back("the groove cuts the solid into " + std::to_string(b.breps.size()) + " pieces: the largest is kept");
    size_t big = 0;
    for (size_t i = 1; i < b.breps.size(); ++i)
        if (b.breps[i]->BoundingBox().Diagonal().Length() > b.breps[big]->BoundingBox().Diagonal().Length()) big = i;
    std::unique_ptr<ON_Brep> cur = std::move(b.breps[big]);
    const ON_Brep cut = *cur;
    std::vector<int> lips, floor;
    cutEdges(*cur, body, *cutter, tol, lips, floor);
    r.lipEdges = int(lips.size());
    r.floorEdges = int(floor.size());
    std::vector<std::string> kernels;
    if (o.floorRadius > 0 && !floor.empty()) {
        EdgeRoundResult f = finishEdges(*cur, floor, EdgeFinish::Fillet, o.floorRadius, tol);
        if (!f.brep || !f.failed.empty()) {
            r.why = "The floor's edges could not be rounded with radius " + fmt(o.floorRadius) + ": " + (f.why.empty() ? "" : f.why[0]);
            return r;
        }
        cur = std::move(f.brep);
        kernels.push_back(f.kernel);
        lips.clear(), floor.clear();
        cutEdges(*cur, body, *cutter, tol, lips, floor);
    }
    if (o.lips != EdgeFinish::None && o.lipSize > 0 && !lips.empty()) {
        const ON_Brep beforeLips = *cur;
        EdgeRoundResult f = finishEdges(*cur, lips, o.lips, o.lipSize, tol);
        if (!f.brep || !f.failed.empty()) {
            r.why = std::string("The groove's lips could not be ") +
                    (o.lips == EdgeFinish::Chamfer ? "chamfered" : o.lips == EdgeFinish::Blend ? "blended" : "rounded") + " with " +
                    fmt(o.lipSize) + ": " + (f.why.empty() ? "the kernel made nothing" : f.why[0]);
            return r;
        }
        cur = std::move(f.brep);
        kernels.push_back(f.kernel);
        if (o.lips == EdgeFinish::Chamfer) r.chamfer = chamferReport(beforeLips, *cur, tol);  // card 37B
        for (const auto& n : f.notes) r.notes.push_back(n);
    }
    for (const auto& k : kernels)
        if (r.kernel.find(k) == std::string::npos) r.kernel += (r.kernel.empty() ? "" : "+") + k;
    if (!kernels.empty()) r.rounding = roundingReport(cut, *cur, tol);
    // Measured back: at stations along the path, the walls either side at half depth and the floor under the middle.
    {
        RayCaster rc(*cur);
        const int K = 12;
        bool first = true;
        for (int k = 0; k < K; ++k) {
            const double f = (k + 0.5) / K;
            const std::vector<double> t = parametersAtLengths(path, {f * r.pathLength});
            if (t.empty()) continue;
            const BrepNearest nb = nearestOnBrep(body, path.PointAt(t[0]), tol);
            if (nb.face < 0) continue;
            ++r.stations;
            const ON_3dVector n = outwardNormal(body, nb.face, nb.u, nb.v);
            ON_3dVector tan = path.TangentAt(t[0]);
            tan = tan - (tan * n) * n;
            if (!tan.Unitize()) continue;
            ON_3dVector side = ON_CrossProduct(tan, n);
            side.Unitize();
            const ON_3dPoint q = nb.point - 0.5 * o.depth * n;
            const double a = rc.cast(q, side, 2 * o.width), b2 = rc.cast(q, -side, 2 * o.width), d = rc.cast(q, -n, 2 * o.depth);
            if (a < 0 || b2 < 0 || d < 0) continue;
            const double w = a + b2, dep = 0.5 * o.depth + d;
            if (first) r.widthMin = r.widthMax = w, r.depthMin = r.depthMax = dep, first = false;
            r.widthMin = std::min(r.widthMin, w), r.widthMax = std::max(r.widthMax, w);
            r.depthMin = std::min(r.depthMin, dep), r.depthMax = std::max(r.depthMax, dep);
            ++r.stationsCut;
        }
    }
    r.brep = std::move(cur);
    return r;
}
}  // namespace

GrooveResult cutGroove(const ON_Brep& body, const ON_Curve& path, const GrooveOptions& o, double tol)
{
    GrooveResult r = cutGrooveAt(body, path, o, tol);
    if (r.brep || o.floorRadius <= 0 || r.floorEdges == 0 || interrupted()) return r;
    // Card 77L: the floor's edges could not be rounded. Where the path crosses a groove as deep as this one the floors
    // are one face with rounded edges running into it from four sides, which the own kernel does not fill; with this
    // floor a hair lower each groove's rounding runs through by itself.
    bool crosses = false;
    const ON_Interval dom = path.Domain();
    for (int i = 1; i < 64 && !crosses; ++i) {
        const BrepNearest nb = nearestOnBrep(body, path.PointAt(dom.ParameterAt(i / 64.0)), tol);
        crosses = nb.face >= 0 && nb.distance > 0.1 * std::min(o.width, o.depth);
    }
    const double hair = 50 * tol;
    if (!crosses || hair > 0.1 * o.depth) return r;
    GrooveOptions lower = o;
    lower.depth += hair;
    GrooveResult again = cutGrooveAt(body, path, lower, tol);
    if (!again.brep) return r;
    again.notes.push_back("cut " + fmt(hair) + " deeper than asked: at the same depth as the groove it crosses, the floor's edges could not be rounded");
    return again;
}

// ------------------------------------------------------------------------------------------------- recess
namespace {

// The closed curve offset inwards (towards its smaller side) by `d` in `plane`; d < 0 outwards. Null on failure.
std::unique_ptr<ON_Curve> offsetInward(const ON_Curve& c, const ON_Plane& plane, double d, double tol)
{
    if (std::abs(d) <= tol) return std::unique_ptr<ON_Curve>(c.DuplicateCurve());
    const double size0 = c.BoundingBox().Diagonal().Length();
    std::unique_ptr<ON_Curve> best;
    double bestSize = 0;
    for (double sgn : {1.0, -1.0}) {
        OffsetResult r = offsetCurve(c, plane, sgn * std::abs(d), OffsetCorner::Sharp, tol);
        if (r.curves.size() != 1 || !r.curves[0] || !r.curves[0]->IsClosed()) continue;
        const double s = r.curves[0]->BoundingBox().Diagonal().Length();
        const bool want = d > 0 ? s < size0 : s > size0;
        if (!want) continue;
        if (!best || (d > 0 ? s < bestSize : s > bestSize)) best = std::move(r.curves[0]), bestSize = s;
    }
    return best;
}

// The plane area inside a closed planar curve and the point in its middle (area-weighted, from samples).
double areaAndMiddle(const ON_Curve& c, const ON_Plane& plane, ON_3dPoint& middle)
{
    const int n = 400;
    double A = 0, cx = 0, cy = 0;
    ON_2dPoint prev;
    for (int i = 0; i <= n; ++i) {
        double x, y;
        plane.ClosestPointTo(c.PointAt(c.Domain().ParameterAt(double(i) / n)), &x, &y);
        const ON_2dPoint p(x, y);
        if (i > 0) {
            const double cr = prev.x * p.y - p.x * prev.y;
            A += cr;
            cx += (prev.x + p.x) * cr;
            cy += (prev.y + p.y) * cr;
        }
        prev = p;
    }
    A *= 0.5;
    if (std::abs(A) < 1e-300) {
        middle = plane.origin;
        return 0;
    }
    middle = plane.PointAt(cx / (6 * A), cy / (6 * A));
    return std::abs(A);
}

// The solid between `bottom` and `top` (closed planar curves, the same pieces one to one): walls ruled between their
// pieces, both ends flat. Null when they do not match.
std::unique_ptr<ON_Brep> frustum(const ON_Curve& bottom, const ON_Curve& top, const ON_3dVector& up, double tol)
{
    auto pb = explodeCurve(bottom, tol), pt = explodeCurve(top, tol);
    if (pb.size() != pt.size() || pb.empty()) return nullptr;
    std::vector<std::unique_ptr<ON_Brep>> parts;
    // Pair each bottom piece with the top piece starting nearest it (the offsets keep the order, maybe from another start).
    size_t shift = 0;
    double best = 1e300;
    for (size_t k = 0; k < pt.size(); ++k) {
        const double d = pt[k]->PointAtStart().DistanceTo(pb[0]->PointAtStart());
        if (d < best) best = d, shift = k;
    }
    for (size_t i = 0; i < pb.size(); ++i) {
        ON_NurbsCurve a, b;
        if (!pb[i]->GetNurbForm(a) || !pt[(i + shift) % pt.size()]->GetNurbForm(b)) return nullptr;
        if (a.PointAtStart().DistanceTo(b.PointAtStart()) > a.PointAtStart().DistanceTo(b.PointAtEnd())) b.Reverse();
        auto* s = new ON_NurbsSurface;
        if (!s->CreateRuledSurface(a, b)) {
            delete s;
            return nullptr;
        }
        parts.push_back(brepOfSurface(s));
    }
    for (const ON_Curve* c : {&bottom, &top}) {
        PlanarSurfaces ps = planarSurfaces({c}, up, tol);
        if (ps.breps.size() != 1) return nullptr;
        parts.push_back(std::move(ps.breps[0]));
    }
    return joinedSolid(parts, tol);
}

}  // namespace

std::string RecessResult::text() const
{
    return "depth measured " + fmt(depthMeasured) + ", floor area " + fmt(floorArea) + ", outline " + fmt(outlineLength) + " long";
}

RecessResult recessFace(const ON_Brep& body, int face, const ON_Curve* region, const RecessOptions& o, double tol)
{
    RecessResult r;
    if (!body.IsSolid()) {
        r.why = "Recesses are made in closed solids.";
        return r;
    }
    if (face < 0 || face >= body.m_F.Count()) {
        r.why = "There is no such face.";
        return r;
    }
    const ON_BrepFace& F = body.m_F[face];
    ON_Plane plane;
    if (!F.IsPlanar(&plane, tol)) {
        r.why = "The face is not flat: recess works on flat faces (cut a groove round a closed curve on a curved face).";
        return r;
    }
    if (!(std::abs(o.depth) > tol)) {
        r.why = "The depth must not be zero.";
        return r;
    }
    if (!(o.draft >= 0 && o.draft < 60)) {
        r.why = "The draft is an angle from 0 to 60 degrees.";
        return r;
    }
    // The face's outward normal (its plane turned to it).
    {
        double u, v;
        nearestOnSurface(*F.SurfaceOf(), plane.origin, u, v);
        const ON_3dVector n = outwardNormal(body, face, u, v);
        if (n * plane.zaxis < 0) plane.Flip();
    }
    const ON_3dVector n = plane.zaxis;
    std::unique_ptr<ON_Curve> outline;
    if (region) {
        if (!region->IsClosed()) {
            r.why = "The recess's outline must be a closed curve.";
            return r;
        }
        outline.reset(region->DuplicateCurve());
        ON_Xform proj;
        proj.PlanarProjection(plane);
        outline->Transform(proj);
    } else {
        if (!(o.margin > tol)) {
            r.why = "Give a margin (how far inside the face's border the recess starts) or a closed curve for its outline.";
            return r;
        }
        const ON_BrepLoop* L = F.OuterLoop();
        if (!L) {
            r.why = "The face has no outer border.";
            return r;
        }
        std::vector<std::unique_ptr<ON_Curve>> segs;
        for (int ti = 0; ti < L->m_ti.Count(); ++ti) {
            const ON_BrepTrim& T = body.m_T[L->m_ti[ti]];
            if (T.m_ei < 0) continue;
            std::unique_ptr<ON_Curve> c(body.m_E[T.m_ei].DuplicateCurve());
            if (T.m_bRev3d) c->Reverse();
            segs.push_back(std::move(c));
        }
        auto border = curveFromSegments(std::move(segs), true);
        if (!border) {
            r.why = "The face's border could not be followed.";
            return r;
        }
        outline = offsetInward(*border, plane, o.margin, tol);
        if (!outline) {
            r.why = "The face's border could not be inset by " + fmt(o.margin) + " (the margin may be too large for the face).";
            return r;
        }
    }
    ON_3dPoint middle;
    const double area = areaAndMiddle(*outline, plane, middle);
    r.outlineLength = arcLength(*outline, outline->Domain().Min(), outline->Domain().Max());
    const double depth = std::abs(o.depth);
    const bool pad = o.depth < 0;
    const double h = std::max(depth, 0.05 * outline->BoundingBox().Diagonal().Length());
    const double slope = std::tan(o.draft * ON_PI / 180.0);
    // The cutter (or pad): from `h` beyond the face down to the depth (a pad: from h inside the body up to its top); the
    // walls lean by the draft: the outline at the face, narrower towards the far end.
    auto moved = [&](const ON_Curve& c, double along, double inset) -> std::unique_ptr<ON_Curve> {
        ON_Plane pl = plane;
        std::unique_ptr<ON_Curve> out = offsetInward(c, pl, inset, tol);
        if (!out) return nullptr;
        out->Translate(along * n);
        return out;
    };
    std::unique_ptr<ON_Brep> tool;
    const double nearEnd = pad ? -0.5 * depth : h, farEnd = pad ? depth : -depth;
    if (o.draft <= 1e-9) {
        auto start = moved(*outline, nearEnd, 0);
        std::string why;
        if (start) tool = extrudeCurve(*start, (farEnd - nearEnd) * n, true, tol, why);
    } else {
        auto a = moved(*outline, nearEnd, -slope * std::abs(nearEnd) * (pad ? -1 : 1));
        auto b = moved(*outline, farEnd, slope * depth);
        if (a && b) tool = frustum(*b, *a, n, tol);
    }
    if (!tool || !tool->IsSolid()) {
        r.why = "The recess's walls could not be made (the draft may close the outline up before the depth).";
        return r;
    }
    BooleanResult b = booleanSolids(body, *tool, pad ? BooleanOp::Union : BooleanOp::Difference, tol);
    if (!b.error.empty() || b.breps.size() != 1 || !b.meet) {
        r.why = b.error.empty() ? "The recess did not change the solid in one piece." : "The recess could not be made: " + b.error;
        return r;
    }
    std::unique_ptr<ON_Brep> cur = std::move(b.breps[0]);
    const ON_Brep made = *cur;
    std::vector<int> rim, floor;
    cutEdges(*cur, body, *tool, tol, rim, floor);
    r.rimEdges = int(rim.size());
    r.floorEdges = int(floor.size());
    std::vector<std::string> kernels;
    if (o.floorRadius > 0 && !floor.empty()) {
        EdgeRoundResult f = finishEdges(*cur, floor, EdgeFinish::Fillet, o.floorRadius, tol);
        if (!f.brep || !f.failed.empty()) {
            r.why = "The floor's edges could not be rounded with radius " + fmt(o.floorRadius) + ": " + (f.why.empty() ? "" : f.why[0]);
            return r;
        }
        cur = std::move(f.brep);
        kernels.push_back(f.kernel);
        rim.clear(), floor.clear();
        cutEdges(*cur, body, *tool, tol, rim, floor);
    }
    if (o.rim != EdgeFinish::None && o.rimSize > 0 && !rim.empty()) {
        const ON_Brep beforeRim = *cur;
        EdgeRoundResult f = finishEdges(*cur, rim, o.rim, o.rimSize, tol);
        if (!f.brep || !f.failed.empty()) {
            r.why = std::string("The rim could not be ") + (o.rim == EdgeFinish::Chamfer ? "chamfered" : o.rim == EdgeFinish::Blend ? "blended" : "rounded") +
                    " with " + fmt(o.rimSize) + ": " + (f.why.empty() ? "the kernel made nothing" : f.why[0]);
            return r;
        }
        cur = std::move(f.brep);
        kernels.push_back(f.kernel);
        if (o.rim == EdgeFinish::Chamfer) r.chamfer = chamferReport(beforeRim, *cur, tol);  // card 37B
        for (const auto& n : f.notes) r.notes.push_back(n);
    }
    for (const auto& k : kernels)
        if (r.kernel.find(k) == std::string::npos) r.kernel += (r.kernel.empty() ? "" : "+") + k;
    if (!kernels.empty()) r.rounding = roundingReport(made, *cur, tol);
    {
        RayCaster rc(*cur);
        if (pad) {
            const double d = rc.cast(middle + (depth + h) * n, -n, depth + 2 * h);
            r.depthMeasured = d >= 0 ? -(depth + h - d) : 0;
        } else {
            const double d = rc.cast(middle + h * n, -n, depth + 2 * h);
            r.depthMeasured = d >= 0 ? d - h : 0;
        }
    }
    {
        const double inset = slope * depth;
        auto far = offsetInward(*outline, plane, inset, tol);
        ON_3dPoint m2;
        r.floorArea = far ? areaAndMiddle(*far, plane, m2) : area;
    }
    if (std::abs(std::abs(r.depthMeasured) - depth) > 10 * tol)
        r.notes.push_back("the floor was found " + fmt(std::abs(r.depthMeasured)) + " from the face at the outline's middle (asked " + fmt(depth) +
                          "): the middle may lie outside the outline");
    r.brep = std::move(cur);
    return r;
}

// ------------------------------------------------------------------------------------------------- chains
std::vector<int> faceLoopEdges(const ON_Brep& b, int face)
{
    std::vector<int> out;
    if (face < 0 || face >= b.m_F.Count()) return out;
    const ON_BrepLoop* L = b.m_F[face].OuterLoop();
    if (!L) return out;
    for (int ti = 0; ti < L->m_ti.Count(); ++ti) {
        const int e = b.m_T[L->m_ti[ti]].m_ei;
        if (e >= 0 && b.m_E[e].m_ti.Count() == 2 && std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
    }
    return out;
}

double chainLength(const ON_Brep& b, const std::vector<int>& edges)
{
    double L = 0;
    for (int e : edges) L += arcLength(b.m_E[e], b.m_E[e].Domain().Min(), b.m_E[e].Domain().Max());
    return L;
}

std::vector<EdgeShape> chainShapes(const ON_Brep& b, const std::vector<int>& edges, const std::vector<double>& radii)
{
    std::vector<EdgeShape> out;
    if (edges.empty() || radii.empty()) return out;
    const double L = chainLength(b, edges);
    auto radiusAt = [&](double s) {
        if (radii.size() == 1 || L <= 0) return radii[0];
        const double x = std::clamp(s / L, 0.0, 1.0) * double(radii.size() - 1);
        const size_t i = std::min(size_t(x), radii.size() - 2);
        return radii[i] + (x - double(i)) * (radii[i + 1] - radii[i]);
    };
    double s = 0;
    for (size_t k = 0; k < edges.size(); ++k) {
        const ON_BrepEdge& E = b.m_E[edges[k]];
        // The edge's end met first along the chain: the one it shares with the edge before (or, for the first, the one it
        // does not share with the next).
        bool forward = true;
        if (k > 0) {
            const ON_BrepEdge& P = b.m_E[edges[k - 1]];
            forward = E.m_vi[0] == P.m_vi[0] || E.m_vi[0] == P.m_vi[1];
        } else if (edges.size() > 1) {
            const ON_BrepEdge& Nx = b.m_E[edges[1]];
            forward = !(E.m_vi[0] == Nx.m_vi[0] || E.m_vi[0] == Nx.m_vi[1]);
        }
        const double len = arcLength(E, E.Domain().Min(), E.Domain().Max());
        EdgeShape sh;
        sh.edge = edges[k];
        const ON_3dPoint a = E.PointAtStart(), z = E.PointAtEnd();
        sh.radii.emplace_back(forward ? a : z, radiusAt(s));
        // Points of the law falling inside this edge.
        if (radii.size() > 2)
            for (size_t i = 1; i + 1 < radii.size(); ++i) {
                const double si = L * double(i) / double(radii.size() - 1);
                if (si <= s + 1e-9 * L || si >= s + len - 1e-9 * L) continue;
                const double f = (si - s) / len;
                const std::vector<double> t = parametersAtLengths(E, {(forward ? f : 1 - f) * len});
                if (!t.empty()) sh.radii.emplace_back(E.PointAt(t[0]), radii[i]);
            }
        sh.radii.emplace_back(forward ? z : a, radiusAt(s + len));
        out.push_back(std::move(sh));
        s += len;
    }
    return out;
}

double rayToBrep(const ON_Brep& b, const ON_3dPoint& origin, const ON_3dVector& dir, double reach)
{
    ON_3dVector d = dir;
    if (!d.Unitize()) return -1;
    return RayCaster(b).cast(origin, d, reach);
}

std::vector<double> raysToBrep(const ON_Brep& b, const std::vector<ON_3dPoint>& origins, const ON_3dVector& dir, double reach)
{
    std::vector<double> out(origins.size(), -1.0);
    ON_3dVector d = dir;
    if (!d.Unitize() || origins.empty()) return out;
    const RayCaster rc(b);
    for (size_t i = 0; i < origins.size(); ++i) out[i] = rc.cast(origins[i], d, reach);
    return out;
}

std::function<double(const ON_3dPoint&, const ON_3dVector&, double)> brepRays(const ON_Brep& b)
{
    auto rc = std::make_shared<RayCaster>(b);
    return [rc](const ON_3dPoint& o, const ON_3dVector& dir, double reach) {
        ON_3dVector d = dir;
        return d.Unitize() ? rc->cast(o, d, reach) : -1.0;
    };
}

// ------------------------------------------------------------------------------------------------- mirrored features
ON_BoundingBox facesBox(const ON_Brep& b, const std::vector<int>& faces, double margin)
{
    // The trimmed faces' extent: their mesh's points (a face's own box is its whole surface's, which after a Boolean that
    // merged faces may run far past the part used), with their edges.
    ON_BoundingBox box;
    std::vector<MeshSource> src;
    const ON_Mesh m = closedMesh(b, meshQuality(b, 1), nullptr, &src);
    for (int vi = 0; vi < m.m_V.Count() && size_t(vi) < src.size(); ++vi)
        if (std::find(faces.begin(), faces.end(), src[size_t(vi)].face) != faces.end()) box.Set(ON_3dPoint(m.m_V[vi]), true);
    for (int f : faces) {
        if (f < 0 || f >= b.m_F.Count()) continue;
        const ON_BrepFace& F = b.m_F[f];
        for (int li = 0; li < F.m_li.Count(); ++li) {
            const ON_BrepLoop& L = b.m_L[F.m_li[li]];
            for (int ti = 0; ti < L.m_ti.Count(); ++ti)
                if (const int e = b.m_T[L.m_ti[ti]].m_ei; e >= 0) box.Union(b.m_E[e].BoundingBox());
        }
    }
    if (box.IsValid() && margin > 0) {
        box.m_min -= ON_3dVector(margin, margin, margin);
        box.m_max += ON_3dVector(margin, margin, margin);
    }
    return box;
}

std::string MirrorRegionResult::text() const
{
    char buf[400];
    std::snprintf(buf, sizeof buf, "the piece in the box %s,%s,%s .. %s,%s,%s (volume %s) put again at its mirror image %s,%s,%s .. %s,%s,%s; the solid's volume %s -> %s",
                  fmt(region.m_min.x).c_str(), fmt(region.m_min.y).c_str(), fmt(region.m_min.z).c_str(), fmt(region.m_max.x).c_str(),
                  fmt(region.m_max.y).c_str(), fmt(region.m_max.z).c_str(), fmt(pieceVolume).c_str(), fmt(mirrored.m_min.x).c_str(),
                  fmt(mirrored.m_min.y).c_str(), fmt(mirrored.m_min.z).c_str(), fmt(mirrored.m_max.x).c_str(), fmt(mirrored.m_max.y).c_str(),
                  fmt(mirrored.m_max.z).c_str(), fmt(volumeBefore).c_str(), fmt(volumeAfter).c_str());
    return buf;
}

MirrorRegionResult mirrorRegion(const ON_Brep& body, const ON_BoundingBox& region, const ON_Plane& plane, double tol)
{
    MirrorRegionResult r;
    r.region = region;
    if (!body.IsSolid()) {
        r.why = "Features are mirrored inside closed solids.";
        return r;
    }
    if (!region.IsValid()) {
        r.why = "The feature has no faces to mirror.";
        return r;
    }
    // The region on one side of the plane.
    double lo = 1e300, hi = -1e300;
    ON_3dPoint corners[8];
    region.GetCorners(corners);
    for (const ON_3dPoint& c : corners) {
        const double d = plane.DistanceTo(c);
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    if (lo < tol && hi > -tol) {
        r.why = "The feature (with its margin) reaches across the mirror plane; its mirror image would overlap it.";
        return r;
    }
    ON_Xform mirror;
    mirror.Mirror(plane.origin, plane.zaxis);
    const ON_3dPoint a = region.m_min, z = region.m_max;
    ON_3dPoint box[8] = {ON_3dPoint(a.x, a.y, a.z), ON_3dPoint(z.x, a.y, a.z), ON_3dPoint(z.x, z.y, a.z), ON_3dPoint(a.x, z.y, a.z),
                         ON_3dPoint(a.x, a.y, z.z), ON_3dPoint(z.x, a.y, z.z), ON_3dPoint(z.x, z.y, z.z), ON_3dPoint(a.x, z.y, z.z)};
    std::unique_ptr<ON_Brep> R(ON_BrepBox(box));
    if (!R) {
        r.why = "The feature's box could not be made.";
        return r;
    }
    if (meshVolume(*R) < 0) R->Flip();
    r.volumeBefore = meshVolume(body);
    BooleanResult piece = booleanSolids(body, *R, BooleanOp::Intersection, tol);
    if (!piece.error.empty() || piece.breps.empty()) {
        r.why = "The feature's piece could not be cut out: " + (piece.error.empty() ? std::string("nothing of the solid is in its box") : piece.error);
        return r;
    }
    std::unique_ptr<ON_Brep> Rm(new ON_Brep(*R));
    Rm->Transform(mirror);
    if (meshVolume(*Rm) < 0) Rm->Flip();
    r.mirrored = Rm->BoundingBox();
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (auto& p : piece.breps) {
        r.pieceVolume += meshVolume(*p);
        p->Transform(mirror);
        if (meshVolume(*p) < 0) p->Flip();
        pieces.push_back(std::move(p));
    }
    BooleanResult cut = booleanSolids(body, *Rm, BooleanOp::Difference, tol);
    if (!cut.error.empty()) {
        r.why = "The place for the mirror image could not be cleared: " + cut.error;
        return r;
    }
    std::vector<const ON_Brep*> first, second;
    for (const auto& b : cut.breps) first.push_back(b.get());
    if (first.empty()) first.push_back(&body);
    for (const auto& p : pieces) second.push_back(p.get());
    std::vector<const ON_Brep*> all = first;
    all.insert(all.end(), second.begin(), second.end());
    BooleanResult joined = booleanSets(all, {}, BooleanOp::Union, tol);
    if (!joined.error.empty() || joined.breps.empty()) {
        r.why = "The mirrored piece could not be joined on: " + (joined.error.empty() ? std::string("nothing was made") : joined.error);
        return r;
    }
    if (joined.breps.size() > 1) {
        r.why = "The mirrored piece does not join the solid (" + std::to_string(joined.breps.size()) +
                " solids would be left): the solid is not symmetric where the feature's mirror image goes.";
        return r;
    }
    r.brep = std::move(joined.breps[0]);
    r.volumeAfter = meshVolume(*r.brep);
    return r;
}

}  // namespace dn
