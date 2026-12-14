// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// NextU / PrevU / NextV / PrevV, AddNext..., HidePt / ShowPt / InvertPt (docs/commands/point_stepping.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/CurveTools.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    std::vector<ON_3dPoint> pts(dn::ObjectId id) const { return dn::controlPoints(*doc.find(id)->geometry); }
    int index(dn::ObjectId id, const ON_3dPoint& p) const
    {
        const auto v = pts(id);
        for (int i = 0; i < int(v.size()); ++i)
            if (v[size_t(i)].DistanceTo(p) < 1e-6) return i;
        return -1;
    }
    std::vector<int> selected(dn::ObjectId id) const
    {
        const auto s = doc.selectedPoints();
        const auto it = s.find(id);
        return it == s.end() ? std::vector<int>{} : it->second;
    }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};

// Points at (i, j, 0): u is x, v is y.
dn::ObjectId grid(Session& s, int nu, int nv)
{
    auto* n = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    n->MakeClampedUniformKnotVector(0, 1.0);
    n->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) n->SetCV(i, j, P(i, j));
    ON_Brep b;
    ON_Surface* made = n;
    b.Create(made);
    const auto id = s.doc.add(b);
    s.doc.setPointsOn(id, true);
    return id;
}
}  // namespace

TEST(ptstep_1_next_u_twice)
{
    Session s;
    const auto id = grid(s, 5, 4);
    s.doc.selectPoint(id, s.index(id, P(0, 0)));
    s.type({"NextU", "NextU"});
    CHECK(!s.run.active());
    CHECK(s.selected(id) == std::vector<int>{s.index(id, P(2, 0))});
    s.type({"NextV"});
    CHECK(s.selected(id) == std::vector<int>{s.index(id, P(2, 1))});
    s.type({"PrevU", "PrevV"});
    CHECK(s.selected(id) == std::vector<int>{s.index(id, P(1, 0))});
    // An open row stops at its end.
    s.said.clear();
    s.type({"PrevU", "PrevU"});
    CHECK(s.selected(id) == std::vector<int>{s.index(id, P(0, 0))} && s.saidText("at the end"));
    CHECK(!s.doc.canUndo());  // only the selection changed
}

TEST(ptstep_2_add_next_u_makes_a_row)
{
    Session s;
    const auto id = grid(s, 5, 4);
    s.doc.selectPoint(id, s.index(id, P(0, 2)));
    s.type({"AddNextU", "AddNextU", "AddNextU"});
    const auto sel = s.selected(id);
    CHECK(sel.size() == 4);
    for (int i = 0; i < 4; ++i) CHECK(s.doc.isPointSelected(id, s.index(id, P(i, 2))));
    s.doc.clearPointSelection();
    s.doc.selectPoint(id, s.index(id, P(4, 3)));
    s.type({"AddPrevV", "AddPrevV"});
    CHECK(s.selected(id).size() == 3 && s.doc.isPointSelected(id, s.index(id, P(4, 1))));
}

TEST(ptstep_3_wraps_round_a_closed_direction)
{
    Session s;
    std::string why;
    auto side = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, why);
    const auto id = s.doc.add(*side);
    s.doc.setPointsOn(id, true);
    const int seam = s.index(id, P(5, 0, 0)), other = s.index(id, P(5, -5, 0));
    CHECK(seam >= 0 && other >= 0);
    // Round the cylinder one way it wraps to the far side of the seam; up its height it is at the end.
    int wrapped = 0;
    for (const char* cmd : {"PrevU", "PrevV"}) {
        s.doc.clearPointSelection();
        s.doc.selectPoint(id, seam);
        s.type({cmd});
        if (s.selected(id) == std::vector<int>{other}) ++wrapped;
    }
    CHECK(wrapped == 1);
    // And on, all the way round, back to the start.
    for (const char* cmd : {"NextU", "NextV"}) {
        s.doc.clearPointSelection();
        s.doc.selectPoint(id, seam);
        for (int k = 0; k < 8; ++k) s.type({cmd});
        if (s.selected(id) == std::vector<int>{seam}) ++wrapped;
    }
    CHECK(wrapped >= 2);
    // A closed curve wraps too.
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 3)));
    s.doc.setPointsOn(c, true);
    s.doc.clearPointSelection();
    s.doc.selectPoint(c, 0);
    s.type({"PrevU"});
    CHECK(s.selected(c) == std::vector<int>{int(s.pts(c).size()) - 1});
}

TEST(ptstep_4_curve_has_no_v)
{
    Session s;
    const auto c = s.doc.add(*dn::curveFromControlPoints({P(0, 0), P(5, 10), P(10, 0), P(15, 10)}, 3, false));
    s.doc.setPointsOn(c, true);
    s.doc.selectPoint(c, 1);
    s.type({"NextV"});
    CHECK(s.saidText("only one direction") && s.selected(c) == std::vector<int>{1});
    s.type({"NextU"});
    CHECK(s.selected(c) == std::vector<int>{2});
    s.said.clear();
    s.type({"NextU", "NextU"});
    CHECK(s.selected(c) == std::vector<int>{3} && s.saidText("at the end"));
}

TEST(ptstep_5_hide_and_show)
{
    Session s;
    const auto id = grid(s, 5, 4);
    const int a = s.index(id, P(1, 1)), b = s.index(id, P(2, 1)), c = s.index(id, P(3, 2));
    for (int k : {a, b, c}) s.doc.selectPoint(id, k);
    s.type({"HidePt"});
    CHECK(s.saidText("3 control points hidden") && s.selected(id).empty());
    CHECK(s.doc.isPointHidden(id, a) && s.doc.isPointHidden(id, b) && s.doc.isPointHidden(id, c));
    // A box round everything takes the other 17, not the hidden ones.
    for (const auto& r : dn::pickControlPointsInRect(s.doc, top, top(P(-1, -1)), top(P(6, 6)))) s.doc.selectPoint(r.id, r.index);
    CHECK(s.selected(id).size() == 17 && !s.doc.isPointSelected(id, a));
    // Not picked by a click, nor snapped to.
    CHECK(!dn::pickControlPoint(s.doc, top, top(P(1, 1)), 3));
    dn::SnapSettings st;
    st.on = {dn::SnapKind::Point};
    const auto snap = dn::findSnap(s.doc, top, top(P(1, 1)), st);
    CHECK(!snap || snap.point.DistanceTo(P(1, 1)) > 1e-9);
    // Stepping passes over a hidden point.
    s.doc.clearPointSelection();
    s.doc.selectPoint(id, s.index(id, P(0, 1)));
    s.type({"NextU"});
    CHECK(s.selected(id) == std::vector<int>{s.index(id, P(3, 1))});
    // ShowPt: back, and selected.
    s.said.clear();
    s.type({"ShowPt"});
    CHECK(s.saidText("3 control points shown"));
    CHECK(s.selected(id) == (std::vector<int>{std::min({a, b, c}), a + b + c - std::min({a, b, c}) - std::max({a, b, c}), std::max({a, b, c})}));
    CHECK(!s.doc.isPointHidden(id, a) && !s.doc.canUndo());
}

TEST(ptstep_5b_hidden_points_reset_when_the_object_changes_shape)
{
    Session s;
    const auto id = grid(s, 5, 4);
    s.doc.selectPoint(id, 7);
    s.type({"HidePt"});
    CHECK(s.doc.isPointHidden(id, 7));
    // Moving other points keeps them hidden.
    s.doc.selectPoint(id, 0);
    s.type({"Move", "0,0", "0,0,1"});
    CHECK(s.doc.isPointHidden(id, 7));
    // A different number of control points (Rebuild and the like): all shown again.
    auto* n = new ON_NurbsSurface(3, false, 4, 4, 6, 4);
    n->MakeClampedUniformKnotVector(0, 1.0);
    n->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 4; ++j) n->SetCV(i, j, P(i, j));
    ON_Brep b;
    ON_Surface* made = n;
    b.Create(made);
    s.doc.replace(id, b);
    CHECK(!s.doc.isPointHidden(id, 7) && !s.doc.hasHiddenPoints(id));
}

TEST(ptstep_6_invert)
{
    Session s;
    const auto id = grid(s, 5, 4);
    s.doc.selectPoint(id, 0);
    s.doc.selectPoint(id, 5);
    s.type({"InvertPt"});
    CHECK(s.selected(id).size() == 18 && !s.doc.isPointSelected(id, 0) && !s.doc.isPointSelected(id, 5));
    // Hidden points do not count.
    s.doc.clearPointSelection();
    s.doc.selectPoint(id, 9);
    s.type({"HidePt", "InvertPt"});
    CHECK(s.selected(id).size() == 19 && !s.doc.isPointSelected(id, 9));
    s.type({"InvertPt"});
    CHECK(s.selected(id).empty());
}

TEST(ptstep_7_mesh_vertices)
{
    Session s;
    ON_Mesh m;
    m.m_V.Append(ON_3fPoint(0, 0, 0));
    m.m_V.Append(ON_3fPoint(1, 0, 0));
    m.m_V.Append(ON_3fPoint(1, 1, 0));
    m.m_V.Append(ON_3fPoint(0, 1, 0));
    ON_MeshFace f;
    f.vi[0] = 0, f.vi[1] = 1, f.vi[2] = 2, f.vi[3] = 3;
    m.m_F.Append(f);
    m.m_dV.Destroy();
    m.ComputeVertexNormals();
    const auto id = s.doc.add(m);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 1);
    s.type({"NextU"});
    CHECK(s.saidText("no U or V order") && s.selected(id) == std::vector<int>{1});
    s.type({"HidePt", "InvertPt"});
    CHECK(s.doc.isPointHidden(id, 1) && s.selected(id).size() == 3);
    s.type({"ShowPt"});
    CHECK(s.selected(id) == std::vector<int>{1});
}

TEST(ptstep_8_nothing_selected)
{
    Session s;
    grid(s, 5, 4);
    for (const char* cmd : {"NextU", "AddPrevV", "HidePt"}) {
        s.said.clear();
        s.type({cmd});
        CHECK(!s.run.active() && s.saidText("first"));
    }
    s.type({"ShowPt"});
    CHECK(s.saidText("No hidden control points"));
}
