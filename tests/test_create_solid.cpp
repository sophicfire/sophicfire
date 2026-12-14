// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CreateSolid (docs/commands/create_solid.md, section 5).
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CreateSolid.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
// A flat rectangle with corners a, b, (b + d - a), d.
std::unique_ptr<ON_Brep> quad(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& d)
{
    ON_Plane pl(a, b - a, d - a);
    auto* ps = new ON_PlaneSurface(pl);
    ps->SetExtents(0, ON_Interval(0, a.DistanceTo(b)), true);
    ps->SetExtents(1, ON_Interval(0, a.DistanceTo(d)), true);
    auto br = std::make_unique<ON_Brep>();
    br->Create(ps);
    return br;
}
// The six sides of the box lo..hi in each direction, each grown by `grow` beyond its edges.
std::vector<std::unique_ptr<ON_Brep>> sides(double lo, double hi, double grow, bool top = true)
{
    const double a = lo - grow, b = hi + grow;
    std::vector<std::unique_ptr<ON_Brep>> s;
    s.push_back(quad(P(a, a, lo), P(b, a, lo), P(a, b, lo)));
    if (top) s.push_back(quad(P(a, a, hi), P(b, a, hi), P(a, b, hi)));
    s.push_back(quad(P(a, lo, a), P(b, lo, a), P(a, lo, b)));
    s.push_back(quad(P(a, hi, a), P(b, hi, a), P(a, hi, b)));
    s.push_back(quad(P(lo, a, a), P(lo, b, a), P(lo, a, b)));
    s.push_back(quad(P(hi, a, a), P(hi, b, a), P(hi, a, b)));
    return s;
}
std::vector<const ON_Brep*> ptrs(const std::vector<std::unique_ptr<ON_Brep>>& v)
{
    std::vector<const ON_Brep*> p;
    for (const auto& b : v) p.push_back(b.get());
    return p;
}
std::vector<double> volumes(const dn::CreateSolidResult& r)
{
    std::vector<double> v;
    for (const auto& s : r.solids) v.push_back(s->IsSolid() ? dn::meshVolume(*s) : -1);
    std::sort(v.begin(), v.end());
    return v;
}
}  // namespace

TEST(create_solid_box)
{
    // 1: six sides meeting edge to edge.
    auto exact = sides(0, 10, 0);
    auto r = dn::createSolids(ptrs(exact), tol);
    auto v = volumes(r);
    CHECK(v.size() == 1 && near(v[0], 1000));
    // 2: each grown by 2, crossing each other: the parts sticking out go.
    auto grown = sides(0, 10, 2);
    auto g = dn::createSolids(ptrs(grown), tol);
    auto w = volumes(g);
    CHECK(w.size() == 1 && near(w[0], 1000));
    // 3: a wall at x = 4 inside: two solids, 400 and 600.
    grown.push_back(quad(P(4, -2, -2), P(4, 12, -2), P(4, -2, 12)));
    auto two = dn::createSolids(ptrs(grown), tol);
    auto t = volumes(two);
    CHECK(t.size() == 2 && near(t[0], 400) && near(t[1], 600));
}

TEST(create_solid_cylinder_and_open)
{
    // 4: an open cylinder (r 3, 12 high) cut by two big planes at z 1 and 11.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 3), 12);
    std::vector<std::unique_ptr<ON_Brep>> in;
    in.emplace_back(ON_BrepCylinder(cyl, false, false));
    in.push_back(quad(P(-5, -5, 1), P(5, -5, 1), P(-5, 5, 1)));
    in.push_back(quad(P(-5, -5, 11), P(5, -5, 11), P(-5, 5, 11)));
    auto r = dn::createSolids(ptrs(in), tol);
    auto v = volumes(r);
    CHECK(v.size() == 1 && near(v[0], ON_PI * 9 * 10));
    // 5: no top: nothing closed off.
    auto open = sides(0, 10, 2, false);
    auto o = dn::createSolids(ptrs(open), tol);
    CHECK(o.solids.empty() && !o.why.empty());
}

TEST(create_solid_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto s = sides(0, 10, 2);
    std::vector<dn::ObjectId> ids;
    for (const auto& b : s) ids.push_back(doc.add(*b));
    // 6: DeleteInput=No keeps the surfaces.
    run.typed("CreateSolid");
    CHECK(run.active() && run.prompt().selectObjects);
    run.typed("DeleteInput");
    doc.setSelection(ids);
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 7);
    const ON_Brep* b = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(b && b->IsSolid() && near(dn::meshVolume(*b), 1000));
    // 7: one undo.
    run.typed("Undo");
    CHECK(doc.objects().size() == 6);
    // Remembered: No; switched back to Yes, the surfaces go.
    run.typed("CreateSolid");
    CHECK(run.prompt().options[0].value == "No");
    run.typed("DeleteInput");
    doc.setSelection(ids);
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 1);
    // Five sides only: nothing changes.
    run.typed("Undo");
    run.typed("CreateSolid");
    doc.setSelection({ids.begin(), ids.end() - 1});
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 6);
}
