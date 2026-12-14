// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Edge and trim repair: ZoomNaked, RemoveAllNakedMicroEdges, RefitTrim, ReplaceEdge, ShowEdgesOff, EdgeTools
// (docs/commands/edge_trim_repair.md, section 5).
#include <cmath>
#include <memory>

#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/EdgeRepair.h"
#include "core/commands/ShowEdgesCommand.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// The box without its top: 4 naked edges round the opening.
ON_Brep openBox()
{
    ON_Brep b(*box());
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_BoundingBox bb = b.m_F[f].BoundingBox();
        if (bb.m_min.z > 9.99) {
            b.DeleteFace(b.m_F[f], true);
            break;
        }
    }
    b.Compact();
    return b;
}
std::unique_ptr<ON_Brep> square(double x0, double y0, double sx, double sy)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + sx), true);
    ps->SetExtents(1, ON_Interval(y0, y0 + sy), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}
// A flat face through the corners in order, one edge for each side.
std::unique_ptr<ON_Brep> polygon(const std::vector<ON_3dPoint>& pts)
{
    ON_SimpleArray<ON_Curve*> sides;
    for (size_t i = 0; i < pts.size(); ++i) sides.Append(new ON_LineCurve(pts[i], pts[(i + 1) % pts.size()]));
    return std::unique_ptr<ON_Brep>(ON_BrepTrimmedPlane(ON_xy_plane, sides, false));
}
ON_3dPoint mid(const ON_BrepEdge& e) { return e.PointAt(e.Domain().Mid()); }
int edgeAt(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double d = 1e300;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (mid(b.m_E[i]).DistanceTo(p) < d) d = mid(b.m_E[i]).DistanceTo(p), best = i;
    return best;
}
int nakedCount(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_E.Count(); ++i) n += b.m_E[i].m_ti.Count() == 1;
    return n;
}
double shortestNaked(const ON_Brep& b)
{
    double s = 1e300;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_ti.Count() == 1) s = std::min(s, dn::arcLength(b.m_E[i], b.m_E[i].Domain().Min(), b.m_E[i].Domain().Max()));
    return s;
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    std::vector<ON_BoundingBox> zooms;
    std::vector<std::string> actions;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setZoomTo([this](const ON_BoundingBox& b) { zooms.push_back(b); });
        run.setViewActions([this](const std::string& op, double) {
            actions.push_back(op);
            return true;
        });
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    void pickEdge(dn::ObjectId id, int e) { run.input(dn::Input::pickedEdge(id, e, mid(brep(id)->m_E[e]))); }
};
// Which edge (by its middle) the zoom is centred on (-1: none).
int onlyIn(const ON_BoundingBox& box, const std::vector<ON_3dPoint>& mids)
{
    for (int i = 0; i < int(mids.size()); ++i)
        if (box.Center().DistanceTo(mids[size_t(i)]) < 1e-9) return i;
    return -1;
}
}  // namespace

TEST(edge_trim_repair_1_zoom_naked)
{
    Session s;
    const auto id = s.doc.add(openBox());
    CHECK(id && nakedCount(*s.brep(id)) == 4);
    std::vector<ON_3dPoint> mids;
    for (int e = 0; e < s.brep(id)->m_E.Count(); ++e)
        if (s.brep(id)->m_E[e].m_ti.Count() == 1) mids.push_back(mid(s.brep(id)->m_E[e]));
    const size_t undo = s.doc.undoCount();
    s.doc.setSelection({id});
    s.run.typed("ZoomNaked");
    CHECK(s.run.active() && s.zooms.size() == 1 && has(s.said, "Naked edge 1 of 4, "));
    s.run.input(dn::Input::enter());
    s.run.typed("N");
    s.run.input(dn::Input::enter());
    CHECK(s.zooms.size() == 4 && has(s.said, "Naked edge 4 of 4, "));
    // Each zoom is centred on one naked edge, a different one each time.
    std::vector<int> seen;
    for (const auto& z : s.zooms) seen.push_back(onlyIn(z, mids));
    for (int i = 0; i < 4; ++i) {
        CHECK(seen[size_t(i)] >= 0);
        for (int j = 0; j < i; ++j) CHECK(seen[size_t(i)] != seen[size_t(j)]);
    }
    // The one now is called out.
    const dn::Preview pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.marks.size() == 2 && pv.marks[1].curves.size() == 1 && pv.marks[0].curves.size() == 3);
    // P: back to the one before.
    s.run.typed("P");
    CHECK(s.zooms.size() == 5 && has(s.said, "Naked edge 3 of 4, ") && onlyIn(s.zooms[4], mids) == seen[2]);
    // All: every naked edge in view.
    s.run.typed("All");
    for (const auto& m : mids) CHECK(s.zooms.back().IsPointIn(m));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.undoCount() == undo);
    // The toolbar's Next goes on from the list kept.
    s.run.start("ZoomNaked", "Next");
    CHECK(!s.run.active() && onlyIn(s.zooms.back(), mids) >= 0);
    // A closed box: none.
    Session c;
    const auto closed = c.doc.add(*box());
    c.doc.setSelection({closed});
    c.run.typed("ZoomNaked");
    CHECK(!c.run.active() && has(c.said, "No naked edges: the objects are closed.") && c.zooms.empty());
}

TEST(edge_trim_repair_2_micro_edges)
{
    // Face A's right side is two edges: 0.998 and a 0.002 one at the corner; face B lies beside it, its left side one
    // edge. Tolerance 0.001: the micro edge is removed (shorter than 0.01) and the two faces join along the side.
    Session s;
    s.doc.setAbsoluteTolerance(0.001);
    auto a = polygon({P(0, 0), P(1, 0), P(1, 0.998), P(1, 1), P(0, 1)});
    auto b = square(1, 0, 1, 1);
    CHECK(a && a->IsValid() && a->m_E.Count() == 5 && b->IsValid());
    CHECK(shortestNaked(*a) < 0.0021);
    const auto ia = s.doc.add(*a), ib = s.doc.add(*b);
    const size_t undo = s.doc.undoCount();
    s.doc.setSelection({ia, ib});
    s.run.typed("RemoveAllNakedMicroEdges");
    CHECK(!s.run.active());
    CHECK(has(s.said, "Removed 1 naked micro edge shorter than 0.01. 1 edge joined after it."));
    CHECK(s.doc.objects().size() == 1 && s.doc.find(ia) && !s.doc.find(ib));
    const ON_Brep* j = s.brep(ia);
    CHECK(j && j->IsValid() && j->m_F.Count() == 2 && nakedCount(*j) == 6 && shortestNaked(*j) >= 0.01);
    CHECK(dn::checkGeometry(*j, 0.001).valid);
    // 6: one undo step brings both back as they were.
    CHECK(s.doc.undoCount() == undo + 1);
    s.doc.undo();
    CHECK(s.doc.objects().size() == 2 && s.brep(ia)->m_E.Count() == 5 && s.brep(ib));
    // Nothing that short: said so, nothing changed.
    Session n;
    const auto plain = n.doc.add(*square(0, 0, 1, 1));
    const size_t u0 = n.doc.undoCount();
    n.doc.setSelection({plain});
    n.run.typed("RemoveAllNakedMicroEdges");
    CHECK(has(n.said, "No naked edges shorter than 0.01.") && n.doc.undoCount() == u0);
    // A tolerance typed: 0.001 leaves the 0.002 edge alone.
    Session t;
    const auto ta = t.doc.add(*a);
    t.run.typed("RemoveAllNakedMicroEdges");
    t.run.typed("Tolerance");
    t.run.typed("0.001");
    t.doc.setSelection({ta});
    t.run.input(dn::Input::enter());
    CHECK(has(t.said, "No naked edges shorter than 0.001.") && t.brep(ta)->m_E.Count() == 5);
}

TEST(edge_trim_repair_3_refit_trim)
{
    const double tol = 0.001;
    // The bottom side's trim bulges 0.05 into the face while its edge runs straight.
    ON_Brep b(*square(0, 0, 10, 10));
    const int e = edgeAt(b, P(5, 0));
    ON_BrepTrim& t = b.m_T[b.m_E[e].m_ti[0]];
    const ON_3dPoint a = t.PointAtStart(), z = t.PointAtEnd();
    auto* bent = new ON_NurbsCurve(2, false, 3, 3);
    bent->MakeClampedUniformKnotVector();
    bent->SetCV(0, ON_3dPoint(a.x, a.y, 0));
    bent->SetCV(1, ON_3dPoint(0.5 * (a.x + z.x), 0.1, 0));
    bent->SetCV(2, ON_3dPoint(z.x, z.y, 0));
    t.ChangeTrimCurve(b.AddTrimCurve(bent));
    t.m_iso = ON_Surface::not_iso;
    b.SetTrimBoundingBoxes();
    const double before = dn::edgeOffFaces(b, e);
    CHECK(std::abs(before - 0.05) < 1e-3);
    Session s;
    const auto id = s.doc.add(b, -1, nullptr, true);
    CHECK(id);
    const size_t undo = s.doc.undoCount();
    s.run.typed("RefitTrim");
    CHECK(s.run.active());
    s.pickEdge(id, e);
    CHECK(!s.run.active() && has(s.said, "Trim refitted: the edge was 0.05 from its face, now 0."));
    const ON_Brep* r = s.brep(id);
    CHECK(r && r->IsValid() && dn::edgeOffFaces(*r, e) <= tol && dn::checkGeometry(*r, tol).valid);
    CHECK(!s.doc.find(id)->broken);
    // 6: one undo step.
    CHECK(s.doc.undoCount() == undo + 1);
    s.doc.undo();
    CHECK(std::abs(dn::edgeOffFaces(*s.brep(id), e) - 0.05) < 1e-3);

    // The edge itself 0.05 off the plane (a bump up in the middle): the edge put back onto the face.
    ON_Brep up(*square(0, 0, 10, 10));
    const int ue = edgeAt(up, P(5, 0));
    const ON_3dPoint e0 = up.m_E[ue].PointAtStart(), e1 = up.m_E[ue].PointAtEnd();
    auto* bump = new ON_NurbsCurve(3, false, 3, 3);
    bump->MakeClampedUniformKnotVector();
    bump->SetCV(0, e0);
    bump->SetCV(1, 0.5 * (e0 + e1) + ON_3dVector(0, 0, 0.1));
    bump->SetCV(2, e1);
    up.m_E[ue].ChangeEdgeCurve(up.AddEdgeCurve(bump));
    CHECK(std::abs(dn::edgeOffFaces(up, ue) - 0.05) < 1e-3);
    std::string why;
    const dn::EdgeRefit fixed = dn::refitTrim(up, ue, tol, why);
    CHECK(fixed.brep && fixed.brep->IsValid() && fixed.after <= tol && dn::checkGeometry(*fixed.brep, tol).valid);

    // A curved face (a cylinder's side): its trims refitted stay on it, the face valid.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, 5), 10), true, true));
    const int ce = edgeAt(*cyl, P(5, 0, 10));
    const dn::EdgeRefit rc = dn::refitTrim(*cyl, ce, tol, why);
    CHECK(rc.brep && rc.brep->IsValid() && rc.after <= tol && rc.brep->IsSolid());

    // DeleteInput=No: the original kept, the refitted one added.
    Session k;
    const auto kid = k.doc.add(b, -1, nullptr, true);
    k.run.typed("RefitTrim");
    k.run.typed("DeleteInput");
    k.pickEdge(kid, e);
    CHECK(k.doc.objects().size() == 2 && has(k.said, "The original is kept."));
    // Remembered for the next run; back to Yes (kept once a trim is refitted).
    k.run.typed("RefitTrim");
    CHECK(k.run.prompt().options[1].value == "No");
    k.run.typed("DeleteInput");
    k.pickEdge(kid, e);
    k.run.typed("RefitTrim");
    CHECK(k.run.prompt().options[1].value == "Yes");
    k.run.input(dn::Input::escape());
}

TEST(edge_trim_repair_4_replace_edge)
{
    const double tol = 0.001;
    // A square's straight bottom edge replaced by an arc bulging out (the plane grows to take it) and one bulging in.
    for (double bulge : {-2.0, 2.0}) {
        Session s;
        const auto id = s.doc.add(*square(0, 0, 10, 10));
        const auto arc = s.doc.add(ON_ArcCurve(ON_Arc(P(0, 0), P(5, bulge), P(10, 0))));
        const int e = edgeAt(*s.brep(id), P(5, 0));
        const size_t undo = s.doc.undoCount();
        s.run.typed("ReplaceEdge");
        s.pickEdge(id, e);
        s.run.input(dn::Input::pickedCurve(arc, P(5, bulge)));
        CHECK(!s.run.active() && has(s.said, "The edge is replaced."));
        const ON_Brep* r = s.brep(id);
        CHECK(r && r->IsValid() && dn::checkGeometry(*r, tol).valid);
        const int ne = edgeAt(*r, P(5, bulge));
        CHECK(ne >= 0 && mid(r->m_E[ne]).DistanceTo(P(5, bulge)) < 1e-6);
        // An arc: every point 5 + ... from its centre.
        ON_Arc got;
        CHECK(r->m_E[ne].IsArc(nullptr, &got, 1e-6) && std::abs(got.Radius() - ON_Arc(P(0, 0), P(5, bulge), P(10, 0)).Radius()) < 1e-6);
        CHECK(dn::edgeOffFaces(*r, ne) <= tol && nakedCount(*r) == 4);
        // 6: one undo step back to the straight edge.
        CHECK(s.doc.undoCount() == undo + 1);
        s.doc.undo();
        CHECK(mid(s.brep(id)->m_E[e]).DistanceTo(P(5, 0)) < 1e-9);
    }
    // A flat NURBS patch (the Plane command's kind) grows too.
    {
        ON_NurbsSurface ns;
        CHECK(square(0, 0, 10, 10)->m_S[0]->GetNurbForm(ns));
        std::unique_ptr<ON_Brep> nb(ON_Brep::New());
        ON_Surface* copy = ns.Duplicate();
        nb->Create(copy);
        std::string why;
        const dn::EdgeRefit r =
            dn::replaceEdge(*nb, edgeAt(*nb, P(5, 0)), ON_ArcCurve(ON_Arc(P(0, 0), P(5, -2), P(10, 0))), tol, 10 * tol, why);
        CHECK(r.brep && r.brep->IsValid() && dn::checkGeometry(*r.brep, tol).valid);
        CHECK(r.brep && mid(r.brep->m_E[edgeAt(*r.brep, P(5, -2))]).DistanceTo(P(5, -2)) < 1e-6);
    }
    // A curve standing 1 off the face in the middle: refused, saying how far.
    Session f;
    const auto id = f.doc.add(*square(0, 0, 10, 10));
    const auto off = f.doc.add(ON_ArcCurve(ON_Arc(P(0, 0), P(5, 0, 1), P(10, 0))));
    f.run.typed("ReplaceEdge");
    f.pickEdge(id, edgeAt(*f.brep(id), P(5, 0)));
    f.run.input(dn::Input::pickedCurve(off, P(5, 0, 1)));
    CHECK(f.run.active() && has(f.said, "The curve is 1 from the face: too far (more than 0.01)."));
    f.run.input(dn::Input::escape());
    // Ends that do not meet the edge's: refused.
    const auto shortArc = f.doc.add(ON_ArcCurve(ON_Arc(P(0, 0), P(4, 1), P(8, 0))));
    f.run.typed("ReplaceEdge");
    f.pickEdge(id, edgeAt(*f.brep(id), P(5, 0)));
    f.run.input(dn::Input::pickedCurve(shortArc, P(4, 1)));
    CHECK(has(f.said, "The curve's ends are 2 from the edge's ends: they must meet them."));
    f.run.input(dn::Input::escape());
}

TEST(edge_trim_repair_5_show_edges_off)
{
    Session s;
    const auto id = s.doc.add(openBox());
    const size_t undo = s.doc.undoCount();
    // Keep=No (the default): the highlight goes with the command, as before.
    s.doc.setSelection({id});
    s.run.typed("ShowEdges");
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objectsWithShowEdges().empty() && dn::keptEdgeMarks(s.doc).empty());
    // Keep=Yes: the naked edges stay shown after Enter ...
    s.doc.setSelection({id});
    s.run.typed("ShowEdges");
    s.run.typed("Keep");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && has(s.said, "The edges stay shown (ShowEdgesOff turns them off)."));
    const auto marks = dn::keptEdgeMarks(s.doc);
    CHECK(marks.size() == 1 && marks[0].curves.size() == 4 && marks[0].dots.size() == 8);
    // ... 5: until ShowEdgesOff.
    s.run.typed("ShowEdgesOff");
    CHECK(!s.run.active() && has(s.said, "Edges no longer shown on 1 object."));
    CHECK(s.doc.objectsWithShowEdges().empty() && dn::keptEdgeMarks(s.doc).empty());
    // 6: neither is an undo step.
    CHECK(s.doc.undoCount() == undo);
    // Keep back to No for later runs (remembered when the command finishes).
    s.doc.setSelection({id});
    s.run.typed("ShowEdges");
    s.run.typed("Keep");
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objectsWithShowEdges().empty());
    // Options typed with it or at its prompt (found while testing, 2026-11-16: "ShowEdges Keep=Yes" was ignored).
    s.doc.setSelection({id});
    s.run.start("ShowEdges", "Keep=Yes");
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objectsWithShowEdges().size() == 1);
    s.run.typed("ShowEdgesOff");
    s.doc.setSelection({id});
    s.run.typed("ShowEdges");
    s.run.typed("Keep=No");
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objectsWithShowEdges().empty());
    // EdgeTools opens the Edge Tools flyout.
    s.run.typed("EdgeTools");
    CHECK(!s.run.active() && !s.actions.empty() && s.actions.back() == "flyout:tb.edge_tools");
}
