// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OcctFaceOps.h"

#include <cmath>

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp_Face.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopoDS_Vertex.hxx>
#include <GeomConvert_CurveToAnaCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListIteratorOfListOfShape.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomConvert_SurfToAnaSurf.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <ShapeFix_Edge.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Solid.hxx>
#include <ShapeUpgrade_ShapeDivideContinuity.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Pln.hxx>

#include "core/Tr.h"
#include "occt/OcctConvert.h"

namespace dn::occt {

namespace {

gp_Pnt pnt(const ON_3dPoint& p) { return gp_Pnt(p.x, p.y, p.z); }
gp_Dir dir(const ON_3dVector& v) { return gp_Dir(v.x, v.y, v.z); }

// B-spline faces that are really planes, cylinders, cones, spheres or tori given that surface, and B-spline edges that
// are really lines or circles given that curve (OCCT drafts only analytic faces, and offsets a face among B-spline edges
// badly: a rounded slab's top would not move), the curves on the faces made anew and the shape repaired. `faces` follow
// the repair, each to the faces it became. Like OcctMoveFace's (which converts faces only), kept apart so the two cards'
// files do not change together. Whether anything changed.
bool makeAnalytic(TopoDS_Shape& s, double tol, std::vector<std::vector<TopoDS_Face>>& faces)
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
    TopTools_IndexedDataMapOfShapeListOfShape edgeFaces;
    TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
    for (int i = 1; i <= edgeFaces.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(edgeFaces.FindKey(i));
        TopLoc_Location loc;
        double f0 = 0, l0 = 0;
        Handle(Geom_Curve) C = BRep_Tool::Curve(e, loc, f0, l0);
        if (C.IsNull() || Handle(Geom_BSplineCurve)::DownCast(C).IsNull()) continue;
        GeomConvert_CurveToAnaCurve cc(C);
        Handle(Geom_Curve) A;
        double nf = 0, nl = 0;
        if (!cc.ConvertToAnalytical(tol, A, f0, l0, nf, nl) || A.IsNull()) continue;
        const TopTools_ListOfShape& around = edgeFaces.FindFromIndex(i);
        for (TopTools_ListIteratorOfListOfShape it(around); it.More(); it.Next()) {
            const TopoDS_Face f = TopoDS::Face(it.Value());
            if (BRep_Tool::IsClosed(e, f)) bb.UpdateEdge(e, Handle(Geom2d_Curve)(), Handle(Geom2d_Curve)(), f, tol);
            else bb.UpdateEdge(e, Handle(Geom2d_Curve)(), f, tol);
        }
        bb.UpdateEdge(e, A, loc, tol);
        bb.Range(e, nf, nl);
        ShapeFix_Edge sfe;
        for (TopTools_ListIteratorOfListOfShape it(around); it.More(); it.Next()) sfe.FixAddPCurve(e, TopoDS::Face(it.Value()), false, tol);
        ++changed;
    }
    if (!changed) return false;
    ShapeFix_Shape fix(s);
    fix.Perform();
    s = fix.Shape();
    for (auto& p : faces) {
        if (p.empty()) continue;
        const TopoDS_Shape v = fix.Context()->Apply(p[0]);
        p.clear();
        for (TopExp_Explorer fx(v, TopAbs_FACE); fx.More(); fx.Next()) p.push_back(TopoDS::Face(fx.Current()));
        if (p.empty()) return false;
    }
    return true;
}

// Whether each moved face is where it should be and faces the way it did: its middle moved `distance` along its outward
// normal lies on the result, which faces out the same way there. Catches OCCT turning a face inside out (a cylinder
// offset in further than its radius comes back as a thin cylinder on the other side of the axis).
bool facesWhereExpected(const ON_Brep& b, const std::vector<int>& faces, const std::vector<double>& distances,
                        const TopoDS_Shape& got, double tol)
{
    for (size_t i = 0; i < faces.size(); ++i) {
        const FacePoint fp = faceMiddleNormal(b, faces[i]);
        const ON_3dPoint q = fp.point + distances[i] * fp.normal;
        const TopoDS_Vertex vq = BRepBuilderAPI_MakeVertex(pnt(q)).Vertex();
        const double near = std::max(100 * tol, 1e-3 * std::abs(distances[i]));
        // The faces of the result through that point (on an edge or a seam: more than one, or one twice), each one's
        // normal there with its orientation: one at least must face the way the face did.
        bool onIt = false, facing = false;
        for (TopExp_Explorer fx(got, TopAbs_FACE); fx.More() && !facing; fx.Next()) {
            const TopoDS_Face f = TopoDS::Face(fx.Current());
            BRepExtrema_DistShapeShape ext(vq, f);
            if (!ext.IsDone() || ext.NbSolution() < 1 || ext.Value() > near) continue;
            onIt = true;
            ShapeAnalysis_Surface sas(BRep_Tool::Surface(f));
            const gp_Pnt2d uv = sas.ValueOfUV(pnt(q), near);
            BRepGProp_Face gf(f);
            gp_Pnt at;
            gp_Vec n;
            gf.Normal(uv.X(), uv.Y(), at, n);
            if (n.Magnitude() > 1e-12 && n.Dot(gp_Vec(fp.normal.x, fp.normal.y, fp.normal.z)) > 0) facing = true;
        }
        if (!onIt || !facing) return false;
    }
    return true;
}

// One valid closed brep from the shape, or the reason.
MoveFacesResult backToBrep(const TopoDS_Shape& out, const std::string& failed)
{
    MoveFacesResult r;
    std::string why;
    auto breps = toBreps(out, why);
    if (breps.size() != 1 || !breps[0]->IsValid() || !breps[0]->IsSolid()) {
        r.why = why.empty() ? failed : why;
        return r;
    }
    r.brep = std::move(breps[0]);
    return r;
}

// The shape as one solid: a solid as it is; a closed shell made a solid (turned the right way out).
TopoDS_Shape asSolid(const TopoDS_Shape& s)
{
    if (s.IsNull()) return s;
    if (s.ShapeType() == TopAbs_SOLID) return s;
    TopExp_Explorer sx(s, TopAbs_SOLID);
    if (sx.More()) {
        const TopoDS_Shape first = sx.Current();
        sx.Next();
        if (!sx.More()) return first;
        return {};
    }
    TopExp_Explorer hx(s, TopAbs_SHELL);
    if (!hx.More()) return {};
    BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(hx.Current()));
    if (!ms.IsDone()) return {};
    ShapeFix_Solid fix(ms.Solid());
    fix.Perform();
    return fix.Shape();
}

}  // namespace

MoveFacesResult offsetFacesOcct(const ON_Brep& b, const std::vector<int>& faces, const std::vector<double>& distances, double tol)
{
    MoveFacesResult r;
    if (faces.empty() || faces.size() != distances.size()) {
        r.why = dn::tr("No faces to offset.");
        return r;
    }
    if (!b.IsSolid()) {
        r.why = dn::tr("OffsetFace works on closed solids.");
        return r;
    }
    bool allOut = true, allIn = true;
    for (size_t i = 0; i < faces.size(); ++i) {
        if (faces[i] < 0 || faces[i] >= b.m_F.Count()) {
            r.why = dn::tr("A face picked is not on the solid.");
            return r;
        }
        if (std::abs(distances[i]) <= tol) {
            r.why = dn::tr("The distance is too small.");
            return r;
        }
        allOut = allOut && distances[i] > 0, allIn = allIn && distances[i] < 0;
    }
    try {
        std::vector<TopoDS_Face> F;
        const TopoDS_Shape s = toShape(b, r.why, nullptr, &F);
        if (s.IsNull() || F.size() != size_t(b.m_F.Count())) {
            if (r.why.empty()) r.why = dn::tr("The solid could not be handed to OCCT.");
            return r;
        }
        const double before = shapeVolume(s);
        // With faces and edges made analytic (much the quickest when it applies: 8 ms against 75 for a rounded slab's top);
        // as it is; split where only C0 inside. Neighbours meet the moved faces by intersection (an arc join would round
        // every edge round them).
        for (int round : {1, 0, 2}) {
            TopoDS_Shape work = s;
            std::vector<std::vector<TopoDS_Face>> pieces(F.size());
            for (size_t k = 0; k < F.size(); ++k) pieces[k] = {F[k]};
            if (round == 1) {
                std::string w;
                std::vector<TopoDS_Face> G;
                work = toShape(b, w, nullptr, &G);
                if (work.IsNull() || G.size() != F.size()) continue;
                for (size_t k = 0; k < G.size(); ++k) pieces[k] = {G[k]};
                if (!makeAnalytic(work, std::max(tol, 1e-6), pieces)) continue;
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
                    for (TopExp_Explorer fx(ctx->Apply(F[k]), TopAbs_FACE); fx.More(); fx.Next())
                        pieces[k].push_back(TopoDS::Face(fx.Current()));
                }
            }
            for (int attempt = 0; attempt < 2; ++attempt) {
                BRepOffset_MakeOffset mo;
                mo.Initialize(work, 0.0, std::max(tol, 1e-7), BRepOffset_Skin, attempt == 0, Standard_False, GeomAbs_Intersection,
                              Standard_False);
                for (size_t i = 0; i < faces.size(); ++i)
                    for (const TopoDS_Face& piece : pieces[size_t(faces[i])]) mo.SetOffsetOnFace(piece, distances[i]);
                try {
                    mo.MakeOffsetShape();
                } catch (const Standard_Failure&) {
                    continue;
                }
                if (!mo.IsDone()) continue;
                const TopoDS_Shape got = asSolid(mo.Shape());
                if (got.IsNull() || !shapeValid(got) || !shapeClosedSolid(got)) continue;
                const double after = shapeVolume(got);
                if (!(after > 0) || (allOut && after <= before) || (allIn && after >= before)) continue;
                if (!facesWhereExpected(b, faces, distances, got, tol)) continue;
                MoveFacesResult back = backToBrep(got, dn::tr("The offset solid could not be brought back."));
                if (!back.brep) continue;
                return back;
            }
        }
        r.why = dn::tr("The faces could not be offset that far (a face would vanish or turn inside out, or the faces next to "
                       "them could not be extended to meet them).");
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.why = dn::tr("OCCT could not offset the faces: %1", e.GetMessageString());
    } catch (...) {
        r.brep.reset();
        r.why = dn::tr("OCCT could not offset the faces.");
    }
    return r;
}

MoveFacesResult draftFacesOcct(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& pull, const ON_Plane& neutral,
                               double angle, double tol)
{
    MoveFacesResult r;
    if (faces.empty()) {
        r.why = dn::tr("No faces to draft.");
        return r;
    }
    if (!b.IsSolid()) {
        r.why = dn::tr("DraftFace works on closed solids.");
        return r;
    }
    if (std::abs(angle) < 1e-9) {
        r.why = dn::tr("The angle is 0.");
        return r;
    }
    if (std::abs(angle) >= ON_PI / 2 - 1e-6) {
        r.why = dn::tr("The angle must be less than 90 degrees.");
        return r;
    }
    ON_3dVector up = pull;
    if (!up.Unitize()) {
        r.why = dn::tr("No pull direction.");
        return r;
    }
    try {
        std::vector<TopoDS_Face> F;
        TopoDS_Shape s = toShape(b, r.why, nullptr, &F);
        if (s.IsNull() || F.size() != size_t(b.m_F.Count())) {
            if (r.why.empty()) r.why = dn::tr("The solid could not be handed to OCCT.");
            return r;
        }
        std::vector<std::vector<TopoDS_Face>> picked;
        for (int fi : faces) {
            if (fi < 0 || fi >= b.m_F.Count()) {
                r.why = dn::tr("A face picked is not on the solid.");
                return r;
            }
            picked.push_back({F[size_t(fi)]});
        }
        const gp_Pln pln(pnt(neutral.origin), dir(neutral.zaxis));
        const double before = shapeVolume(s);
        TopoDS_Shape out;
        std::string failed;
        // As it is, then with B-spline faces made planes, cylinders and cones where they are.
        for (int round = 0; round < 2 && out.IsNull(); ++round) {
            if (round == 1 && !makeAnalytic(s, std::max(tol, 1e-6), picked)) break;
            BRepOffsetAPI_DraftAngle da(s);
            bool ok = true;
            for (size_t k = 0; k < picked.size() && ok; ++k)
                for (const TopoDS_Face& piece : picked[k]) {
                    // OCCT: a positive angle takes matter away on the pull side of the neutral plane.
                    da.Add(piece, dir(up), angle, pln, Standard_True);
                    if (!da.AddDone()) {
                        ok = false;
                        failed = std::to_string(faces[k] + 1);
                        break;
                    }
                }
            if (!ok) continue;
            try {
                da.Build();
            } catch (const Standard_Failure&) {
                continue;
            }
            if (!da.IsDone()) continue;
            TopoDS_Shape got = asSolid(da.Shape());
            if (got.IsNull() || !shapeValid(got) || !shapeClosedSolid(got)) continue;
            if (!(shapeVolume(got) > 0) || !(before > 0)) continue;
            out = got;
        }
        if (out.IsNull()) {
            r.why = failed.empty() ? dn::tr("The faces could not be drafted with this angle (a face would vanish, or the faces "
                                            "next to them could not be cut to meet them).")
                                   : dn::tr("OCCT could not draft face %1 (only flat, cylindrical and conical faces can be "
                                            "drafted, and the neutral plane must cross them or their extension).",
                                            failed);
            return r;
        }
        return backToBrep(out, dn::tr("The drafted solid could not be brought back."));
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.why = dn::tr("OCCT could not draft the faces: %1", e.GetMessageString());
    } catch (...) {
        r.brep.reset();
        r.why = dn::tr("OCCT could not draft the faces.");
    }
    return r;
}

MoveFacesResult thickenOcct(const ON_Brep& b, double thickness, int side, double tol)
{
    MoveFacesResult r;
    if (b.IsSolid()) {
        r.why = dn::tr("It is already a closed solid (Shell hollows a solid).");
        return r;
    }
    if (!(thickness > tol)) {
        r.why = dn::tr("The thickness must be more than the tolerance.");
        return r;
    }
    try {
        TopoDS_Shape s = toShape(b, r.why);
        if (s.IsNull()) {
            if (r.why.empty()) r.why = dn::tr("The surface could not be handed to OCCT.");
            return r;
        }
        const double t = std::max(tol, 1e-7);
        std::string lastWhy;
        // Joins by intersection first (sharp edges stay sharp), then by arcs; each with faces and edges made analytic, as
        // it is, and split where it is only C0 inside (OCCT cannot offset such B-splines).
        for (int k = 0; k < 6; ++k) {
            const int attempt = k / 3, round = k % 3 == 0 ? 1 : k % 3 == 1 ? 0 : 2;
            TopoDS_Shape work = s;
            if (round == 1) {
                std::string w;
                work = toShape(b, w);
                std::vector<std::vector<TopoDS_Face>> none;
                if (work.IsNull() || !makeAnalytic(work, std::max(tol, 1e-6), none)) continue;
            }
            if (round == 2) {
                ShapeUpgrade_ShapeDivideContinuity div(s);
                div.SetBoundaryCriterion(GeomAbs_C1);
                div.SetPCurveCriterion(GeomAbs_C1);
                div.SetSurfaceCriterion(GeomAbs_C1);
                if (!div.Perform()) continue;
                work = div.Result();
            }
            {
                const GeomAbs_JoinType join = attempt == 0 ? GeomAbs_Intersection : GeomAbs_Arc;
                try {
                    TopoDS_Shape base = work;
                    double d = side < 0 ? -thickness : thickness;
                    if (side == 0) {
                        // Both sides: the surface first moved half the thickness back, then thickened the whole of it.
                        BRepOffsetAPI_MakeOffsetShape back;
                        back.PerformByJoin(work, -thickness / 2, t, BRepOffset_Skin, Standard_False, Standard_False, join);
                        if (!back.IsDone()) continue;
                        base = back.Shape();
                    }
                    BRepOffset_MakeOffset mo;
                    mo.Initialize(base, d, t, BRepOffset_Skin, Standard_False, Standard_False, join, Standard_True);
                    mo.MakeOffsetShape();
                    if (!mo.IsDone()) continue;
                    TopoDS_Shape got = asSolid(mo.Shape());
                    if (got.IsNull() || !shapeValid(got) || !shapeClosedSolid(got)) continue;
                    if (!(shapeVolume(got) > 0)) continue;
                    MoveFacesResult back = backToBrep(got, dn::tr("The thickened solid could not be brought back."));
                    if (!back.brep) {
                        lastWhy = back.why;
                        continue;
                    }
                    return back;
                } catch (const Standard_Failure& e) {
                    lastWhy = e.GetMessageString();
                }
            }
        }
        r.why = dn::tr("The surface could not be thickened this much (the offset side would fold over itself where the "
                       "surface bends more tightly than the thickness).");
        if (!lastWhy.empty()) r.why += " (" + lastWhy + ")";  // i18n: as is (OCCT's own words)
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.why = dn::tr("OCCT could not thicken it: %1", e.GetMessageString());
    } catch (...) {
        r.brep.reset();
        r.why = dn::tr("OCCT could not thicken it.");
    }
    return r;
}

void installFaceOps() { setFaceOps(&offsetFacesOcct, &draftFacesOcct, &thickenOcct); }

}  // namespace dn::occt
