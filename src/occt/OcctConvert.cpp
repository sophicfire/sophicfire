// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ON_Brep <-> TopoDS_Shape: see OcctConvert.h.
#include "occt/OcctConvert.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom2dConvert.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <ShapeFix_Edge.hxx>
#include <Standard_Failure.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array2OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_DataMapOfShapeInteger.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

namespace dn::occt {
namespace {

constexpr double kMinTol = 1e-7;  // OCCT's Precision::Confusion()

double tolOr(double t, double fallback)
{
    return (t == ON_UNSET_VALUE || !(t >= 0)) ? fallback : std::max(t, kMinTol);
}

// openNURBS knots (order + cv_count - 2 of them) as OCCT distinct knots and multiplicities (the two end knots added).
void knotsToOcct(const double* knot, int order, int cvCount, TColStd_Array1OfReal*& knots, TColStd_Array1OfInteger*& mults)
{
    std::vector<double> flat;
    const int kc = order + cvCount - 2;
    flat.push_back(knot[0]);
    flat.insert(flat.end(), knot, knot + kc);
    flat.push_back(knot[kc - 1]);
    std::vector<double> k;
    std::vector<int> m;
    const double span = std::max(1.0, std::abs(flat.back() - flat.front()));
    for (double x : flat) {
        if (!k.empty() && std::abs(x - k.back()) <= 1e-14 * span)
            ++m.back();
        else {
            k.push_back(x);
            m.push_back(1);
        }
    }
    knots = new TColStd_Array1OfReal(1, int(k.size()));
    mults = new TColStd_Array1OfInteger(1, int(m.size()));
    for (size_t i = 0; i < k.size(); ++i) {
        knots->SetValue(int(i) + 1, k[i]);
        mults->SetValue(int(i) + 1, m[i]);
    }
}

// OCCT knots and multiplicities as openNURBS knots (flat, without the two end ones).
std::vector<double> knotsFromOcct(const TColStd_Array1OfReal& knots, const TColStd_Array1OfInteger& mults)
{
    std::vector<double> flat;
    for (int i = knots.Lower(); i <= knots.Upper(); ++i)
        for (int j = 0; j < mults(i); ++j) flat.push_back(knots(i));
    return std::vector<double>(flat.begin() + 1, flat.end() - 1);
}

Handle(Geom_BSplineCurve) curve3d(const ON_NurbsCurve& c0)
{
    ON_NurbsCurve c(c0);
    c.ClampEnd(2);
    const int n = c.CVCount();
    TColgp_Array1OfPnt poles(1, n);
    TColStd_Array1OfReal w(1, n);
    for (int i = 0; i < n; ++i) {
        ON_3dPoint p;
        c.GetCV(i, p);
        poles.SetValue(i + 1, gp_Pnt(p.x, p.y, p.z));
        w.SetValue(i + 1, c.Weight(i));
    }
    TColStd_Array1OfReal* k = nullptr;
    TColStd_Array1OfInteger* m = nullptr;
    knotsToOcct(c.m_knot, c.Order(), n, k, m);
    Handle(Geom_BSplineCurve) r = c.IsRational() ? new Geom_BSplineCurve(poles, w, *k, *m, c.Degree())
                                                 : new Geom_BSplineCurve(poles, *k, *m, c.Degree());
    delete k;
    delete m;
    return r;
}

Handle(Geom2d_BSplineCurve) curve2d(const ON_NurbsCurve& c0)
{
    ON_NurbsCurve c(c0);
    c.ClampEnd(2);
    const int n = c.CVCount();
    TColgp_Array1OfPnt2d poles(1, n);
    TColStd_Array1OfReal w(1, n);
    for (int i = 0; i < n; ++i) {
        ON_3dPoint p;
        c.GetCV(i, p);
        poles.SetValue(i + 1, gp_Pnt2d(p.x, p.y));
        w.SetValue(i + 1, c.Weight(i));
    }
    TColStd_Array1OfReal* k = nullptr;
    TColStd_Array1OfInteger* m = nullptr;
    knotsToOcct(c.m_knot, c.Order(), n, k, m);
    Handle(Geom2d_BSplineCurve) r = c.IsRational() ? new Geom2d_BSplineCurve(poles, w, *k, *m, c.Degree())
                                                   : new Geom2d_BSplineCurve(poles, *k, *m, c.Degree());
    delete k;
    delete m;
    return r;
}

// `reparam`: the NURBS form has other parameters than the surface (an arc's angle, ...), so trims must be mapped.
Handle(Geom_Surface) surface(const ON_Surface& s0, bool& reparam)
{
    reparam = false;
    if (const ON_PlaneSurface* ps = ON_PlaneSurface::Cast(&s0))
        if (ps->Domain(0) == ps->Extents(0) && ps->Domain(1) == ps->Extents(1)) {
            const ON_Plane& pl = ps->m_plane;
            return new Geom_Plane(gp_Ax3(gp_Pnt(pl.origin.x, pl.origin.y, pl.origin.z), gp_Dir(pl.zaxis.x, pl.zaxis.y, pl.zaxis.z),
                                         gp_Dir(pl.xaxis.x, pl.xaxis.y, pl.xaxis.z)));
        }
    ON_NurbsSurface s;
    const int got = s0.GetNurbForm(s);
    if (!got) return {};
    reparam = got == 2;
    s.ClampEnd(0, 2);
    s.ClampEnd(1, 2);
    const int nu = s.CVCount(0), nv = s.CVCount(1);
    TColgp_Array2OfPnt poles(1, nu, 1, nv);
    TColStd_Array2OfReal w(1, nu, 1, nv);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            ON_3dPoint p;
            s.GetCV(i, j, p);
            poles.SetValue(i + 1, j + 1, gp_Pnt(p.x, p.y, p.z));
            w.SetValue(i + 1, j + 1, s.Weight(i, j));
        }
    TColStd_Array1OfReal *ku = nullptr, *kv = nullptr;
    TColStd_Array1OfInteger *mu = nullptr, *mv = nullptr;
    knotsToOcct(s.m_knot[0], s.Order(0), nu, ku, mu);
    knotsToOcct(s.m_knot[1], s.Order(1), nv, kv, mv);
    Handle(Geom_Surface) r = s.IsRational()
                                 ? new Geom_BSplineSurface(poles, w, *ku, *kv, *mu, *mv, s.Degree(0), s.Degree(1))
                                 : new Geom_BSplineSurface(poles, *ku, *kv, *mu, *mv, s.Degree(0), s.Degree(1));
    delete ku;
    delete kv;
    delete mu;
    delete mv;
    return r;
}

ON_NurbsCurve onCurve(const Handle(Geom_BSplineCurve)& c)
{
    const int n = c->NbPoles();
    const bool rational = c->IsRational();
    ON_NurbsCurve r(3, rational, c->Degree() + 1, n);
    for (int i = 0; i < n; ++i) {
        const gp_Pnt p = c->Pole(i + 1);
        const double w = c->Weight(i + 1);
        if (rational)
            r.SetCV(i, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
        else
            r.SetCV(i, ON_3dPoint(p.X(), p.Y(), p.Z()));
    }
    const std::vector<double> k = knotsFromOcct(c->Knots(), c->Multiplicities());
    for (size_t i = 0; i < k.size(); ++i) r.m_knot[i] = k[i];
    r.ClampEnd(2);  // a curve once periodic may not end on its end control points
    return r;
}

ON_NurbsCurve onCurve2d(const Handle(Geom2d_BSplineCurve)& c)
{
    const int n = c->NbPoles();
    const bool rational = c->IsRational();
    ON_NurbsCurve r(2, rational, c->Degree() + 1, n);
    for (int i = 0; i < n; ++i) {
        const gp_Pnt2d p = c->Pole(i + 1);
        const double w = c->Weight(i + 1);
        if (rational)
            r.SetCV(i, ON_4dPoint(p.X() * w, p.Y() * w, 0, w));
        else
            r.SetCV(i, ON_3dPoint(p.X(), p.Y(), 0));
    }
    const std::vector<double> k = knotsFromOcct(c->Knots(), c->Multiplicities());
    for (size_t i = 0; i < k.size(); ++i) r.m_knot[i] = k[i];
    r.ClampEnd(2);
    return r;
}

// A rectangle of a plane given as a bilinear B-spline: back to ON_PlaneSurface (same parameters) when its sides are
// square and its parameters measure length.
ON_Surface* onSurface(const Handle(Geom_BSplineSurface)& s)
{
    if (s->UDegree() == 1 && s->VDegree() == 1 && s->NbUPoles() == 2 && s->NbVPoles() == 2 && !s->IsURational() &&
        !s->IsVRational()) {
        const gp_Pnt p00 = s->Pole(1, 1), p10 = s->Pole(2, 1), p01 = s->Pole(1, 2), p11 = s->Pole(2, 2);
        const double u0 = s->UKnot(1), u1 = s->UKnot(2), v0 = s->VKnot(1), v1 = s->VKnot(2);
        const gp_Vec du(p00, p10), dv(p00, p01);
        const double lu = du.Magnitude(), lv = dv.Magnitude();
        const double scale = std::max(1.0, std::max(lu, lv));
        if (lu > 0 && lv > 0 && std::abs(du.Dot(dv)) <= 1e-12 * lu * lv &&
            gp_Pnt(p10.XYZ() + dv.XYZ()).Distance(p11) <= 1e-12 * scale && std::abs(lu - (u1 - u0)) <= 1e-12 * scale &&
            std::abs(lv - (v1 - v0)) <= 1e-12 * scale) {
            const ON_3dVector x(du.X() / lu, du.Y() / lu, du.Z() / lu), y(dv.X() / lv, dv.Y() / lv, dv.Z() / lv);
            const ON_3dPoint o = ON_3dPoint(p00.X(), p00.Y(), p00.Z()) - u0 * x - v0 * y;
            auto* ps = new ON_PlaneSurface(ON_Plane(o, x, y));
            ps->SetDomain(0, u0, u1);
            ps->SetDomain(1, v0, v1);
            ps->SetExtents(0, ON_Interval(u0, u1), true);
            ps->SetExtents(1, ON_Interval(v0, v1), true);
            return ps;
        }
    }
    const int nu = s->NbUPoles(), nv = s->NbVPoles();
    const bool rational = s->IsURational() || s->IsVRational();
    auto* r = new ON_NurbsSurface(3, rational, s->UDegree() + 1, s->VDegree() + 1, nu, nv);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            const gp_Pnt p = s->Pole(i + 1, j + 1);
            const double w = s->Weight(i + 1, j + 1);
            if (rational)
                r->SetCV(i, j, ON_4dPoint(p.X() * w, p.Y() * w, p.Z() * w, w));
            else
                r->SetCV(i, j, ON_3dPoint(p.X(), p.Y(), p.Z()));
        }
    const std::vector<double> ku = knotsFromOcct(s->UKnots(), s->UMultiplicities());
    const std::vector<double> kv = knotsFromOcct(s->VKnots(), s->VMultiplicities());
    for (size_t i = 0; i < ku.size(); ++i) r->m_knot[0][i] = ku[i];
    for (size_t i = 0; i < kv.size(); ++i) r->m_knot[1][i] = kv[i];
    r->ClampEnd(0, 2);
    r->ClampEnd(1, 2);
    return r;
}

TopoDS_Shape toShapeImpl(const ON_Brep& b, std::string& why, std::vector<TopoDS_Edge>* edgesOut, std::vector<TopoDS_Face>* facesOut)
{
    BRep_Builder B;
    // Vertices.
    std::vector<TopoDS_Vertex> verts(size_t(b.m_V.Count()));
    for (int i = 0; i < b.m_V.Count(); ++i) {
        const ON_BrepVertex& v = b.m_V[i];
        B.MakeVertex(verts[size_t(i)], gp_Pnt(v.point.x, v.point.y, v.point.z), tolOr(v.m_tolerance, kMinTol));
    }
    // Edges with their 3D curves, in the edge's own parameters.
    std::vector<TopoDS_Edge> edges(size_t(b.m_E.Count()));
    std::vector<bool> sameParam(size_t(b.m_E.Count()), true);
    std::vector<Handle(Geom_BSplineCurve)> curves3d(size_t(b.m_E.Count()));
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        ON_NurbsCurve nc;
        if (!e.GetNurbForm(nc)) {
            why = "edge " + std::to_string(i) + " has no NURBS form";
            return {};
        }
        const ON_Interval d = e.Domain();
        nc.SetDomain(d[0], d[1]);
        TopoDS_Edge& E = edges[size_t(i)];
        curves3d[size_t(i)] = curve3d(nc);
        B.MakeEdge(E, curves3d[size_t(i)], tolOr(e.m_tolerance, kMinTol));
        B.Add(E, verts[size_t(e.m_vi[0])].Oriented(TopAbs_FORWARD));
        B.Add(E, verts[size_t(e.m_vi[1])].Oriented(TopAbs_REVERSED));
    }
    std::vector<TopoDS_Face> faces;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* srf = f.SurfaceOf();
        bool reparam = false;
        Handle(Geom_Surface) S = srf ? surface(*srf, reparam) : Handle(Geom_Surface)();
        if (S.IsNull()) {
            why = "face " + std::to_string(fi) + " has no NURBS form";
            return {};
        }
        TopoDS_Face F;
        B.MakeFace(F, S, kMinTol);
        // The face's curves on each edge, in the edge's parameters and direction. A seam edge has two (the one where
        // the trim runs with the edge first).
        std::map<int, std::vector<std::pair<bool, Handle(Geom2d_Curve)>>> pcurves;
        std::vector<TopoDS_Edge> degenerate(size_t(b.m_T.Count()));
        std::vector<int> toProject;
        for (int li : [&] {
                 std::vector<int> v;
                 for (int k = 0; k < f.m_li.Count(); ++k) v.push_back(f.m_li[k]);
                 return v;
             }()) {
            const ON_BrepLoop& loop = b.m_L[li];
            for (int k = 0; k < loop.m_ti.Count(); ++k) {
                const ON_BrepTrim& t = b.m_T[loop.m_ti[k]];
                ON_NurbsCurve nc;
                if (!t.GetNurbForm(nc)) {
                    why = "trim " + std::to_string(loop.m_ti[k]) + " has no NURBS form";
                    return {};
                }
                // On a surface whose NURBS form has other parameters: an iso trim (the usual case) is mapped exactly by its
                // control points; any other is left out here and projected by OCCT afterwards.
                bool project = false;
                if (reparam) {
                    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
                    for (int i = 0; i < nc.CVCount(); ++i) {
                        ON_3dPoint p;
                        nc.GetCV(i, p);
                        lo[0] = std::min(lo[0], p.x), hi[0] = std::max(hi[0], p.x);
                        lo[1] = std::min(lo[1], p.y), hi[1] = std::max(hi[1], p.y);
                    }
                    const double scale = 1e-12 * std::max({1.0, std::abs(lo[0]), std::abs(hi[0]), std::abs(lo[1]), std::abs(hi[1])});
                    if (hi[0] - lo[0] <= scale || hi[1] - lo[1] <= scale) {
                        for (int i = 0; i < nc.CVCount(); ++i) {
                            ON_4dPoint h;
                            nc.GetCV(i, h);
                            const double w = nc.IsRational() ? h.w : 1.0;
                            double u = 0, v = 0;
                            srf->GetNurbFormParameterFromSurfaceParameter(h.x / w, h.y / w, &u, &v);
                            nc.SetCV(i, nc.IsRational() ? ON_4dPoint(u * w, v * w, 0, w) : ON_4dPoint(u, v, 0, 1));
                        }
                    } else
                        project = true;
                }
                if (t.m_ei < 0) {  // a singular trim: a degenerated edge at its vertex
                    if (project) {
                        why = "a singular trim on a reparametrized surface is not an iso curve";
                        return {};
                    }
                    TopoDS_Edge& E = degenerate[size_t(loop.m_ti[k])];
                    const ON_Interval d = t.Domain();
                    B.MakeEdge(E);
                    B.UpdateEdge(E, curve2d(nc), F, kMinTol);
                    const TopoDS_Vertex& V = verts[size_t(t.m_vi[0])];
                    B.Add(E, V.Oriented(TopAbs_FORWARD));
                    B.Add(E, V.Oriented(TopAbs_REVERSED));
                    B.Degenerated(E, true);
                    B.Range(E, d[0], d[1]);
                    continue;
                }
                const ON_BrepEdge& e = b.m_E[t.m_ei];
                const ON_Interval ed = e.Domain();
                if (t.m_bRev3d) nc.Reverse();
                nc.SetDomain(ed[0], ed[1]);
                // Same speed as the edge's curve? (The usual case: the edge is the trim's image.)
                // OCCT holds every curve on a face to the edge's tolerance; when that is not met, SameParameter below
                // works out the curve and the tolerance itself.
                const double tol = tolOr(e.m_tolerance, kMinTol);
                if (project) {
                    sameParam[size_t(t.m_ei)] = false;
                    pcurves[t.m_ei].emplace_back(t.m_bRev3d, Handle(Geom2d_Curve)());
                    continue;
                }
                for (int s = 0; s <= 32 && sameParam[size_t(t.m_ei)]; ++s) {
                    const double p = ed.ParameterAt(s / 32.0);
                    const ON_3dPoint uv = nc.PointAt(p);
                    if (S->Value(uv.x, uv.y).Distance(curves3d[size_t(t.m_ei)]->Value(p)) > tol) sameParam[size_t(t.m_ei)] = false;
                }
                pcurves[t.m_ei].emplace_back(t.m_bRev3d, curve2d(nc));
            }
        }
        for (auto& [ei, pcs] : pcurves) {
            TopoDS_Edge& E = edges[size_t(ei)];
            const double tol = tolOr(b.m_E[ei].m_tolerance, kMinTol);
            if (pcs.size() == 2) {
                if (pcs[0].first) std::swap(pcs[0], pcs[1]);
                if (pcs[0].second.IsNull() || pcs[1].second.IsNull()) {
                    why = "a seam on a reparametrized surface is not an iso curve";
                    return {};
                }
                B.UpdateEdge(E, pcs[0].second, pcs[1].second, F, tol);
            } else if (pcs[0].second.IsNull())
                toProject.push_back(ei);
            else
                B.UpdateEdge(E, pcs[0].second, F, tol);
        }
        for (int k = 0; k < f.m_li.Count(); ++k) {
            const ON_BrepLoop& loop = b.m_L[f.m_li[k]];
            TopoDS_Wire W;
            B.MakeWire(W);
            for (int j = 0; j < loop.m_ti.Count(); ++j) {
                const ON_BrepTrim& t = b.m_T[loop.m_ti[j]];
                if (t.m_ei < 0)
                    B.Add(W, degenerate[size_t(loop.m_ti[j])]);
                else
                    B.Add(W, edges[size_t(t.m_ei)].Oriented(t.m_bRev3d ? TopAbs_REVERSED : TopAbs_FORWARD));
            }
            W.Closed(true);
            B.Add(F, W);
        }
        for (int ei : toProject) {
            TopoDS_Edge& E = edges[size_t(ei)];
            const ON_Interval d = b.m_E[ei].Domain();
            B.Range(E, d[0], d[1], true);
            ShapeFix_Edge fix;
            if (!fix.FixAddPCurve(E, F, false, 1e-6)) {
                why = "the curve of edge " + std::to_string(ei) + " on its face could not be projected";
                return {};
            }
        }
        faces.push_back(f.m_bRev ? TopoDS::Face(F.Reversed()) : F);
    }
    for (int i = 0; i < b.m_E.Count(); ++i) {
        TopoDS_Edge& E = edges[size_t(i)];
        const ON_Interval d = b.m_E[i].Domain();
        B.Range(E, d[0], d[1]);
        B.SameRange(E, true);
        B.SameParameter(E, sameParam[size_t(i)]);
    }
    // Faces sharing edges make one shell per connected piece.
    std::vector<int> piece(size_t(b.m_F.Count()), -1);
    int pieces = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        if (piece[size_t(fi)] >= 0) continue;
        std::vector<int> stack{fi};
        piece[size_t(fi)] = pieces;
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            for (int k = 0; k < b.m_F[f].m_li.Count(); ++k) {
                const ON_BrepLoop& loop = b.m_L[b.m_F[f].m_li[k]];
                for (int j = 0; j < loop.m_ti.Count(); ++j) {
                    const int ei = b.m_T[loop.m_ti[j]].m_ei;
                    if (ei < 0) continue;
                    for (int q = 0; q < b.m_E[ei].m_ti.Count(); ++q) {
                        const int g = b.m_T[b.m_E[ei].m_ti[q]].FaceIndexOf();
                        if (g >= 0 && piece[size_t(g)] < 0) {
                            piece[size_t(g)] = pieces;
                            stack.push_back(g);
                        }
                    }
                }
            }
        }
        ++pieces;
    }
    std::vector<TopoDS_Shape> parts;
    std::vector<TopoDS_Shell> closedShell;  // per part: its shell when closed (null when not)
    for (int p = 0; p < pieces; ++p) {
        TopoDS_Shell Sh;
        B.MakeShell(Sh);
        bool closed = true;
        for (int fi = 0; fi < b.m_F.Count(); ++fi) {
            if (piece[size_t(fi)] != p) continue;
            B.Add(Sh, faces[size_t(fi)]);
            for (int k = 0; k < b.m_F[fi].m_li.Count(); ++k) {
                const ON_BrepLoop& loop = b.m_L[b.m_F[fi].m_li[k]];
                for (int j = 0; j < loop.m_ti.Count(); ++j) {
                    const int ei = b.m_T[loop.m_ti[j]].m_ei;
                    if (ei >= 0 && b.m_E[ei].m_ti.Count() != 2) closed = false;
                }
            }
        }
        if (closed) {
            Sh.Closed(true);
            TopoDS_Solid So;
            B.MakeSolid(So);
            B.Add(So, Sh);
            parts.push_back(So);
            closedShell.push_back(Sh);
        } else {
            parts.push_back(Sh);
            closedShell.push_back(TopoDS_Shell());
        }
    }
    // 2026-12-25 (card HARD, 12_void_inside): a closed piece whose faces face in is a hollow of the solid it lies in
    // (the brep of a solid with a hollow has two closed pieces that share no edge): its shell goes into that solid, as
    // OCCT keeps a solid's hollows. As a solid of its own it was turned to face out below, and a box with a hollow went
    // out as two boxes, one inside the other.
    if (parts.size() > 1) {
        std::vector<double> volume(parts.size(), 0);
        for (size_t i = 0; i < parts.size(); ++i) {
            if (closedShell[i].IsNull()) continue;
            GProp_GProps g;
            BRepGProp::VolumeProperties(parts[i], g);
            volume[i] = g.Mass();
        }
        std::vector<int> into(parts.size(), -1);
        bool any = false;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (!(volume[i] < 0)) continue;
            TopExp_Explorer vx(parts[i], TopAbs_VERTEX);
            if (!vx.More()) continue;
            const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(vx.Current()));
            for (size_t j = 0; j < parts.size(); ++j) {
                if (!(volume[j] > 0) || (into[i] >= 0 && volume[j] >= volume[size_t(into[i])])) continue;
                BRepClass3d_SolidClassifier in(parts[j], at, 1e-7);
                if (in.State() == TopAbs_IN) into[i] = int(j);  // the smallest solid that holds it
            }
            any = any || into[i] >= 0;
        }
        if (any) {
            std::vector<TopoDS_Shape> kept;
            for (size_t i = 0; i < parts.size(); ++i)
                if (into[i] >= 0) {
                    TopoDS_Solid holder = TopoDS::Solid(parts[size_t(into[i])]);
                    B.Add(holder, closedShell[i]);
                }
            for (size_t i = 0; i < parts.size(); ++i)
                if (into[i] < 0) kept.push_back(parts[i]);
            parts = std::move(kept);
        }
    }
    TopoDS_Shape result;
    if (parts.size() == 1)
        result = parts[0];
    else {
        TopoDS_Compound C;
        B.MakeCompound(C);
        for (const auto& s : parts) B.Add(C, s);
        result = C;
    }
    if (edgesOut) *edgesOut = edges;
    if (facesOut) *facesOut = faces;
    BRepLib::SameParameter(result, 1e-5);
    for (TopExp_Explorer ex(result, TopAbs_SOLID); ex.More(); ex.Next()) {
        TopoDS_Solid so = TopoDS::Solid(ex.Current());
        BRepLib::OrientClosedSolid(so);
    }
    return result;
}

// A 3D curve over [f, l] as NURBS (its own parameters; openNURBS does not need them to match the trims').
ON_NurbsCurve nurbs3d(const Handle(Geom_Curve)& c, double f, double l)
{
    Handle(Geom_BSplineCurve) bc = Handle(Geom_BSplineCurve)::DownCast(c->Copy());
    if (bc.IsNull())
        bc = GeomConvert::CurveToBSplineCurve(new Geom_TrimmedCurve(c, f, l));
    else {
        if (bc->IsPeriodic()) bc->SetNotPeriodic();
        if (f > bc->FirstParameter() + 1e-12 || l < bc->LastParameter() - 1e-12) bc->Segment(f, l);
    }
    return onCurve(bc);
}

// A curve on a face over [f, l] as NURBS; false when the edge's range runs past a B-spline's own and it is not straight.
bool nurbs2d(const Handle(Geom2d_Curve)& pc, double f, double l, ON_NurbsCurve& nc)
{
    Handle(Geom2d_BSplineCurve) bc = Handle(Geom2d_BSplineCurve)::DownCast(pc->Copy());
    if (bc.IsNull()) {
        nc = onCurve2d(Geom2dConvert::CurveToBSplineCurve(new Geom2d_TrimmedCurve(pc, f, l)));
        return true;
    }
    if (bc->IsPeriodic()) bc->SetNotPeriodic();
    const double slack = 1e-9 * std::max(1.0, std::abs(l - f));
    if (f < bc->FirstParameter() - slack || l > bc->LastParameter() + slack) {
        if (bc->Degree() != 1 || bc->NbPoles() != 2) return false;
        const gp_Pnt2d a = pc->Value(f), z = pc->Value(l);
        nc = ON_NurbsCurve(2, false, 2, 2);
        nc.SetCV(0, ON_3dPoint(a.X(), a.Y(), 0));
        nc.SetCV(1, ON_3dPoint(z.X(), z.Y(), 0));
        nc.m_knot[0] = f;
        nc.m_knot[1] = l;
        return true;
    }
    if (f > bc->FirstParameter() + 1e-12 || l < bc->LastParameter() - 1e-12) bc->Segment(f, l);
    nc = onCurve2d(bc);
    return true;
}

Handle(Geom_Surface) basisOf(Handle(Geom_Surface) S)
{
    for (;;) {
        Handle(Geom_RectangularTrimmedSurface) r = Handle(Geom_RectangularTrimmedSurface)::DownCast(S);
        if (r.IsNull()) return S;
        S = r->BasisSurface();
    }
}

// A cylinder, cone, sphere or torus as an openNURBS surface of revolution with the same parameters as OCCT's (u the angle
// round the axis, v along the profile), so the curves on the face are copied as they are (no NurbsConvert, which takes
// most of the time of bringing a fillet back: docs/commands/fillet_drag.md). Null for other surfaces.
ON_Surface* revolvedOf(const Handle(Geom_Surface)& S, const TopLoc_Location& loc, double u0, double u1, double v0, double v1)
{
    if (!(u1 > u0) || u1 - u0 > 2 * M_PI + 1e-9) return nullptr;
    gp_Ax3 ax;
    ON_Curve* profile = nullptr;
    auto pt = [](const gp_Pnt& p) { return ON_3dPoint(p.X(), p.Y(), p.Z()); };
    auto vec = [](const gp_Dir& d) { return ON_3dVector(d.X(), d.Y(), d.Z()); };
    if (Handle(Geom_CylindricalSurface) c = Handle(Geom_CylindricalSurface)::DownCast(S); !c.IsNull()) {
        ax = c->Position();
        if (!loc.IsIdentity()) ax.Transform(loc.Transformation());
        const ON_3dPoint o = pt(ax.Location());
        const ON_3dVector x = vec(ax.XDirection()), z = vec(ax.Direction());
        auto* l = new ON_LineCurve(o + c->Radius() * x + v0 * z, o + c->Radius() * x + v1 * z);
        l->SetDomain(v0, v1);
        profile = l;
    } else if (Handle(Geom_ConicalSurface) k = Handle(Geom_ConicalSurface)::DownCast(S); !k.IsNull()) {
        ax = k->Position();
        if (!loc.IsIdentity()) ax.Transform(loc.Transformation());
        const ON_3dPoint o = pt(ax.Location());
        const ON_3dVector x = vec(ax.XDirection()), z = vec(ax.Direction());
        const double r = k->RefRadius(), sa = std::sin(k->SemiAngle()), ca = std::cos(k->SemiAngle());
        auto* l = new ON_LineCurve(o + (r + v0 * sa) * x + v0 * ca * z, o + (r + v1 * sa) * x + v1 * ca * z);
        l->SetDomain(v0, v1);
        profile = l;
    } else if (Handle(Geom_SphericalSurface) sp = Handle(Geom_SphericalSurface)::DownCast(S); !sp.IsNull()) {
        ax = sp->Position();
        if (!loc.IsIdentity()) ax.Transform(loc.Transformation());
        if (v0 < -M_PI / 2 - 1e-9 || v1 > M_PI / 2 + 1e-9) return nullptr;
        const ON_Plane meridian(pt(ax.Location()), vec(ax.XDirection()), vec(ax.Direction()));
        profile = new ON_ArcCurve(ON_Arc(ON_Circle(meridian, sp->Radius()), ON_Interval(v0, v1)));
    } else if (Handle(Geom_ToroidalSurface) t = Handle(Geom_ToroidalSurface)::DownCast(S); !t.IsNull()) {
        ax = t->Position();
        if (!loc.IsIdentity()) ax.Transform(loc.Transformation());
        if (!(v1 > v0) || v1 - v0 > 2 * M_PI + 1e-9) return nullptr;
        const ON_3dVector x = vec(ax.XDirection());
        const ON_Plane tube(pt(ax.Location()) + t->MajorRadius() * x, x, vec(ax.Direction()));
        profile = new ON_ArcCurve(ON_Arc(ON_Circle(tube, t->MinorRadius()), ON_Interval(v0, v1)));
    } else {
        return nullptr;
    }
    if (!profile->SetDomain(v0, v1)) {
        delete profile;
        return nullptr;
    }
    // OCCT turns from X towards Y; with left-handed axes Y is -(Z x X), a turn the other way round Z.
    ON_3dVector axis = vec(ax.Direction());
    if (!ax.Direct()) axis = -axis;
    auto* rev = new ON_RevSurface();
    rev->m_curve = profile;
    rev->m_axis = ON_Line(pt(ax.Location()), pt(ax.Location()) + axis);
    rev->m_angle = ON_Interval(u0, u1);
    rev->m_t = rev->m_angle;
    rev->m_bTransposed = false;
    if (!rev->IsValid()) {
        delete rev;
        return nullptr;
    }
    return rev;
}

// One brep from the faces of `s`. Faces on planes and B-spline surfaces are copied as they are (OCCT's NurbsConvert
// is not needed there, and it has been seen to spoil some such faces); others (cylinders, tori, ...) are each taken from
// a NurbsConvert of that face alone, where its surface and the curves on it are NURBS (converting only those faces, not
// the whole shape, is what keeps this fast enough for a preview while dragging: docs/commands/fillet_drag.md).
// A seam (an edge used twice by one face, on its closed side) must lie exactly on the face's domain boundary for
// openNURBS: one trim at the low end of u (or v), the other at the high end. OCCT's curves on a periodic surface can sit
// a whole period away, or a hair off the boundary (seen 2026-11-21: FilletEdge across a cylinder's seam came back "not
// valid: m_T[47] is a seam but m_iso is not N/E/W/S_iso"). Each such curve is moved by whole periods onto the domain and
// put exactly on the nearer boundary, and the two trims of one seam on opposite boundaries.
std::set<int> snapSeamTrims(ON_Brep& b)
{
    std::set<int> snapped;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* srf = f.SurfaceOf();
        if (!srf) continue;
        // The trims of this face by edge.
        std::map<int, std::vector<int>> byEdge;
        for (int k = 0; k < f.m_li.Count(); ++k)
            for (int j = 0; j < b.m_L[f.m_li[k]].m_ti.Count(); ++j) {
                const int ti = b.m_L[f.m_li[k]].m_ti[j];
                if (b.m_T[ti].m_ei >= 0) byEdge[b.m_T[ti].m_ei].push_back(ti);
            }
        for (const auto& [ei, tis] : byEdge) {
            if (tis.size() != 2) continue;
            int sides[2] = {-1, -1};
            int dir = -1;
            for (int d = 0; d < 2 && dir < 0; ++d) {
                const ON_Interval dom = srf->Domain(d);
                const double len = dom.Length(), tol = 1e-4 * len;
                bool ok = true;
                for (int s = 0; s < 2 && ok; ++s) {
                    const ON_NurbsCurve* c = ON_NurbsCurve::Cast(b.m_C2[b.m_T[tis[s]].m_c2i]);
                    if (!c) { ok = false; break; }
                    double lo = 1e300, hi = -1e300;
                    for (int i = 0; i < c->CVCount(); ++i) {
                        ON_3dPoint p;
                        c->GetCV(i, p);
                        lo = std::min(lo, p[d]), hi = std::max(hi, p[d]);
                    }
                    if (hi - lo > tol) { ok = false; break; }  // not constant in this direction
                    double m = 0.5 * (lo + hi);
                    while (m < dom.Min() - tol) m += len;  // a whole period off
                    while (m > dom.Max() + tol) m -= len;
                    if (std::abs(m - dom.Min()) <= tol) sides[s] = 0;
                    else if (std::abs(m - dom.Max()) <= tol) sides[s] = 1;
                    else ok = false;
                }
                if (!ok) continue;
                if (sides[0] == sides[1]) {
                    // Both on one boundary: the surface is closed this way, so the second belongs on the other one.
                    if (!srf->IsClosed(d)) continue;
                    sides[1] = 1 - sides[0];
                }
                dir = d;
                for (int s = 0; s < 2; ++s) {
                    ON_NurbsCurve* c = ON_NurbsCurve::Cast(b.m_C2[b.m_T[tis[s]].m_c2i]);
                    const double at = sides[s] ? dom.Max() : dom.Min();
                    for (int i = 0; i < c->CVCount(); ++i) {
                        ON_4dPoint p;
                        c->GetCV(i, p);
                        const double w = c->IsRational() ? p.w : 1.0;
                        p[d] = at * w;
                        c->SetCV(i, p);
                    }
                    snapped.insert(tis[s]);
                }
            }
        }
    }
    return snapped;
}

std::unique_ptr<ON_Brep> brepOfFaces(const TopoDS_Shape& s, std::string& why)
{
    auto b = std::make_unique<ON_Brep>();
    TopTools_IndexedMapOfShape vmap, emap;
    TopExp::MapShapes(s, TopAbs_VERTEX, vmap);
    TopExp::MapShapes(s, TopAbs_EDGE, emap);
    // Vertices and edges as converted, keyed to the originals' indices.
    TopTools_DataMapOfShapeInteger vmod, emod;
    for (int i = 1; i <= vmap.Extent(); ++i) {
        const TopoDS_Vertex& V = TopoDS::Vertex(vmap(i));
        const gp_Pnt p = BRep_Tool::Pnt(V);
        b->NewVertex(ON_3dPoint(p.X(), p.Y(), p.Z()), BRep_Tool::Tolerance(V));
        vmod.Bind(V, i);
    }
    std::vector<int> edgeOf(size_t(emap.Extent()) + 1, -1);
    for (int i = 1; i <= emap.Extent(); ++i) {
        const TopoDS_Edge E = TopoDS::Edge(emap(i).Oriented(TopAbs_FORWARD));
        emod.Bind(E, i);
        if (BRep_Tool::Degenerated(E)) continue;
        double f = 0, l = 0;
        TopLoc_Location loc;
        Handle(Geom_Curve) c = BRep_Tool::Curve(E, loc, f, l);
        if (c.IsNull()) {
            why = "an edge has no 3D curve";
            return {};
        }
        if (!loc.IsIdentity()) c = Handle(Geom_Curve)::DownCast(c->Transformed(loc.Transformation()));
        const int c3 = b->AddEdgeCurve(new ON_NurbsCurve(nurbs3d(c, f, l)));
        const int v0 = vmap.FindIndex(TopExp::FirstVertex(E)) - 1, v1 = vmap.FindIndex(TopExp::LastVertex(E)) - 1;
        ON_BrepEdge& e = b->NewEdge(b->m_V[v0], b->m_V[v1], c3, nullptr, BRep_Tool::Tolerance(E));
        edgeOf[size_t(i)] = e.m_edge_index;
    }
    for (TopExp_Explorer fx(s, TopAbs_FACE); fx.More(); fx.Next()) {
        TopoDS_Face F = TopoDS::Face(fx.Current().Oriented(TopAbs_FORWARD));
        TopLoc_Location loc;
        Handle(Geom_Surface) S = basisOf(BRep_Tool::Surface(F, loc));
        ON_Surface* srf = nullptr;
        if (Handle(Geom_Plane) pl = Handle(Geom_Plane)::DownCast(S); !pl.IsNull()) {
            gp_Ax3 ax = pl->Position();
            if (!loc.IsIdentity()) ax.Transform(loc.Transformation());
            const gp_Pnt o = ax.Location();
            const gp_Dir x = ax.XDirection(), y = ax.YDirection();
            double u0, u1, v0, v1;
            BRepTools::UVBounds(F, u0, u1, v0, v1);
            const double pad = 0.01 * std::max(1.0, std::max(u1 - u0, v1 - v0));
            auto* ps = new ON_PlaneSurface(ON_Plane(ON_3dPoint(o.X(), o.Y(), o.Z()), ON_3dVector(x.X(), x.Y(), x.Z()),
                                                    ON_3dVector(y.X(), y.Y(), y.Z())));
            ps->SetExtents(0, ON_Interval(u0 - pad, u1 + pad), true);
            ps->SetExtents(1, ON_Interval(v0 - pad, v1 + pad), true);
            srf = ps;
        } else {
            Handle(Geom_BSplineSurface) bs = Handle(Geom_BSplineSurface)::DownCast(S);
            double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
            if (bs.IsNull()) BRepTools::UVBounds(F, u0, u1, v0, v1);
            if (ON_Surface* rev = bs.IsNull() ? revolvedOf(S, loc, u0, u1, v0, v1) : nullptr) {
                srf = rev;
            } else if (bs.IsNull()) {  // other analytic surfaces: NurbsConvert's face instead
                BRepBuilderAPI_NurbsConvert nc(fx.Current(), true);
                // Its edges and vertices are new: known by the originals' indices.
                for (TopExp_Explorer ex(fx.Current(), TopAbs_EDGE); ex.More(); ex.Next()) {
                    const TopoDS_Edge E = TopoDS::Edge(ex.Current().Oriented(TopAbs_FORWARD));
                    const TopoDS_Shape m = nc.ModifiedShape(E);
                    if (!m.IsNull() && emod.IsBound(E)) emod.Bind(m.Oriented(TopAbs_FORWARD), emod.Find(E));
                }
                for (TopExp_Explorer ex(fx.Current(), TopAbs_VERTEX); ex.More(); ex.Next()) {
                    const TopoDS_Shape m = nc.ModifiedShape(ex.Current());
                    if (!m.IsNull() && vmod.IsBound(ex.Current())) vmod.Bind(m, vmod.Find(ex.Current()));
                }
                const TopoDS_Shape m = nc.ModifiedShape(fx.Current());
                if (m.IsNull() || m.ShapeType() != TopAbs_FACE) {
                    why = "a face's surface did not become NURBS";
                    return {};
                }
                F = TopoDS::Face(m.Oriented(TopAbs_FORWARD));
                bs = Handle(Geom_BSplineSurface)::DownCast(basisOf(BRep_Tool::Surface(F, loc)));
                if (bs.IsNull()) {
                    why = "a face's surface did not become NURBS";
                    return {};
                }
            }
            if (!srf) {
                bs = Handle(Geom_BSplineSurface)::DownCast(bs->Copy());
                if (!loc.IsIdentity()) bs->Transform(loc.Transformation());
                if (bs->IsUPeriodic()) bs->SetUNotPeriodic();
                if (bs->IsVPeriodic()) bs->SetVNotPeriodic();
                srf = onSurface(bs);
            }
        }
        ON_BrepFace& face = b->NewFace(b->AddSurface(srf));
        face.m_bRev = fx.Current().Orientation() == TopAbs_REVERSED;
        const TopoDS_Wire outer = BRepTools::OuterWire(F);
        for (TopExp_Explorer wx(F, TopAbs_WIRE); wx.More(); wx.Next()) {
            const TopoDS_Wire W = TopoDS::Wire(wx.Current());
            ON_BrepLoop& loop = b->NewLoop(W.IsSame(outer) ? ON_BrepLoop::outer : ON_BrepLoop::inner, face);
            for (BRepTools_WireExplorer we(W, F); we.More(); we.Next()) {
                const TopoDS_Edge E = we.Current();
                double f = 0, l = 0;
                Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(E, F, f, l);
                if (pc.IsNull()) {
                    why = "an edge has no curve on its face";
                    return {};
                }
                ON_NurbsCurve c2;
                if (!nurbs2d(pc, f, l, c2)) {
                    why = "a curve on a face does not cover its edge";
                    return {};
                }
                const bool rev = E.Orientation() == TopAbs_REVERSED;
                if (rev) c2.Reverse();
                const int c2i = b->AddTrimCurve(new ON_NurbsCurve(c2));
                if (!emod.IsBound(E)) {
                    why = "an edge of a converted face is not found";
                    return {};
                }
                const int ie = emod.Find(E);
                if (BRep_Tool::Degenerated(E)) {
                    const TopoDS_Vertex V = TopExp::FirstVertex(E);
                    if (!vmod.IsBound(V)) {
                        why = "a vertex of a converted face is not found";
                        return {};
                    }
                    b->NewSingularTrim(b->m_V[vmod.Find(V) - 1], loop, ON_Surface::not_iso, c2i);
                } else
                    b->NewTrim(b->m_E[edgeOf[size_t(ie)]], rev, loop, c2i);
            }
        }
    }
    // OCCT lets neighbouring curves on a face end apart within the edges' tolerance; openNURBS wants each trim to start
    // where the one before ends. Small gaps are closed by moving both ends to their middle.
    // 修正 2026-11-19 (用户：Fix it, after the batch 25 merge): "small" was 1e-5 in the face's (u, v) only, so RemoveFeature
    // on a face of a filleted box was refused: OCCT's result had two curves ending 1e-4 apart in u, a gap on the face far
    // inside the vertex's tolerance. Now a gap is also small when the two ends lie on the surface within the tolerance
    // of the vertex between them (and its edges').
    const std::set<int> seams = snapSeamTrims(*b);  // before the gaps below: a seam keeps its place, its neighbours meet it
    for (int li = 0; li < b->m_L.Count(); ++li) {
        const ON_BrepLoop& loop = b->m_L[li];
        const ON_Surface* srf = loop.m_fi >= 0 ? b->m_F[loop.m_fi].SurfaceOf() : nullptr;
        const int n = loop.m_ti.Count();
        for (int k = 0; k < n; ++k) {
            const ON_BrepTrim& ta = b->m_T[loop.m_ti[k]];
            const ON_BrepTrim& tz = b->m_T[loop.m_ti[(k + 1) % n]];
            ON_NurbsCurve* a = ON_NurbsCurve::Cast(b->m_C2[ta.m_c2i]);
            ON_NurbsCurve* z = ON_NurbsCurve::Cast(b->m_C2[tz.m_c2i]);
            if (!a || !z) continue;
            const ON_3dPoint pa = a->PointAtEnd(), pz = z->PointAtStart();
            const double gap2d = pa.DistanceTo(pz);
            if (gap2d > 1e-5) {
                if (!srf || ta.m_vi[1] < 0 || ta.m_vi[1] != tz.m_vi[0]) continue;
                double tol = std::max(b->m_V[ta.m_vi[1]].m_tolerance, 1e-6);
                for (const ON_BrepTrim* t : {&ta, &tz})
                    if (t->m_ei >= 0) tol = std::max(tol, b->m_E[t->m_ei].m_tolerance);
                const ON_3dPoint qa = srf->PointAt(pa.x, pa.y), qz = srf->PointAt(pz.x, pz.y);
                const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
                // A real gap (left for IsValid to report): apart on the surface, or a sizeable part of the face's domain.
                if (!(qa.DistanceTo(qz) <= tol)) continue;
                const double across = std::max(du.Length(), dv.Length());
                if (gap2d > 1e-3 * across) {
                    // 2026-12-26 (card HARD, 11_free_loft_rim): on a small face a gap inside the vertex's tolerance is
                    // more than a thousandth of the face's domain (a fillet's piece 0.6 x 0.6 at a crease: the ends
                    // 0.0016 apart in (u, v), 0.0013 on the surface, the vertex's tolerance 0.0023; OCCT's fillet was
                    // thrown away as "not valid"). It is small too when the straight way between the two ends in
                    // (u, v) stays within the tolerance on the surface (so not across a closed surface's seam, where
                    // the two ends are one point and a whole turn apart) and the surface has a normal along it (not a
                    // pole's side, many (u, v) for one point), up to a fiftieth of the domain.
                    if (gap2d > 0.02 * across) continue;
                    double way = 0;
                    bool regular = true;
                    ON_3dPoint before = qa;
                    for (int i = 1; i <= 4; ++i) {
                        const ON_3dPoint uv = pa + (i / 4.0) * (pz - pa);
                        ON_3dPoint q;
                        ON_3dVector su, sv;
                        if (!srf->Ev1Der(uv.x, uv.y, q, su, sv) || !(ON_CrossProduct(su, sv).Length() > 1e-6 * su.Length() * sv.Length())) regular = false;
                        way += before.DistanceTo(q);
                        before = q;
                    }
                    if (!regular || way > tol) continue;
                }
            }
            const bool aSeam = seams.count(loop.m_ti[k]) > 0, zSeam = seams.count(loop.m_ti[(k + 1) % n]) > 0;
            const ON_3dPoint m = aSeam && !zSeam ? pa : zSeam && !aSeam ? pz : 0.5 * (pa + pz);
            auto put = [&](ON_NurbsCurve* c, int i) {
                const double w = c->IsRational() ? c->Weight(i) : 1.0;
                c->SetCV(i, ON_4dPoint(m.x * w, m.y * w, 0, w));
            };
            put(a, a->CVCount() - 1);
            put(z, 0);
        }
    }
    b->SetTrimIsoFlags();
    b->SetTrimTypeFlags();
    b->SetTolerancesBoxesAndFlags(false, false, false, true, true, true, true, true);
    ON_wString msg;
    ON_TextLog log(msg);
    if (!b->IsValid(&log)) {
        why = "the brep made from OCCT's shape is not valid: " + std::string(ON_String(msg).Array()).substr(0, 300);
        return {};
    }
    return b;
}

}  // namespace

TopoDS_Shape toShape(const ON_Brep& b, std::string& why, std::vector<TopoDS_Edge>* edges, std::vector<TopoDS_Face>* faces)
{
    try {
        TopoDS_Shape s = toShapeImpl(b, why, edges, faces);
        if (!s.IsNull() && !shapeValid(s)) {
            why = "OCCT's checker finds the converted shape broken";
            return {};
        }
        return s;
    } catch (const Standard_Failure& e) {
        why = std::string("OCCT: ") + e.GetMessageString();
    }
    return {};
}

std::vector<std::unique_ptr<ON_Brep>> toBreps(const TopoDS_Shape& s0, std::string& why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    try {
        const TopoDS_Shape& s = s0;
        std::vector<TopoDS_Shape> parts;
        for (TopExp_Explorer ex(s, TopAbs_SOLID); ex.More(); ex.Next()) parts.push_back(ex.Current());
        if (parts.empty())
            for (TopExp_Explorer ex(s, TopAbs_SHELL); ex.More(); ex.Next()) parts.push_back(ex.Current());
        if (parts.empty()) parts.push_back(s);
        for (const auto& p : parts) {
            auto b = brepOfFaces(p, why);
            if (!b) return {};
            out.push_back(std::move(b));
        }
    } catch (const Standard_Failure& e) {
        why = std::string("OCCT: ") + e.GetMessageString();
        out.clear();
    }
    return out;
}

bool shapeValid(const TopoDS_Shape& s)
{
    if (s.IsNull()) return false;
    BRepCheck_Analyzer a(s);
    return a.IsValid();
}

bool shapeClosedSolid(const TopoDS_Shape& s)
{
    if (s.IsNull()) return false;
    bool any = false;
    for (TopExp_Explorer ex(s, TopAbs_SOLID); ex.More(); ex.Next()) any = true;
    if (!any) return false;
    for (TopExp_Explorer ex(s, TopAbs_SHELL); ex.More(); ex.Next())
        if (!BRep_Tool::IsClosed(ex.Current())) return false;
    return true;
}

double shapeVolume(const TopoDS_Shape& s)
{
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g, 1e-9);
    return g.Mass();
}

int shapeFaceCount(const TopoDS_Shape& s)
{
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    return m.Extent();
}

int shapeEdgeCount(const TopoDS_Shape& s)
{
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_EDGE, m);
    int n = 0;
    for (int i = 1; i <= m.Extent(); ++i)
        if (!BRep_Tool::Degenerated(TopoDS::Edge(m(i)))) ++n;
    return n;
}

// Card STEP-IGES: the curve conversions, for curves that stand alone (not edges of a polysurface).
Handle(Geom_BSplineCurve) toBSplineCurve(const ON_NurbsCurve& c) { return curve3d(c); }
ON_NurbsCurve toNurbsCurve(const Handle(Geom_Curve)& c, double first, double last) { return nurbs3d(c, first, last); }

}  // namespace dn::occt
