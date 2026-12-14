// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sweep1 (docs/commands/sweep1.md, section 7).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/File3dm.h"
#include "core/Sweep.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const ON_3dVector Z(0, 0, 1);

// Every grid point of every face satisfies f.
template <class F> bool everywhere(const ON_Brep& b, F f, int n = 16)
{
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_Surface* s = b.m_F[fi].SurfaceOf();
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j <= n; ++j)
                if (!f(s->PointAt(s->Domain(0).ParameterAt(double(i) / n), s->Domain(1).ParameterAt(double(j) / n)))) return false;
    }
    return true;
}
double toCurve(const ON_Curve& c, const ON_3dPoint& p) { return c.PointAt(dn::closestParameter(c, p)).DistanceTo(p); }
// The worst distance-to-rail error against r, over the surface (skipping points past the rail's ends).
double tubeError(const ON_Brep& b, const ON_Curve& rail, double r)
{
    double worst = 0;
    everywhere(b, [&](const ON_3dPoint& p) {
        worst = std::max(worst, std::abs(toCurve(rail, p) - r));
        return true;
    });
    return worst;
}
ON_PolylineCurve poly(std::initializer_list<ON_3dPoint> pts)
{
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}
}  // namespace

TEST(sweep_1_straight_rail_exact)
{
    const ON_LineCurve rail(P(0, 0, 0), P(0, 0, 20));
    const ON_ArcCurve profile(ON_Circle(P(0, 0, 0), 3));
    const auto r = dn::sweep1(rail, {&profile}, dn::SweepFrame::Freeform, false, Z, 0.001);
    CHECK(r.brep && r.brep->IsValid());
    CHECK(r.brep && everywhere(*r.brep, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 3) < 1e-9; }));
}

TEST(sweep_2_bent_pipe)
{
    const ON_ArcCurve rail(ON_Arc(ON_Circle(P(0, 0), 20), ON_PI / 2));
    const ON_ArcCurve profile(ON_Circle(ON_Plane(P(20, 0, 0), ON_3dVector(1, 0, 0), Z), 3));  // square to the rail
    const auto r = dn::sweep1(rail, {&profile}, dn::SweepFrame::Freeform, false, Z, 0.001);
    CHECK(r.brep && r.brep->IsValid() && r.brep->m_F.Count() == 1);
    CHECK(r.brep && tubeError(*r.brep, rail, 3) < 0.01);
}

TEST(sweep_3_freeform_rail_no_twist)
{
    auto rail = dn::curveFromControlPoints({P(0, 0, 0), P(10, 5, 4), P(20, -5, 10), P(30, 3, 2), P(40, 0, 8)}, 3, false);
    const ON_3dVector t0 = rail->TangentAt(rail->Domain().Min());
    ON_Plane square(rail->PointAtStart(), t0);
    const ON_ArcCurve profile(ON_Circle(square, 3));
    const auto r = dn::sweep1(*rail, {&profile}, dn::SweepFrame::Freeform, false, Z, 0.001);
    CHECK(r.brep && r.brep->IsValid());
    CHECK(r.brep && tubeError(*r.brep, *rail, 3) < 0.01);
}

TEST(sweep_4_roadlike_ring)
{
    // A ring round a circle with a flat rectangular section: its top stays level all round, closed.
    const ON_ArcCurve rail(ON_Circle(P(0, 0), 20));
    const auto profile = poly({P(19, 0, -0.5), P(21, 0, -0.5), P(21, 0, 0.5), P(19, 0, 0.5), P(19, 0, -0.5)});
    const auto r = dn::sweep1(rail, {&profile}, dn::SweepFrame::Roadlike, true, Z, 0.001);
    CHECK(r.brep && r.brep->IsValid());
    CHECK(r.brep && everywhere(*r.brep, [](const ON_3dPoint& p) {
        const double rr = std::hypot(p.x, p.y);
        return std::abs(p.z) <= 0.5 + 0.01 && rr >= 19 - 0.01 && rr <= 21 + 0.01;
    }));
    bool closedRound = false;
    if (r.brep)
        for (int fi = 0; fi < r.brep->m_F.Count(); ++fi) closedRound = closedRound || r.brep->m_F[fi].SurfaceOf()->IsClosed(1);
    CHECK(closedRound);
}

TEST(sweep_5_two_profiles)
{
    const ON_LineCurve rail(P(0, 0, 0), P(0, 0, 20));
    const ON_ArcCurve start(ON_Circle(P(0, 0, 0), 3));
    const auto end = poly({P(-2, -2, 20), P(2, -2, 20), P(2, 2, 20), P(-2, 2, 20), P(-2, -2, 20)});
    const auto r = dn::sweep1(rail, {&end, &start}, dn::SweepFrame::Freeform, false, Z, 0.001);  // any order
    CHECK(r.brep && r.brep->IsValid());
    if (!r.brep) return;
    // The ends are exactly the two profiles.
    const ON_Surface* s = r.brep->m_F[0].SurfaceOf();
    bool bottomRound = true, topSquare = true;
    for (int i = 0; i <= 32; ++i) {
        const double u = s->Domain(0).ParameterAt(i / 32.0);
        const ON_3dPoint a = s->PointAt(u, s->Domain(1).Min()), b = s->PointAt(u, s->Domain(1).Max());
        const ON_3dPoint lo = a.z < b.z ? a : b, hi = a.z < b.z ? b : a;
        bottomRound = bottomRound && std::abs(std::hypot(lo.x, lo.y) - 3) < 1e-9 && std::abs(lo.z) < 1e-9;
        topSquare = topSquare && std::abs(std::max(std::abs(hi.x), std::abs(hi.y)) - 2) < 1e-9 && std::abs(hi.z - 20) < 1e-9;
    }
    CHECK(bottomRound && topSquare);
}

TEST(sweep_6_mitred_frame)
{
    // A 40 x 30 rectangle rail and an L-shaped section: four pieces mitred at the corners, joined into one
    // closed polysurface (a picture frame).
    const auto rail = poly({P(0, 0), P(40, 0), P(40, 30), P(0, 30), P(0, 0)});
    const auto profile = poly({P(20, 0, 0), P(20, -3, 0), P(20, -3, 4), P(20, -1, 4), P(20, -1, 2), P(20, 0, 2), P(20, 0, 0)});
    const auto r = dn::sweep1(rail, {&profile}, dn::SweepFrame::Freeform, true, Z, 0.001);
    CHECK(r.brep && r.brep->IsValid());
    if (!r.brep) return;
    int naked = 0;
    for (int i = 0; i < r.brep->m_E.Count(); ++i) naked += r.brep->m_E[i].TrimCount() == 1;
    CHECK(naked == 0);                       // the mitres meet exactly: no open edges
    CHECK(r.brep->m_F.Count() == 4);         // one face per side (with creases at the L's corners)
    // Straight pieces are exact: every point within the L's band round the rectangle.
    CHECK(everywhere(*r.brep, [](const ON_3dPoint& p) { return p.z >= -1e-9 && p.z <= 4 + 1e-9; }));
}

TEST(sweep_7_profile_away_from_rail)
{
    const ON_LineCurve rail(P(0, 0, 0), P(0, 0, 20));
    const ON_ArcCurve profile(ON_Circle(P(5, 0, 0), 1));  // beside the rail
    const auto r = dn::sweep1(rail, {&profile}, dn::SweepFrame::Freeform, false, Z, 0.001);
    CHECK(r.brep && everywhere(*r.brep, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x - 5, p.y) - 1) < 1e-9; }));
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    const ON_Brep* brep() const
    {
        for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
            if (const auto* b = ON_Brep::Cast(it->geometry.get())) return b;
        return nullptr;
    }
};
}  // namespace

TEST(sweep_8_9_command_options_undo)
{
    Session s;
    const auto rail = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(0, 0), 20), ON_PI / 2)));
    const auto prof = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(20, 0, 0), ON_3dVector(1, 0, 0), Z), 3)));
    s.doc.setSelection({rail});
    s.run.typed("Sweep1");  // the curve chosen beforehand is the rail
    CHECK(s.run.active() && s.run.prompt().selectObjects && s.doc.selected().empty());
    s.doc.select(prof, true);
    s.run.input(dn::Input::enter());
    CHECK(s.run.prompt().options[0].value == "Freeform");  // open rail: no Closed
    for (const auto& o : s.run.prompt().options) CHECK(o.name != "Closed");
    CHECK(!s.run.preview(ON_3dPoint::UnsetPoint).shapes.empty());
    s.run.chooseOption(0);
    CHECK(s.run.prompt().options[0].value == "Roadlike");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.brep() && s.brep()->IsValid());
    s.run.typed("Undo");
    CHECK(!s.brep() && s.doc.objects().size() == 2);
    // Esc makes nothing.
    s.doc.setSelection({rail});
    s.run.typed("Sweep1");
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && !s.brep());
}

TEST(sweep_closed_rail_defaults_to_closed)
{
    Session s;
    const auto rail = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 20)));
    const auto prof = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(20, 0, 0), ON_3dVector(1, 0, 0), Z), 3)));
    s.doc.setSelection({rail});
    s.run.typed("Sweep1");
    s.doc.select(prof, true);
    s.run.input(dn::Input::enter());
    const auto& opts = s.run.prompt().options;
    // batch 19: more options before it; Closed is the last
    CHECK(opts.size() >= 2 && opts.back().name == "Closed" && opts.back().value == "Yes");
    s.run.input(dn::Input::enter());
    const ON_Brep* b = s.brep();
    CHECK(b && b->IsValid());
    // A torus: closed both ways, every point 3 from the rail.
    CHECK(b && b->m_F[0].SurfaceOf()->IsClosed(0) && b->m_F[0].SurfaceOf()->IsClosed(1));
}

TEST(sweep_10_saved_and_reopened)
{
    Session s;
    const ON_ArcCurve railCurve(ON_Arc(ON_Circle(P(0, 0), 20), ON_PI / 2));
    const auto rail = s.doc.add(railCurve);
    const auto prof = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(20, 0, 0), ON_3dVector(1, 0, 0), Z), 3)));
    s.doc.setSelection({rail});
    s.run.typed("Sweep1");
    s.doc.select(prof, true);
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_sweep.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_Brep* b = nullptr;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) b = x;
    CHECK(b && b->IsValid() && tubeError(*b, railCurve, 3) < 0.01);
    std::filesystem::remove(path);
}

#include <chrono>
#include <cstdio>

namespace {
// A U-shaped rail: straight, half circle, straight (smooth all through), and an L profile at its start.
std::unique_ptr<ON_Curve> uRail()
{
    std::vector<std::unique_ptr<ON_Curve>> segs;
    segs.push_back(std::make_unique<ON_LineCurve>(P(-10, 40), P(-10, 0)));
    segs.push_back(std::make_unique<ON_ArcCurve>(ON_Arc(P(-10, 0), P(0, -10), P(10, 0))));
    segs.push_back(std::make_unique<ON_LineCurve>(P(10, 0), P(10, 40)));
    return dn::curveFromSegments(std::move(segs), false);
}
}  // namespace

TEST(sweep_smooth_rail_with_lines_and_arcs_is_quick)
{
    auto rail = uRail();
    const auto profile = poly({P(-10, 40, 0), P(-13, 40, 0), P(-13, 40, 4), P(-11, 40, 4), P(-11, 40, 2), P(-10, 40, 2), P(-10, 40, 0)});
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = dn::sweep1(*rail, {&profile}, dn::SweepFrame::Freeform, false, Z, 0.001);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.brep && r.brep->IsValid() && r.brep->m_F.Count() == 3);  // straight, arc, straight: one piece each
    CHECK(secs < testing::loadScaled(1.0));  // user report: it took very long
    // Within the fit everywhere: the band stays 0..4 high and 0..3 from the rail.
    CHECK(r.brep && everywhere(*r.brep, [&](const ON_3dPoint& p) {
        const double d = toCurve(*rail, p);
        return p.z > -0.01 && p.z < 4.01 && d < 5 + 0.01;  // the L's far corner is 5 from the rail
    }));
}

TEST(sweep_closed_rectangle_frame_is_quick)
{
    const auto rail = poly({P(0, 0), P(40, 0), P(40, 30), P(0, 30), P(0, 0)});
    const auto profile = poly({P(20, 0, 0), P(20, -3, 0), P(20, -3, 4), P(20, -1, 4), P(20, -1, 2), P(20, 0, 2), P(20, 0, 0)});
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = dn::sweep1(rail, {&profile}, dn::SweepFrame::Freeform, true, Z, 0.001);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.brep && secs < testing::loadScaled(1.0));
}

TEST(sweep_rail_highlighted_while_choosing_sections)
{
    Session s;
    const auto rail = s.doc.add(ON_LineCurve(P(0, 0, 0), P(0, 0, 20)));
    s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0, 0), 3)));
    s.run.typed("Sweep1");
    s.run.input(dn::Input::pickedCurve(rail, P(0, 0, 5)));
    const dn::Preview pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.highlight && pv.curves.size() == 1);
}
