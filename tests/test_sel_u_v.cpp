// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SelU, SelV, SelUV (docs/commands/sel_u_v.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/CurveTools.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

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
    size_t selected(dn::ObjectId id) const
    {
        const auto s = doc.selectedPoints();
        const auto it = s.find(id);
        return it == s.end() ? 0 : it->second.size();
    }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};

// Points at (i, j, 0): u is x, v is y.
dn::ObjectId grid(Session& s, int nu, int nv, double x0 = 0)
{
    auto* n = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    n->MakeClampedUniformKnotVector(0, 1.0);
    n->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) n->SetCV(i, j, P(x0 + i, j));
    ON_Brep b;
    ON_Surface* made = n;
    b.Create(made);
    const auto id = s.doc.add(b);
    s.doc.setPointsOn(id, true);
    return id;
}
}  // namespace

TEST(selpts_1_2_3_row_column_cross)
{
    Session s;
    const auto id = grid(s, 8, 6);
    const int k = s.index(id, P(3, 2));
    s.doc.selectPoint(id, k);
    s.type({"SelU"});
    CHECK(!s.run.active() && s.selected(id) == 8);
    for (int i = 0; i < 8; ++i) CHECK(s.doc.isPointSelected(id, s.index(id, P(i, 2))));
    CHECK(!s.doc.isPointSelected(id, s.index(id, P(3, 3))));
    s.doc.clearPointSelection();
    s.doc.selectPoint(id, k);
    s.type({"SelV"});
    CHECK(s.selected(id) == 6);
    for (int j = 0; j < 6; ++j) CHECK(s.doc.isPointSelected(id, s.index(id, P(3, j))));
    s.doc.clearPointSelection();
    s.doc.selectPoint(id, k);
    s.type({"SelUV"});
    CHECK(s.selected(id) == 13);
}

TEST(selpts_4_5_several_points_and_objects)
{
    Session s;
    const auto a = grid(s, 8, 6), b = grid(s, 5, 5, 20);
    s.doc.selectPoint(a, s.index(a, P(1, 1)));
    s.doc.selectPoint(a, s.index(a, P(2, 4)));
    s.doc.selectPoint(b, s.index(b, P(22, 3)));
    s.type({"SelU"});
    CHECK(s.selected(a) == 16 && s.selected(b) == 5);
}

TEST(selpts_6_nothing_chosen)
{
    Session s;
    grid(s, 5, 5);
    s.type({"SelU"});
    CHECK(!s.run.active() && s.saidText("Select a control point first"));
}

TEST(selpts_7_seam)
{
    Session s;
    std::string why;
    auto side = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, why);
    const auto id = s.doc.add(*side);
    s.doc.setPointsOn(id, true);
    const int k = s.index(id, P(5, 0, 10));
    CHECK(k >= 0);
    s.doc.selectPoint(id, k);
    s.type({"SelUV"});  // round the top (8), and down the seam (one more)
    CHECK(s.selected(id) == 9 && !s.saidText("tip"));
}

TEST(selpts_8_poles)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto id = s.doc.objects().back().id;
    s.doc.setPointsOn(id, true);
    s.doc.clearSelection();
    const int pole = s.index(id, P(0, 0, 5));
    CHECK(pole >= 0);
    for (const char* cmd : {"SelU", "SelV"}) {
        s.doc.clearPointSelection();
        s.doc.selectPoint(id, pole);
        s.said.clear();
        s.type({cmd});
        CHECK(s.selected(id) == 1 && s.saidText("tip"));
    }
    // An ordinary point on the equator: its meridian runs from pole to pole, the poles included; the
    // equator goes round.
    const int k = s.index(id, P(5, 0, 0));
    CHECK(k >= 0);
    const size_t total = s.pts(id).size();
    size_t a = 0, b = 0;
    for (const char* cmd : {"SelU", "SelV"}) {
        s.doc.clearPointSelection();
        s.doc.selectPoint(id, k);
        s.said.clear();
        s.type({cmd});
        CHECK(!s.saidText("tip") && s.selected(id) > 1 && s.selected(id) < total);
        const bool withPole = s.doc.isPointSelected(id, pole);
        (withPole ? a : b) = s.selected(id);
    }
    CHECK(a == 5 && b == 8);  // the meridian's 5 points, the equator's 8
}

TEST(selpts_9_curve)
{
    Session s;
    const auto c = s.doc.add(*dn::curveFromControlPoints({P(0, 0), P(5, 10), P(10, 0), P(15, 10)}, 3, false));
    s.doc.setPointsOn(c, true);
    s.doc.selectPoint(c, 1);
    s.type({"SelV"});
    CHECK(s.selected(c) == 1);
    s.type({"SelU"});
    CHECK(s.selected(c) == 4);
}

TEST(selpts_10_move_the_row)
{
    Session s;
    const auto id = grid(s, 8, 6);
    s.doc.selectPoint(id, s.index(id, P(0, 5)));
    s.type({"SelU", "Move", "0,0", "0,0,3"});
    for (int i = 0; i < 8; ++i) CHECK(s.index(id, P(i, 5, 3)) >= 0);
    CHECK(s.index(id, P(3, 4, 0)) >= 0);
    const auto* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
    CHECK(b && b->IsValid() && b->IsSurface());
}
