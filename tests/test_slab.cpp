// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Slab (docs/commands/slab.md, section 5).
#include <cmath>
#include <memory>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/Slab.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
double volume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.001;
    s.maxAngle = 3;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return std::abs(v);
}
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
ON_PolylineCurve poly(std::initializer_list<ON_3dPoint> pts)
{
    ON_Polyline pl;
    for (auto p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}
}  // namespace

TEST(slab_open_curves)
{
    // 1: a line, 1 thick to its left (+y), 3 high: 10 x 1 x 3.
    ON_LineCurve line(P(0, 0), P(10, 0));
    auto r = dn::slab(line, 1, false, 3, ON_xy_plane, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 30));
    if (r.brep) {
        const ON_BoundingBox bb = r.brep->BoundingBox();
        CHECK(std::abs(bb.m_min.y) < 1e-6 && std::abs(bb.m_max.y - 1) < 1e-6 && std::abs(bb.m_max.z - 3) < 1e-6);
    }
    // 2: both sides: y from -0.5 to 0.5.
    auto both = dn::slab(line, 1, true, 3, ON_xy_plane, tol);
    CHECK(both.brep && near(volume(*both.brep), 30) && std::abs(both.brep->BoundingBox().m_min.y + 0.5) < 1e-6);
    // 3: an L, 1 thick inwards (its left, walking (0,0)-(10,0)-(10,10)), 3 high: (10 + 9) x 3.
    auto l = poly({P(0, 0), P(10, 0), P(10, 10)});
    auto lw = dn::slab(l, 1, false, 3, ON_xy_plane, tol);
    CHECK(lw.brep && lw.brep->IsSolid() && near(volume(*lw.brep), 57));
    // 6: downwards.
    auto down = dn::slab(line, 1, false, -3, ON_xy_plane, tol);
    CHECK(down.brep && down.brep->IsSolid() && std::abs(down.brep->BoundingBox().m_min.z + 3) < 1e-6);
}

TEST(slab_closed_curves)
{
    // 4: a 10 x 10 square (anticlockwise: left is in), 1 thick inwards, 3 high: a ring of walls, 108.
    auto sq = poly({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)});
    auto r = dn::slab(sq, 1, false, 3, ON_xy_plane, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 108));
    // 5: a circle of 5, 1 thick outwards (right of an anticlockwise circle), 2 high.
    ON_ArcCurve circle(ON_Circle(ON_xy_plane, 5));
    auto c = dn::slab(circle, -1, false, 2, ON_xy_plane, tol);
    CHECK(c.brep && c.brep->IsSolid() && near(volume(*c.brep), ON_PI * 11 * 2));
    // 7: 6 thick into a square of 10: refused.
    auto thick = dn::slab(sq, 6, false, 3, ON_xy_plane, tol);
    CHECK(!thick.brep && !thick.why.empty());
}

TEST(slab_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto c = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    // The side picked by a point (y = 1: the left), then a typed height.
    run.typed("Slab");
    CHECK(run.active() && run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(c, P(5, 0)));
    CHECK(doc.selected().size() == 1);
    run.input(dn::Input::picked(P(5, 1)));
    run.typed("3");
    CHECK(!run.active() && doc.objects().size() == 2);
    const ON_Brep* b = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(b && b->IsSolid() && near(volume(*b), 30) && doc.selected().empty());
    // 8: one undo.
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
    // Defaults by Enter: 200 thick (the last used: 1), 3000 high (the last: 3) -> the remembered ones are used.
    run.typed("Slab");
    run.input(dn::Input::pickedCurve(c, P(5, 0)));
    run.typed("BothSides");
    run.typed("");
    run.typed("");
    CHECK(!run.active() && doc.objects().size() == 2);
    const ON_Brep* d = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(d && near(volume(*d), 30) && std::abs(d->BoundingBox().m_min.y + 0.5) < 1e-6);
}

TEST(slab_free_form_is_light)
{
    // Markup 20261111-111528: a long free-form wall (millimetres, model tolerance 0.001) had 236
    // control points on its offset side. Fitted within a thousandth of the thickness it has far fewer,
    // its knots not bunched, and the wall is still 200 thick to within that.
    const ON_3dPoint cvs[] = {P(-12017.7, -9941.84), P(-7357.65, -10689.5), P(-4065.55, -8189.67), P(-10344.6, -1320.87), P(-10502.6, 3155.52),
                              P(-6813.57, 5172.92), P(-1824.99, 3552.39),  P(-110.574, 4060.17),  P(3378.38, 6821.73)};
    ON_NurbsCurve c(3, false, 4, 9);
    for (int i = 0; i < 9; ++i) c.SetCV(i, cvs[i]);
    c.MakeClampedUniformKnotVector();
    auto r = dn::slab(c, 200, false, 3000, ON_xy_plane, tol);
    CHECK(r.brep && r.brep->IsSolid());
    if (!r.brep) return;
    int most = 0;
    const ON_BrepFace* wall = nullptr;
    for (int i = 0; i < r.brep->m_F.Count(); ++i) {
        ON_NurbsSurface ns;
        r.brep->m_F[i].GetNurbForm(ns);
        const int n = std::max(ns.CVCount(0), ns.CVCount(1));
        if (n > most) {
            most = n;
            wall = &r.brep->m_F[i];
        }
    }
    CHECK(most > 9 && most <= 80);
    // Its knots: neighbouring spans differ by less than eight times.
    ON_NurbsSurface ns;
    wall->GetNurbForm(ns);
    const int dir = ns.CVCount(0) >= ns.CVCount(1) ? 0 : 1;
    std::vector<double> k(size_t(ns.SpanCount(dir) + 1));
    ns.GetSpanVector(dir, k.data());
    double worstRatio = 1;
    for (size_t i = 1; i + 1 < k.size(); ++i) {
        const double a = k[i] - k[i - 1], b = k[i + 1] - k[i];
        worstRatio = std::max(worstRatio, std::max(a / b, b / a));
    }
    CHECK(worstRatio < 8);
    // 200 thick everywhere, to within 0.2 (and a little): points along the offset side.
    const ON_Interval d = ns.Domain(dir);
    double worst = 0;
    for (int i = 0; i <= 400; ++i) {
        const double u = d.ParameterAt(i / 400.0);
        const ON_3dPoint q = dir == 0 ? ns.PointAt(u, ns.Domain(1).Min()) : ns.PointAt(ns.Domain(0).Min(), u);
        const double t = dn::closestParameter(c, ON_3dPoint(q.x, q.y, 0));
        worst = std::max(worst, std::abs(c.PointAt(t).DistanceTo(ON_3dPoint(q.x, q.y, 0)) - 200));
    }
    CHECK(worst < 0.25);
}
