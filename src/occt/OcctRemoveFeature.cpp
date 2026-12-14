// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OcctRemoveFeature.h"

#include <algorithm>
#include <cmath>
#include <deque>

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Defeaturing.hxx>
#include <BRepGProp.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomConvert_SurfToAnaSurf.hxx>
#include <GeomLib_IsPlanarSurface.hxx>
#include <Geom2d_Curve.hxx>
#include <GProp_GProps.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Message_Report.hxx>
#include <ShapeFix_Edge.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_AlertWithShape.hxx>

#include "occt/OcctConvert.h"

// The reasons below are shown through dn::tr by the command (marked for tools/i18n/update_ts.py).
#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::occt {

namespace {

// B-spline faces that are really planes, cylinders, cones, spheres or tori given their analytic surface (OCCT extends
// those exactly; DNURBS's circles are NURBS with double knots, C0 inside, which OCCT's algorithms often refuse), their
// edges' curves on them made anew and the shape repaired. `faces` follow the repair. Changed count. (As MoveFace's
// OcctMoveFace.cpp does; kept here so the two cards stay apart.)
int makeAnalytic(TopoDS_Shape& s, double tol, std::vector<TopoDS_Face>& faces)
{
    BRep_Builder bb;
    int changed = 0;
    for (TopExp_Explorer fx(s, TopAbs_FACE); fx.More(); fx.Next()) {
        const TopoDS_Face f = TopoDS::Face(fx.Current());
        TopLoc_Location loc;
        Handle(Geom_Surface) S = BRep_Tool::Surface(f, loc);
        if (Handle(Geom_BSplineSurface)::DownCast(S).IsNull()) continue;
        GeomConvert_SurfToAnaSurf conv(S);
        Handle(Geom_Surface) A = conv.ConvertToAnalytical(tol);
        if (A.IsNull()) continue;
        for (TopExp_Explorer ex(f, TopAbs_EDGE); ex.More(); ex.Next()) {
            const TopoDS_Edge e = TopoDS::Edge(ex.Current());
            if (BRep_Tool::IsClosed(e, f)) bb.UpdateEdge(e, Handle(Geom2d_Curve)(), Handle(Geom2d_Curve)(), f, tol);
            else bb.UpdateEdge(e, Handle(Geom2d_Curve)(), f, tol);
        }
        bb.UpdateFace(f, A, loc, tol);
        ShapeFix_Edge sfe;
        for (TopExp_Explorer ex(f, TopAbs_EDGE); ex.More(); ex.Next()) sfe.FixAddPCurve(TopoDS::Edge(ex.Current()), f, false, tol);
        ++changed;
    }
    if (changed) {
        ShapeFix_Shape fix(s);
        fix.Perform();
        s = fix.Shape();
        for (auto& f : faces) {
            const TopoDS_Shape v = fix.Context()->Apply(f);
            TopExp_Explorer fx(v, TopAbs_FACE);
            f = fx.More() ? TopoDS::Face(fx.Current()) : TopoDS_Face();
        }
    }
    return changed;
}

bool planar(const TopoDS_Face& f)
{
    BRepAdaptor_Surface a(f, false);
    if (a.GetType() == GeomAbs_Plane) return true;
    TopLoc_Location loc;
    const Handle(Geom_Surface) S = BRep_Tool::Surface(f, loc);
    return !S.IsNull() && GeomLib_IsPlanarSurface(S, 1e-7).IsPlanar();
}

// The tightest radius the face bends with, from its curvature at a few points inside its parameter box (a fillet: its
// radius; a corner ball: its radius; a big cylinder: its radius). Infinite when it does not bend.
double tightestRadius(const TopoDS_Face& f)
{
    BRepAdaptor_Surface a(f, true);
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    double k = 0;
    for (double su : {0.25, 0.5, 0.75})
        for (double sv : {0.25, 0.5, 0.75}) {
            BRepLProp_SLProps p(a, u0 + su * (u1 - u0), v0 + sv * (v1 - v0), 2, 1e-9);
            if (!p.IsCurvatureDefined()) continue;
            k = std::max({k, std::abs(p.MaxCurvature()), std::abs(p.MinCurvature())});
        }
    return k > 1e-12 ? 1 / k : HUGE_VAL;
}

int indexOf(const std::vector<TopoDS_Face>& F, const TopoDS_Shape& s)
{
    for (size_t i = 0; i < F.size(); ++i)
        if (!F[i].IsNull() && F[i].IsSame(s)) return int(i);
    return -1;
}

}  // namespace

std::vector<int> tangentFilletChain(const ON_Brep& b, int face, double tol)
{
    std::vector<int> out{face};
    if (face < 0 || face >= b.m_F.Count()) return {};
    try {
        std::string why;
        std::vector<TopoDS_Face> F;
        TopoDS_Shape s = toShape(b, why, nullptr, &F);
        if (s.IsNull() || F.size() != size_t(b.m_F.Count())) return out;
        const TopoDS_Face& start = F[size_t(face)];
        if (planar(start)) return out;
        const double r0 = tightestRadius(start);
        if (!std::isfinite(r0)) return out;
        const double limit = 1.5 * r0 + tol;
        // Tangent edges marked G1 (within half a degree).
        BRepLib::EncodeRegularity(s, 0.5 * M_PI / 180);
        TopTools_IndexedDataMapOfShapeListOfShape edgeFaces;
        TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
        std::vector<char> seen(F.size(), 0), fillet(F.size(), -1);
        seen[size_t(face)] = 1;
        std::deque<int> todo{face};
        while (!todo.empty()) {
            const int fi = todo.front();
            todo.pop_front();
            for (TopExp_Explorer ex(F[size_t(fi)], TopAbs_EDGE); ex.More(); ex.Next()) {
                const TopoDS_Edge e = TopoDS::Edge(ex.Current());
                if (BRep_Tool::Degenerated(e) || !edgeFaces.Contains(e)) continue;
                for (const TopoDS_Shape& other : edgeFaces.FindFromKey(e)) {
                    const int oi = indexOf(F, other);
                    if (oi < 0 || seen[size_t(oi)]) continue;
                    if (BRep_Tool::Continuity(e, F[size_t(fi)], TopoDS::Face(other)) < GeomAbs_G1) continue;
                    if (fillet[size_t(oi)] < 0) {
                        const TopoDS_Face& of = F[size_t(oi)];
                        fillet[size_t(oi)] = !planar(of) && tightestRadius(of) <= limit;
                    }
                    if (!fillet[size_t(oi)]) continue;
                    seen[size_t(oi)] = 1;
                    out.push_back(oi);
                    todo.push_back(oi);
                }
            }
        }
    } catch (...) {
        return {face};
    }
    std::sort(out.begin(), out.end());
    return out;
}

RemoveFeatureResult removeFaces(const ON_Brep& b, const std::vector<int>& faces, double tol)
{
    RemoveFeatureResult r;
    try {
        std::vector<TopoDS_Face> F0;
        const TopoDS_Shape s0 = toShape(b, r.why, nullptr, &F0);
        if (s0.IsNull() || F0.size() != size_t(b.m_F.Count())) {
            if (r.why.empty()) r.why = QT_TRANSLATE_NOOP("DNURBS", "The solid could not be handed to OCCT.");
            return r;
        }
        const double before = shapeVolume(s0);
        std::vector<int> lastFailed;
        std::string lastWhy;
        TopoDS_Shape out;
        // First as it is; then with the faces that are really planes, cylinders ... made so (OCCT extends those exactly).
        for (int round = 0; round < 2 && out.IsNull(); ++round) {
            TopoDS_Shape work = s0;
            std::vector<TopoDS_Face> F = F0;
            if (round == 1) {
                std::string w;
                F.clear();
                work = toShape(b, w, nullptr, &F);
                if (work.IsNull() || !makeAnalytic(work, tol, F)) break;
            }
            BRepAlgoAPI_Defeaturing df;
            df.SetShape(work);
            df.SetRunParallel(false);
            df.SetToFillHistory(true);
            df.SetFuzzyValue(std::max(tol * 0.1, 1e-7));
            bool lost = false;
            for (int fi : faces) {
                if (F[size_t(fi)].IsNull()) lost = true;
                else df.AddFaceToRemove(F[size_t(fi)]);
            }
            if (lost) continue;
            try {
                df.Build();
            } catch (const Standard_Failure&) {
                lastWhy = QT_TRANSLATE_NOOP("DNURBS", "OCCT could not remove the faces.");
                continue;
            }
            // Faces OCCT says it could not take away (it then leaves their feature in place and goes on).
            std::vector<int> failed;
            const Handle(Message_Report) rep = df.GetReport();
            if (!rep.IsNull())
                for (Message_Gravity g : {Message_Warning, Message_Fail})
                    for (const Handle(Message_Alert)& al : rep->GetAlerts(g)) {
                        const Handle(TopoDS_AlertWithShape) ws = Handle(TopoDS_AlertWithShape)::DownCast(al);
                        if (ws.IsNull()) continue;
                        for (TopExp_Explorer fx(ws->GetShape(), TopAbs_FACE); fx.More(); fx.Next()) {
                            const int k = indexOf(F, fx.Current());
                            if (k >= 0 && std::find(faces.begin(), faces.end(), k) != faces.end() &&
                                std::find(failed.begin(), failed.end(), k) == failed.end())
                                failed.push_back(k);
                        }
                    }
            if (!df.IsDone()) {
                lastFailed = failed;
                lastWhy = QT_TRANSLATE_NOOP("DNURBS", "OCCT could not close the solid without these faces.");
                continue;
            }
            // And any picked face still there.
            for (int fi : faces)
                if (!df.IsDeleted(F[size_t(fi)]) && std::find(failed.begin(), failed.end(), fi) == failed.end()) failed.push_back(fi);
            if (!failed.empty()) {
                lastFailed = failed;
                lastWhy = QT_TRANSLATE_NOOP("DNURBS", "The faces round them could not be extended to close the solid without them.");
                continue;
            }
            TopoDS_Shape got = df.Shape();
            // Faces that now lie on one surface (a plate's top, its hole gone) made one again.
            try {
                ShapeUpgrade_UnifySameDomain u(got, true, true, false);
                u.Build();
                if (!u.Shape().IsNull() && shapeValid(u.Shape())) got = u.Shape();
            } catch (const Standard_Failure&) {
            }
            if (!shapeValid(got) || !shapeClosedSolid(got) || !(shapeVolume(got) > 0)) {
                lastWhy = QT_TRANSLATE_NOOP("DNURBS", "The solid closed without these faces was not valid.");
                continue;
            }
            out = got;
        }
        if (out.IsNull()) {
            std::sort(lastFailed.begin(), lastFailed.end());
            r.failed = lastFailed;
            r.why = lastWhy.empty() ? QT_TRANSLATE_NOOP("DNURBS", "The faces could not be removed.") : lastWhy;
            return r;
        }
        // 修正 2026-11-19: a face that is no feature (an end of a box, say) can come back "removed" as the same solid
        // again, the face made anew from its neighbours: nothing changed, so it is not done. "Nothing" is less than the
        // tolerance times the faces' area (a removed feature, even a small hole, changes it by far more; the same solid
        // again differs only by the volume's rounding, about 1e-5 on a 10 mm box).
        double area = 0;
        for (int fi : faces) {
            GProp_GProps props;
            BRepGProp::SurfaceProperties(F0[size_t(fi)], props);
            area += props.Mass();
        }
        if (std::abs(shapeVolume(out) - before) <= std::max(tol, 1e-6) * area) {
            r.failed = faces;
            std::sort(r.failed.begin(), r.failed.end());
            r.why = QT_TRANSLATE_NOOP("DNURBS", "Without these faces the solid closes up as it was: they are not a feature to remove.");
            return r;
        }
        std::string why;
        auto breps = toBreps(out, why);
        if (breps.size() != 1 || !breps[0]->IsValid() || !breps[0]->IsSolid()) {
            r.why = why.empty() ? QT_TRANSLATE_NOOP("DNURBS", "The closed solid could not be brought back from OCCT.") : why;
            return r;
        }
        r.brep = std::move(breps[0]);
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.why = std::string("OCCT could not remove the faces: ") + e.GetMessageString();
    } catch (...) {
        r.brep.reset();
        r.why = QT_TRANSLATE_NOOP("DNURBS", "OCCT could not remove the faces.");
    }
    return r;
}

void installFeatureRemoval() { setFeatureRemoval({&removeFaces, &tangentFilletChain}); }

}  // namespace dn::occt
