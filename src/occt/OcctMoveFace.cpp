// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OcctMoveFace.h"

#include <BRepOffset_MakeOffset.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomConvert_SurfToAnaSurf.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <ShapeFix_Edge.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeUpgrade_ShapeDivideContinuity.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <Standard_Failure.hxx>

#include "occt/OcctConvert.h"


namespace dn::occt {


namespace {

// B-spline faces that are really planes, cylinders, cones, spheres or tori given their analytic surface (OCCT extends
// those when offsetting, not B-splines), their edges' curves on them made anew and the shape repaired. Changed count.
int makeAnalytic(TopoDS_Shape& s, double tol, std::vector<std::vector<TopoDS_Face>>& pieces)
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
        // Each face where the repair put it (the same face, a new one, or pieces).
        for (auto& p : pieces) {
            if (p.empty()) continue;
            const TopoDS_Shape v = fix.Context()->Apply(p[0]);
            p.clear();
            for (TopExp_Explorer fx(v, TopAbs_FACE); fx.More(); fx.Next()) p.push_back(TopoDS::Face(fx.Current()));
        }
    }
    return changed;
}

}  // namespace

MoveFacesResult offsetFaces(const ON_Brep& b, const std::vector<int>& faces, const std::vector<double>& distances, double tol)
{
    MoveFacesResult r;
    if (faces.size() != distances.size() || faces.empty()) {
        r.why = "No faces to move.";
        return r;
    }
    try {
        std::vector<TopoDS_Face> F;
        const TopoDS_Shape s = toShape(b, r.why, nullptr, &F);
        if (s.IsNull() || F.size() != size_t(b.m_F.Count())) {
            if (r.why.empty()) r.why = "The solid could not be handed to OCCT.";
            return r;
        }
        // Offset 0 for every face but the chosen ones; neighbours meet the moved faces by intersection. OCCT refuses faces
        // that are only C0 inside (DNURBS's circles and arcs are NURBS with double knots): then every face is first split
        // where it is C0 (ShapeUpgrade), and every piece of a chosen face gets its offset. Each way of joining is tried.
        TopoDS_Shape out;
        TopoDS_Shape work = s;
        std::vector<std::vector<TopoDS_Face>> pieces(F.size());
        for (size_t k = 0; k < F.size(); ++k) pieces[k] = {F[k]};
        const double before = shapeVolume(s);
        bool allOut = true, allIn = true;
        for (double d : distances) allOut = allOut && d > 0, allIn = allIn && d < 0;
        for (int round = 0; round < 3 && out.IsNull(); ++round) {
            if (round == 1) {
                // The faces made analytic (found again by being the same faces; repaired ones by none: skipped).
                std::string w;
                std::vector<TopoDS_Face> G;
                work = toShape(b, w, nullptr, &G);
                for (size_t k = 0; k < G.size(); ++k) pieces[k] = {G[k]};
                const int made = work.IsNull() ? 0 : makeAnalytic(work, tol, pieces);
                if (!made) continue;
                bool found = G.size() == pieces.size();
                for (int fi : faces) found = found && fi >= 0 && size_t(fi) < pieces.size() && !pieces[size_t(fi)].empty();
                if (!found) continue;
            }
            if (round == 2) {
                ShapeUpgrade_ShapeDivideContinuity div(s);
                div.SetBoundaryCriterion(GeomAbs_C1);
                div.SetPCurveCriterion(GeomAbs_C1);
                div.SetSurfaceCriterion(GeomAbs_C1);
                if (!div.Perform()) break;
                work = div.Result();
                const Handle(ShapeBuild_ReShape) ctx = div.GetContext();
                for (size_t k = 0; k < F.size(); ++k) {
                    pieces[k].clear();
                    const TopoDS_Shape v = ctx->Apply(F[k]);
                    for (TopExp_Explorer fx(v, TopAbs_FACE); fx.More(); fx.Next()) pieces[k].push_back(TopoDS::Face(fx.Current()));
                }
            }
            for (int attempt = 0; attempt < 2 && out.IsNull(); ++attempt) {
                BRepOffset_MakeOffset mo;
                const bool inter = attempt == 0;
                const GeomAbs_JoinType join = GeomAbs_Intersection;
                mo.Initialize(work, 0.0, std::max(tol, 1e-7), BRepOffset_Skin, inter, Standard_False, join, Standard_False);
                bool any = false;
                for (size_t i = 0; i < faces.size(); ++i) {
                    if (faces[i] < 0 || faces[i] >= b.m_F.Count()) continue;
                    if (std::abs(distances[i]) <= tol) continue;
                    for (const TopoDS_Face& piece : pieces[size_t(faces[i])]) mo.SetOffsetOnFace(piece, distances[i]);
                    any = true;
                }
                if (!any) {
                    r.why = "The move is too small.";
                    return r;
                }
                try {
                    mo.MakeOffsetShape();
                } catch (const Standard_Failure&) {
                    continue;
                }
                if (!mo.IsDone()) continue;
                const TopoDS_Shape got = mo.Shape();
                if (!shapeValid(got) || !shapeClosedSolid(got)) continue;
                // A result that is inside out, or grew when every face moved in (shrank when every face moved out), is
                // OCCT going wrong, not the move.
                const double after = shapeVolume(got);
                if (!(after > 0) || (allOut && after <= before) || (allIn && after >= before)) continue;
                out = got;
            }
        }
        if (out.IsNull()) {
            r.why = "The faces could not be moved that far (a face would vanish or turn inside out).";
            return r;
        }
        std::string why;
        auto breps = toBreps(out, why);
        if (breps.size() != 1 || !breps[0]->IsValid() || !breps[0]->IsSolid()) {
            r.why = why.empty() ? "The moved solid could not be brought back." : why;
            return r;
        }
        r.brep = std::move(breps[0]);
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.why = std::string("OCCT could not move the faces: ") + e.GetMessageString();
    } catch (...) {
        r.brep.reset();
        r.why = "OCCT could not move the faces.";
    }
    return r;
}

void installFaceOffsetting() { setFaceOffsetting(&offsetFaces); }

}  // namespace dn::occt
