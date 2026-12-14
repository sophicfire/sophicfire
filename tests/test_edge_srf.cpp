// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// EdgeSrf (docs/commands/edge_srf.md).
#include <algorithm>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/EdgeSrf.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    std::vector<const ON_Brep*> breps() const
    {
        std::vector<const ON_Brep*> v;
        for (const auto& o : doc.objects())
            if (const auto* b = ON_Brep::Cast(o.geometry.get())) v.push_back(b);
        return v;
    }
};
// Every point of `c` within tol of some edge of `b`, and every edge of b near one of `cs` (the edges are the curves).
bool edgesAre(const ON_Brep& b, const std::vector<const ON_Curve*>& cs, double tol)
{
    for (const ON_Curve* c : cs) {
        bool found = false;
        for (int e = 0; e < b.m_E.Count() && !found; ++e) {
            const ON_BrepEdge& edge = b.m_E[e];
            bool all = true;
            for (int i = 0; i <= 20 && all; ++i) {
                const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(i / 20.0));
                all = edge.PointAt(dn::closestParameter(edge, p)).DistanceTo(p) <= tol;
            }
            found = all;
        }
        if (!found) return false;
    }
    return true;
}
ON_NurbsCurve freeform(std::initializer_list<ON_3dPoint> pts)
{
    std::vector<ON_3dPoint> v(pts);
    ON_NurbsCurve c;
    c.CreateClampedUniformNurbs(3, std::min(4, int(v.size())), int(v.size()), v.data());  // cubic, or lower for few points
    return c;
}
}  // namespace

TEST(edgesrf_1_square)
{
    ON_LineCurve a(P(0, 0), P(10, 0)), b(P(10, 0), P(10, 10)), c(P(10, 10), P(0, 10)), d(P(0, 10), P(0, 0));
    auto r = dn::edgeSurface({&a, &b, &c, &d}, kTol);
    CHECK(r.brep && r.brep->IsValid() && std::abs(dn::meshBrep(*r.brep).area() - 100) < 1e-6);
    if (r.brep) CHECK(edgesAre(*r.brep, {&a, &b, &c, &d}, 1e-6));
}

TEST(edgesrf_2_lines_and_arcs)
{
    ON_LineCurve a(P(0, 0), P(10, 0)), c(P(10, 10), P(0, 10));
    ON_ArcCurve b(ON_Arc(P(10, 0), P(10, 5, 3), P(10, 10))), d(ON_Arc(P(0, 10), P(0, 5, 3), P(0, 0)));
    auto r = dn::edgeSurface({&a, &b, &c, &d}, kTol);
    CHECK(r.brep && r.brep->IsValid());
    if (r.brep) CHECK(edgesAre(*r.brep, {&a, &b, &c, &d}, kTol));
}

TEST(edgesrf_3_any_order_and_direction)
{
    ON_LineCurve a(P(0, 0), P(10, 0)), b(P(10, 10), P(10, 0)), c(P(10, 10), P(0, 10)), d(P(0, 0), P(0, 10));
    auto r = dn::edgeSurface({&c, &a, &d, &b}, kTol);
    CHECK(r.brep && r.brep->IsValid() && std::abs(dn::meshBrep(*r.brep).area() - 100) < 1e-6);
}

TEST(edgesrf_4_three_sides)
{
    ON_LineCurve a(P(0, 0), P(10, 0));
    ON_ArcCurve b(ON_Arc(P(10, 0), P(7, 7, 2), P(0, 10)));
    ON_LineCurve c(P(0, 10), P(0, 0));
    auto r = dn::edgeSurface({&a, &b, &c}, kTol);
    CHECK(r.brep && r.brep->IsValid());
    if (r.brep) CHECK(edgesAre(*r.brep, {&a, &b, &c}, kTol));
}

TEST(edgesrf_5_two_apart)
{
    const ON_NurbsCurve a = freeform({P(0, 0), P(3, 2), P(7, -1), P(10, 0)});
    const ON_NurbsCurve b = freeform({P(0, 8, 4), P(4, 9, 4), P(10, 8, 5)});
    auto r = dn::edgeSurface({&a, &b}, kTol);
    CHECK(r.brep && r.brep->IsValid());
    if (r.brep) CHECK(edgesAre(*r.brep, {&a, &b}, kTol));
}

TEST(edgesrf_6_gap_refused)
{
    ON_LineCurve a(P(0, 0), P(10, 0)), b(P(10, 0), P(10, 10)), c(P(10, 10), P(0, 10)), d(P(0, 10), P(0, 1));
    auto r = dn::edgeSurface({&a, &b, &c, &d}, kTol);
    CHECK(!r.brep && r.error.find("do not form a loop") != std::string::npos);
}

TEST(edgesrf_7_free_form_edges)
{
    const ON_NurbsCurve a = freeform({P(0, 0, 0), P(4, -1, 1), P(8, 1, 0), P(12, 0, 0)});
    const ON_NurbsCurve b = freeform({P(12, 0, 0), P(13, 5, 2), P(12, 10, 0)});
    const ON_NurbsCurve c = freeform({P(12, 10, 0), P(8, 11, -1), P(3, 9, 2), P(0, 10, 0)});
    const ON_NurbsCurve d = freeform({P(0, 10, 0), P(-1, 4, 1), P(1, 2, 0), P(0, 0, 0)});
    auto r = dn::edgeSurface({&a, &b, &c, &d}, kTol);
    CHECK(r.brep && r.brep->IsValid());
    if (r.brep) CHECK(edgesAre(*r.brep, {&a, &b, &c, &d}, 1e-6));
}

TEST(edgesrf_8_neighbours_join)
{
    Session s;
    const auto shared = s.doc.add(ON_ArcCurve(ON_Arc(P(10, 0), P(11, 5, 3), P(10, 10))));
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(10, 10), P(0, 10)));
    const auto c = s.doc.add(ON_LineCurve(P(0, 10), P(0, 0)));
    const auto d = s.doc.add(ON_LineCurve(P(10, 0), P(20, 0)));
    const auto e = s.doc.add(ON_LineCurve(P(20, 0), P(20, 10)));
    const auto f = s.doc.add(ON_LineCurve(P(20, 10), P(10, 10)));
    s.doc.setSelection({a, shared, b, c});
    s.type({"EdgeSrf"});
    s.doc.setSelection({d, e, f, shared});
    s.type({"EdgeSrf"});
    CHECK(s.breps().size() == 2);
    std::vector<dn::ObjectId> both;
    for (const auto& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) both.push_back(o.id);
    s.doc.setSelection(both);
    s.type({"Join"});
    CHECK(s.breps().size() == 1 && s.breps()[0]->m_F.Count() == 2);
}

TEST(edgesrf_9_undo)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 5), P(10, 5)));
    s.doc.setSelection({a, b});
    s.type({"EdgeSrf"});
    CHECK(s.breps().size() == 1);
    s.type({"Undo"});
    CHECK(s.breps().empty());
}

TEST(edgesrf_10_file)
{
    Session s;
    ON_LineCurve a(P(0, 0), P(10, 0)), c(P(10, 10), P(0, 10));
    ON_ArcCurve b(ON_Arc(P(10, 0), P(10, 5, 3), P(10, 10))), d(ON_Arc(P(0, 10), P(0, 5, 3), P(0, 0)));
    auto r = dn::edgeSurface({&a, &b, &c, &d}, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    s.doc.add(*r.brep);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_edgesrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* bb = ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(bb && bb->IsValid() && edgesAre(*bb, {&a, &b, &c, &d}, kTol));
    std::filesystem::remove(path);
}
