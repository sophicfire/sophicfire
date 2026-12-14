// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// WireCut (docs/commands/wire_cut.md, section 5).
#include <cmath>
#include <memory>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "core/WireCut.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
ON_PolylineCurve poly(std::initializer_list<ON_3dPoint> pts)
{
    ON_Polyline pl;
    for (auto p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}
// The whole cut, as the command does it: through (or between two depths), the side at `side`.
dn::WireCutResult cutWith(const ON_Brep& b, const ON_Curve& c, const ON_3dPoint& side, bool keepAll, double from = 1, double to = -1)
{
    std::vector<const ON_Brep*> bs{&b};
    dn::WireCutSetup s = dn::wireCutSetup(c, ON_3dVector::ZeroVector, bs, ON_xy_plane, tol);
    dn::WireCutResult none;
    if (!s.why.empty()) {
        none.why = s.why;
        return none;
    }
    if (from > to) from = s.nearEnd, to = s.farEnd;
    const ON_Curve* region = dn::wireCutRegion(s, side);
    if (!region) return none;
    std::string why;
    auto cutter = dn::wireCutter(s, *region, from, to, tol, why);
    if (!cutter) {
        none.why = why;
        return none;
    }
    return dn::wireCut(b, *cutter, keepAll, tol);
}
double total(const dn::WireCutResult& r)
{
    double v = 0;
    for (const auto& b : r.breps) v += dn::meshVolume(*b);
    return v;
}
bool allSolid(const dn::WireCutResult& r)
{
    for (const auto& b : r.breps)
        if (!b->IsSolid()) return false;
    return !r.breps.empty();
}
}  // namespace

TEST(wire_cut_open_line)
{
    auto b = box(10, 10, 10);
    // 1: a line across the top (above it), through, the side y > 5 cut away: 10 x 5 x 10 left.
    ON_LineCurve line(P(-1, 5, 12), P(11, 5, 12));
    auto r = cutWith(*b, line, P(5, 8, 12), false);
    CHECK(r.cut && r.breps.size() == 1 && allSolid(r) && near(total(r), 500));
    if (r.cut) CHECK(dn::insideSolid(*r.breps[0], P(5, 2.5, 5)) && !dn::insideSolid(*r.breps[0], P(5, 7.5, 5)));
    // The other side picked: y < 5 goes.
    auto o = cutWith(*b, line, P(5, 2, 12), false);
    CHECK(o.cut && near(total(o), 500) && !dn::insideSolid(*o.breps[0], P(5, 2.5, 5)) && dn::insideSolid(*o.breps[0], P(5, 7.5, 5)));
    // 2: KeepAll: two pieces of 500.
    auto k = cutWith(*b, line, P(5, 8, 12), true);
    CHECK(k.cut && k.breps.size() == 2 && allSolid(k) && near(total(k), 1000));
    // A line shorter than the box still cuts right through (carried on past it).
    ON_LineCurve shortLine(P(4, 5, 12), P(6, 5, 12));
    auto s = cutWith(*b, shortLine, P(5, 8, 12), false);
    CHECK(s.cut && near(total(s), 500));
}

TEST(wire_cut_closed_and_depth)
{
    auto b = box(10, 10, 10);
    // 3: a 4 x 4 square in the middle, through: a square hole.
    auto sq = poly({P(3, 3, 12), P(7, 3, 12), P(7, 7, 12), P(3, 7, 12), P(3, 3, 12)});
    auto r = cutWith(*b, sq, P(5, 5, 12), false);
    CHECK(r.cut && r.breps.size() == 1 && allSolid(r) && near(total(r), 1000 - 160));
    // KeepAll: the square post and the rest.
    auto k = cutWith(*b, sq, P(5, 5, 12), true);
    CHECK(k.cut && k.breps.size() == 2 && near(total(k), 1000));
    // 4: only 3 deep from the top (depths along +z from the curve's plane at z = 12: -5 to -2 is z 7..10, plus above).
    auto slot = cutWith(*b, sq, P(5, 5, 12), false, -5, 1);
    CHECK(slot.cut && allSolid(slot) && near(total(slot), 1000 - 48));
    // 5: an L cutting off a corner: x > 6 and y > 6 goes (4 x 4 x 10).
    auto l = poly({P(6, 11, 12), P(6, 6, 12), P(11, 6, 12)});
    auto c = cutWith(*b, l, P(8, 8, 12), false);
    CHECK(c.cut && allSolid(c) && near(total(c), 1000 - 160));
}

TEST(wire_cut_cylinder_and_miss)
{
    // 6: a circle of 2 on a cylinder of 5: a round hole through it.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    ON_ArcCurve circle(ON_Circle(ON_Plane(P(0, 0, 12), ON_3dVector::ZAxis), 2));
    auto r = cutWith(*c, circle, P(0, 0, 12), false);
    CHECK(r.cut && allSolid(r) && near(total(r), ON_PI * (25 - 4) * 10));
    // 7: a curve far away: nothing cut.
    auto b = box(10, 10, 10);
    ON_ArcCurve far(ON_Circle(ON_Plane(P(50, 50, 12), ON_3dVector::ZAxis), 2));
    auto m = cutWith(*b, far, P(50, 50, 12), false);
    CHECK(!m.cut && m.breps.empty());
}

TEST(wire_cut_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto solid = doc.add(*box(10, 10, 10));
    const auto line = doc.add(ON_LineCurve(P(-1, 5, 12), P(11, 5, 12)));
    run.typed("WireCut");
    CHECK(run.active() && run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(line, P(5, 5, 12)));
    CHECK(run.prompt().selectObjects);
    doc.select(solid);
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());  // through
    CHECK(run.active() && run.prompt().noSnap);  // which side
    run.input(dn::Input::picked(P(5, 8, 0)));
    CHECK(!run.active() && doc.objects().size() == 2);
    const ON_Brep* b = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(b && b->IsSolid() && near(dn::meshVolume(*b), 500));
    // 8: one undo.
    run.typed("Undo");
    CHECK(doc.objects().size() == 2 && doc.find(solid));
    // KeepAll through: no side asked, two pieces; remembered next time.
    run.typed("WireCut");
    run.input(dn::Input::pickedCurve(line, P(5, 5, 12)));
    doc.select(solid);
    run.input(dn::Input::enter());
    run.typed("KeepAll");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 3);
    run.typed("Undo");
    // Two depths typed (from the curve's plane along +z): -4 to -2, i.e. z 8..10, on the y > 5 side, KeepAll still on.
    run.typed("WireCut");
    run.input(dn::Input::pickedCurve(line, P(5, 5, 12)));
    doc.select(solid);
    run.input(dn::Input::enter());
    CHECK(run.prompt().options.size() == 3 && run.prompt().options[2].value == "Yes");
    run.typed("KeepAll");
    run.typed("-4");
    run.typed("-2");
    run.input(dn::Input::picked(P(5, 8, 0)));
    CHECK(!run.active() && doc.objects().size() == 2);
    const ON_Brep* s = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(s && s->IsSolid() && near(dn::meshVolume(*s), 1000 - 5 * 10 * 2));
}
