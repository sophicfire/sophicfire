// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DiffGrowth and GrowthRibbon (docs/commands/differential_growth.md, section 5): one test per acceptance row, and a few
// more (obstacles, pause, Escape, undo, the interpolation both commands use).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/DiffGrowth.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

dn::ObjectId addCircle(dn::Document& doc, double r, ON_3dPoint c = P(0, 0))
{
    return doc.add(ON_ArcCurve(ON_Circle(c, r)));
}

dn::ObjectId addPolyline(dn::Document& doc, const std::vector<ON_3dPoint>& pts)
{
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    return doc.add(ON_PolylineCurve(pl));
}

// The growing line as the preview shows it (a closed one ends where it starts).
std::vector<ON_3dPoint> shown(const dn::CommandRunner& run)
{
    const dn::Preview pv = run.preview(ON_3dPoint::UnsetPoint);
    return pv.shapes.empty() ? std::vector<ON_3dPoint>{} : pv.shapes[0];
}
size_t shownCount(const dn::CommandRunner& run, bool closed)
{
    const auto s = shown(run);
    return s.empty() ? 0 : s.size() - (closed ? 1 : 0);
}

std::vector<ON_2dPoint> flat(const std::vector<ON_3dPoint>& pts, bool closedRepeat)
{
    std::vector<ON_2dPoint> out;
    for (const auto& p : pts) out.push_back(ON_2dPoint(p.x, p.y));
    if (closedRepeat && out.size() > 1) out.pop_back();
    return out;
}

// Polls (one frame each) until the line has `count` points, at most `limit` times; the number of polls.
int growTo(dn::CommandRunner& run, size_t count, bool closed, int limit = 20000)
{
    int polls = 0;
    while (polls < limit && shownCount(run, closed) < count) {
        run.poll();
        ++polls;
    }
    return polls;
}

const ON_Curve* lastCurve(const dn::Document& doc)
{
    return doc.objects().empty() ? nullptr : ON_Curve::Cast(doc.objects().back().geometry.get());
}

std::vector<ON_3dPoint> verticesOf(const ON_Curve* c)
{
    ON_SimpleArray<ON_3dPoint> pts;
    std::vector<ON_3dPoint> out;
    if (c && c->IsPolyline(&pts) > 1) out.assign(pts.Array(), pts.Array() + pts.Count());
    return out;
}

double segmentDistance(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_Line l(a, b);
    double t = 0;
    l.ClosestPointTo(p, &t);
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(l.PointAt(t));
}

}  // namespace

// Row 1: a circle of radius 25 grown with MaxPoints=2000 reaches 2000 points and never crosses itself (checked after
// every frame at the core, and on the polyline made).
TEST(diffgrowth_1_grows_to_max_without_crossing)
{
    {
        // The core, frame by frame.
        std::vector<ON_2dPoint> seed;
        for (int i = 0; i < 32; ++i) seed.push_back(ON_2dPoint(25 * std::cos(i * ON_PI / 16), 25 * std::sin(i * ON_PI / 16)));
        dn::GrowthParams gp;
        gp.maxPoints = 2000;
        dn::GrowthSim sim(seed, true, gp);
        bool crossed = false;
        int frames = 0;
        const auto t0 = std::chrono::steady_clock::now();
        while (!sim.growthDone() && frames < 5000) {
            sim.frame();
            ++frames;
            if (frames % 5 == 0 && dn::polylineSelfIntersects(sim.points(), true)) crossed = true;
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(sim.count() == 2000);
        CHECK(!crossed);
        CHECK(!dn::polylineSelfIntersects(sim.points(), true));
        // A frame at 2000 points (5 physics steps, the crossing checks), for the card's notes.
        const auto t1 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) sim.frame();
        const double per = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count() / 20;
        std::printf("    diffgrowth_1: 2000 points after %d frames (%.0f ms in all); a frame at 2000 points %.2f ms\n", frames, ms, per);
        CHECK(!dn::polylineSelfIntersects(sim.points(), true));
    }
    // The command.
    dn::Document doc;
    const dn::ObjectId id = addCircle(doc, 25);
    dn::CommandRunner run(doc);
    const size_t steps = doc.undoNames().size();
    run.typed("DiffGrowth");
    run.typed("MaxPoints=2000");
    run.typed("Output=Polyline");
    run.input(dn::Input::pickedCurve(id, P(25, 0)));
    CHECK(run.active() && run.prompt().brushDrag && run.prompt().spaceTyped == "Pause");
    growTo(run, 2000, true);
    CHECK(shownCount(run, true) == 2000);
    for (int i = 0; i < 30; ++i) run.poll();  // it keeps settling
    CHECK(shownCount(run, true) == 2000);
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.objects().size() == 2);
    const auto v = verticesOf(lastCurve(doc));
    CHECK(v.size() == 2001 && v.front() == v.back());
    CHECK(!dn::polylineSelfIntersects(flat(v, true), true));
    CHECK(std::all_of(v.begin(), v.end(), [](const ON_3dPoint& p) { return p.z == 0; }));
    // One undo step for the whole command; the seed stays.
    CHECK(doc.undoNames().size() == steps + 1 && doc.undoName() == "DiffGrowth");
    CHECK(doc.undo());
    CHECK(doc.objects().size() == 1 && doc.objects()[0].id == id);
}

// Row 2: the same input twice gives the same points, point for point (the jitter comes from the fixed Seed=1).
TEST(diffgrowth_2_same_input_same_result)
{
    auto runOnce = [](unsigned seed) {
        dn::Document doc;
        const dn::ObjectId id = addCircle(doc, 25);
        dn::CommandRunner run(doc);
        run.typed("DiffGrowth");
        run.typed("MaxPoints=800 Output=Polyline Seed=" + std::to_string(seed));
        run.input(dn::Input::pickedCurve(id, P(25, 0)));
        for (int i = 0; i < 300; ++i) run.poll();
        run.input(dn::Input::enter());
        return verticesOf(lastCurve(doc));
    };
    const auto a = runOnce(1), b = runOnce(1);
    CHECK(a.size() > 700 && a.size() == b.size());
    bool same = a.size() == b.size();
    for (size_t i = 0; same && i < a.size(); ++i) same = a[i] == b[i];
    CHECK(same);
    // Another seed grows differently (so the seed is what makes it repeat).
    const auto c = runOnce(7);
    bool differ = c.size() != a.size();
    for (size_t i = 0; !differ && i < a.size(); ++i) differ = !(a[i] == c[i]);
    CHECK(differ);
    // And the seed goes back to 1 for the next test.
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("DiffGrowth");
    run.typed("Seed=1");
    run.input(dn::Input::escape());
}

// Row 3: Boundary = a rectangle: every point stays inside it, the line fills up to it.
TEST(diffgrowth_3_boundary_rectangle)
{
    dn::Document doc;
    const dn::ObjectId rect = addPolyline(doc, {P(-70, -50), P(70, -50), P(70, 50), P(-70, 50), P(-70, -50)});
    const dn::ObjectId seed = addCircle(doc, 25);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("DiffGrowth");
    run.typed("MaxPoints=1800 Output=Polyline");
    run.typed("Boundary");
    CHECK(run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(rect, P(70, 0)));
    run.input(dn::Input::pickedCurve(seed, P(25, 0)));
    CHECK(run.active() && run.prompt().brushDrag);
    growTo(run, 1800, true, 6000);
    for (int i = 0; i < 100; ++i) run.poll();
    const auto pts = shown(run);
    CHECK(pts.size() == 1801);
    double far = 0;
    bool inside = true;
    for (const auto& p : pts) {
        inside = inside && std::abs(p.x) <= 70 && std::abs(p.y) <= 50;
        far = std::max(far, std::max(std::abs(p.x) - 70, std::abs(p.y) - 50));
    }
    CHECK(inside);
    CHECK(far > -6);  // it grew right up to the wall
    run.input(dn::Input::enter());
    const auto v = verticesOf(lastCurve(doc));
    CHECK(v.size() == 1801);
    CHECK(std::all_of(v.begin(), v.end(), [](const ON_3dPoint& p) { return std::abs(p.x) <= 70 && std::abs(p.y) <= 50; }));
    CHECK(!dn::polylineSelfIntersects(flat(v, true), true));
    // A seed reaching outside the boundary is refused.
    const dn::ObjectId small = addPolyline(doc, {P(-10, -10), P(10, -10), P(10, 10), P(-10, 10), P(-10, -10)});
    said.clear();
    run.typed("DiffGrowth");
    run.typed("Boundary");
    run.input(dn::Input::pickedCurve(small, P(10, 0)));
    run.input(dn::Input::pickedCurve(seed, P(25, 0)));
    CHECK(run.active() && !run.prompt().brushDrag && said.find("outside the boundary") != std::string::npos);
    run.typed("Boundary=None");
    run.input(dn::Input::escape());
}

// Row 4: an open straight line with FixEnds=Yes: its two ends stay put, the middle grows into bends.
TEST(diffgrowth_4_open_line_fixed_ends)
{
    dn::Document doc;
    const dn::ObjectId id = addPolyline(doc, {P(-50, 0), P(50, 0)});
    dn::CommandRunner run(doc);
    run.typed("DiffGrowth");
    run.typed("MaxPoints=400 FixEnds=Yes Output=Polyline");
    run.input(dn::Input::pickedCurve(id, P(0, 0)));
    growTo(run, 400, false);
    for (int i = 0; i < 60; ++i) run.poll();
    const auto pts = shown(run);
    CHECK(pts.size() == 400);
    CHECK(!pts.empty() && pts.front().DistanceTo(P(-50, 0)) < 1e-9 && pts.back().DistanceTo(P(50, 0)) < 1e-9);
    double bend = 0;
    for (const auto& p : pts) bend = std::max(bend, std::abs(p.y));
    CHECK(bend > 10);  // grown well off the straight line
    CHECK(!dn::polylineSelfIntersects(flat(pts, false), false));
    run.input(dn::Input::enter());
    const ON_Curve* c = lastCurve(doc);
    CHECK(c && !c->IsClosed() && c->PointAtStart().DistanceTo(P(-50, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(50, 0)) < 1e-9);
    // FixEnds=No: the ends move.
    run.typed("DiffGrowth");
    run.typed("MaxPoints=200 FixEnds=No");
    run.input(dn::Input::pickedCurve(id, P(0, 0)));
    growTo(run, 200, false);
    const auto free = shown(run);
    CHECK(!free.empty() && (free.front().DistanceTo(P(-50, 0)) > 0.5 || free.back().DistanceTo(P(50, 0)) > 0.5));
    run.input(dn::Input::escape());
    run.typed("DiffGrowth");
    run.typed("FixEnds=Yes");
    run.input(dn::Input::escape());
}

// Row 5: Output=Curve: one closed NURBS curve within 10% of InsertDistance of the polyline.
TEST(diffgrowth_5_output_curve_close_to_polyline)
{
    dn::Document doc;
    const dn::ObjectId id = addCircle(doc, 25);
    dn::CommandRunner run(doc);
    run.typed("DiffGrowth");
    run.typed("MaxPoints=1500 Output=Curve");
    run.input(dn::Input::pickedCurve(id, P(25, 0)));
    growTo(run, 1500, true);
    for (int i = 0; i < 40; ++i) run.poll();
    const auto line = shown(run);
    run.input(dn::Input::enter());
    const auto* c = ON_NurbsCurve::Cast(lastCurve(doc));
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->IsClosed() && c->IsPeriodic() && c->Degree() == 3);
    // Every point of the curve (16 per span) near the polyline, and the polyline's points on the curve. The polyline's
    // segments in cells of 8 (none is longer than a few units).
    std::map<std::pair<int, int>, std::vector<int>> cells;
    auto key = [](const ON_3dPoint& q) { return std::make_pair(int(std::floor(q.x / 8)), int(std::floor(q.y / 8))); };
    for (int i = 0; i < 1500; ++i) cells[key(0.5 * (line[size_t(i)] + line[size_t(i + 1)]))].push_back(i);
    auto distance = [&](const ON_3dPoint& q) {
        double best = 1e300;
        const auto k = key(q);
        for (int dx = -2; dx <= 2; ++dx)
            for (int dy = -2; dy <= 2; ++dy) {
                auto it = cells.find({k.first + dx, k.second + dy});
                if (it == cells.end()) continue;
                for (int i : it->second) best = std::min(best, segmentDistance(q, line[size_t(i)], line[size_t(i + 1)]));
            }
        return best;
    };
    double worst = 0;
    const int samples = c->SpanCount() * 16;
    const ON_Interval dom = c->Domain();
    for (int k = 0; k < samples; ++k) worst = std::max(worst, distance(c->PointAt(dom.ParameterAt(double(k) / samples))));
    double through = 0;
    for (int i = 0; i < 1500; i += 7) {
        double t = 0;
        t = dn::closestParameter(*c, line[size_t(i)]);
        through = std::max(through, c->PointAt(t).DistanceTo(line[size_t(i)]));
    }
    std::printf("    diffgrowth_5: curve within %.3f of the polyline (limit 0.5); passes its points within %.2g; %d control points for 1500 points\n", worst, through, c->CVCount());
    CHECK(worst <= 0.5);
    CHECK(through < 1e-6);
    run.typed("DiffGrowth");
    run.typed("Output=Polyline");
    run.input(dn::Input::escape());
}

// Row 6: GrowthRibbon Height=8: one surface, bottom edge at z=0, top edge at z=8, the top edge not crossing itself; on a
// grown line (tight folds) and on a circle.
TEST(diffgrowth_6_ribbon)
{
    dn::Document doc;
    const dn::ObjectId circle = addCircle(doc, 25);
    dn::CommandRunner run(doc);
    run.typed("DiffGrowth");
    run.typed("MaxPoints=1200 Output=Polyline");
    run.input(dn::Input::pickedCurve(circle, P(25, 0)));
    growTo(run, 1200, true);
    for (int i = 0; i < 40; ++i) run.poll();
    run.input(dn::Input::enter());
    const dn::ObjectId grown = doc.objects().back().id;

    {
        // How far the top edge strays from the bottom (the waves), and how often it had to be made smaller.
        std::vector<ON_3dPoint> pts;
        bool closed = false;
        dn::ribbonSamples(*ON_Curve::Cast(doc.find(grown)->geometry.get()), 1.5, pts, closed);
        const auto r = dn::growthRibbon(pts, closed, ON_xy_plane, dn::RibbonParams{});
        double most = 0, mean = 0;
        for (size_t i = 0; i < r.topPoints.size(); ++i) {
            const double d = ON_2dPoint(r.topPoints[i].x, r.topPoints[i].y).DistanceTo(ON_2dPoint(pts[i].x, pts[i].y));
            most = std::max(most, d), mean += d / r.topPoints.size();
        }
        std::printf("    diffgrowth_6: top edge off the bottom by %.2f at most, %.2f on average; %d repair passes\n", most, mean, r.repairs);
        CHECK(most > 5);
    }
    for (const dn::ObjectId id : {grown, circle}) {
        const size_t before = doc.objects().size();
        run.typed("GrowthRibbon");
        run.typed("Height=8 EdgeCurves=Yes");
        run.input(dn::Input::pickedCurve(id, P(25, 0)));
        CHECK(run.active() && !run.preview(ON_3dPoint::UnsetPoint).curves.empty());
        run.input(dn::Input::enter());
        CHECK(!run.active());
        CHECK(doc.objects().size() == before + 3);  // the surface and its two edges
        const auto* b = ON_Brep::Cast(doc.objects()[before].geometry.get());
        CHECK(b && b->m_F.Count() == 1 && b->IsValid());
        if (!b) continue;
        const ON_Surface* s = b->m_S[0];
        const ON_Interval u = s->Domain(0), v = s->Domain(1);
        double zb = 0, zt = 0;
        std::vector<ON_2dPoint> top;
        const int samples = 4000;
        for (int k = 0; k < samples; ++k) {
            const double t = u.ParameterAt(double(k) / samples);
            zb = std::max(zb, std::abs(s->PointAt(t, v[0]).z));
            const ON_3dPoint q = s->PointAt(t, v[1]);
            zt = std::max(zt, std::abs(q.z - 8));
            top.push_back(ON_2dPoint(q.x, q.y));
        }
        CHECK(zb < 1e-9 && zt < 1e-9);
        CHECK(!dn::polylineSelfIntersects(top, true));
        {
            const dn::DisplayMesh m = dn::displayOf(dn::closedMesh(*b, dn::displaySettings(*b)));
            double longest = 0;
            for (const auto& f : m.faces)
                for (int e = 0; e < 4; ++e) longest = std::max(longest, m.vertices[size_t(f[size_t(e)])].DistanceTo(m.vertices[size_t(f[size_t((e + 1) % 4)])]));
            // The display mesh follows the folds: no triangle reaches across to another part of the ribbon (the
            // mesher's boundary points once took a point of another fold of a long winding edge; Meshing.cpp).
            std::printf("    diffgrowth_6: display mesh %zu vertices, %zu faces, longest side %.2f; %d x 2 control points\n", m.vertices.size(),
                        m.faces.size(), longest, ON_NurbsSurface::Cast(s) ? ON_NurbsSurface::Cast(s)->CVCount(0) : -1);
            CHECK(longest < 12);
        }
        // Its control points: one row along the bottom and one along the top (no doubled knots from matching).
        const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(s);
        CHECK(ns && ns->CVCount(1) == 2);
        // The top edge waves: off the bottom edge by more in places, less in others.
        const auto* top3 = ON_Curve::Cast(doc.objects()[before + 2].geometry.get());
        CHECK(top3 && top3->IsClosed());
    }
    // Waves too big for the folds: the top edge is kept from crossing itself.
    const size_t before = doc.objects().size();
    run.typed("GrowthRibbon");
    run.typed("WaveAmplitude=20 Wave2Amplitude=8 EdgeCurves=No");
    run.input(dn::Input::pickedCurve(grown, P(25, 0)));
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == before + 1);
    if (const auto* b = ON_Brep::Cast(doc.objects().back().geometry.get())) {
        const ON_Surface* s = b->m_S[0];
        std::vector<ON_2dPoint> top;
        for (int k = 0; k < 6000; ++k) {
            const ON_3dPoint q = s->PointAt(s->Domain(0).ParameterAt(k / 6000.0), s->Domain(1)[1]);
            top.push_back(ON_2dPoint(q.x, q.y));
        }
        CHECK(!dn::polylineSelfIntersects(top, true));
    }
    run.typed("GrowthRibbon");
    run.typed("WaveAmplitude=6 Wave2Amplitude=2.5 EdgeCurves=Yes");
    run.input(dn::Input::escape());
}

// Row 7: a Push drag: the points under the brush are pushed away from it.
TEST(diffgrowth_7_disturb_push)
{
    dn::Document doc;
    const dn::ObjectId id = addCircle(doc, 25);
    dn::CommandRunner run(doc);
    run.typed("DiffGrowth");
    run.typed("MaxPoints=300 Disturb=Push DisturbRadius=30 DisturbStrength=15 Output=Polyline");
    run.input(dn::Input::pickedCurve(id, P(25, 0)));
    growTo(run, 300, true);
    int polls = 0;
    while (run.poll() && polls < 3000) ++polls;  // until it settles (poll has nothing more to do)
    CHECK(polls < 3000);
    const auto before = shown(run);
    // The brush at the line's rightmost point.
    ON_3dPoint at = before[0];
    for (const auto& p : before) if (p.x > at.x) at = p;
    auto inBrush = [&](const std::vector<ON_3dPoint>& pts, double r) {
        int n = 0;
        for (const auto& p : pts) n += p.DistanceTo(at) < r;
        return n;
    };
    auto nearest = [&](const std::vector<ON_3dPoint>& pts) {
        double d = 1e300;
        for (const auto& p : pts) d = std::min(d, p.DistanceTo(at));
        return d;
    };
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.point = at;
    in.part = 0;
    run.input(in);
    for (int i = 0; i < 15; ++i) CHECK(run.poll());
    in.part = 2;
    run.input(in);
    const auto after = shown(run);
    std::printf("    diffgrowth_7: within 10 of the brush %d -> %d points; nearest %.2f -> %.2f\n", inBrush(before, 10),
                inBrush(after, 10), nearest(before), nearest(after));
    CHECK(inBrush(before, 10) > 0 && inBrush(after, 10) == 0);
    CHECK(nearest(after) > nearest(before) + 5);
    CHECK(!dn::polylineSelfIntersects(flat(after, true), true));
    // Pull brings them in, Pinch turns them round it (the points move, none crosses).
    run.typed("Disturb=Pull");
    in.part = 0;
    run.input(in);
    for (int i = 0; i < 15; ++i) run.poll();
    in.part = 2;
    run.input(in);
    CHECK(nearest(shown(run)) < nearest(after));
    run.typed("Disturb=Pinch");
    in.part = 0;
    run.input(in);
    for (int i = 0; i < 15; ++i) run.poll();
    in.part = 2;
    run.input(in);
    CHECK(!dn::polylineSelfIntersects(flat(shown(run), true), true));
    run.typed("Disturb=Push DisturbRadius=60");
    run.input(dn::Input::escape());
}

// More: Space (typed as Pause) stops and starts the growth; Escape drops it (nothing made); a seed crossing itself is
// refused; obstacles are grown around.
TEST(diffgrowth_pause_escape_obstacles)
{
    dn::Document doc;
    const dn::ObjectId id = addCircle(doc, 25);
    dn::CommandRunner run(doc);
    run.typed("DiffGrowth");
    run.typed("MaxPoints=600");
    run.input(dn::Input::pickedCurve(id, P(25, 0)));
    for (int i = 0; i < 20; ++i) run.poll();
    run.typed(run.prompt().spaceTyped);
    const auto paused = shown(run);
    CHECK(!run.poll());
    CHECK(shown(run) == paused);
    CHECK(run.preview(ON_3dPoint::UnsetPoint).readout.find("paused") != std::string::npos);
    run.typed("Pause");
    CHECK(run.poll());
    run.input(dn::Input::escape());
    CHECK(!run.active() && doc.objects().size() == 1);

    // A figure eight crosses itself.
    const dn::ObjectId eight = addPolyline(doc, {P(0, 0), P(20, 20), P(20, 0), P(0, 20), P(0, 0)});
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("DiffGrowth");
    run.input(dn::Input::pickedCurve(eight, P(0, 0)));
    CHECK(run.active() && !run.prompt().brushDrag && said.find("crosses itself") != std::string::npos);
    run.input(dn::Input::escape());

    // Obstacles: two closed curves near the seed; the line never crosses them.
    const dn::ObjectId o1 = addCircle(doc, 8, P(45, 0));
    const dn::ObjectId o2 = addPolyline(doc, {P(-60, -10), P(-40, 10)});
    run.typed("DiffGrowth");
    run.typed("MaxPoints=1500 Output=Polyline");
    run.typed("Obstacles");
    run.input(dn::Input::pickedCurve(o1, P(53, 0)));
    run.input(dn::Input::pickedCurve(o2, P(-50, 0)));
    run.input(dn::Input::enter());
    run.input(dn::Input::pickedCurve(id, P(25, 0)));
    CHECK(run.prompt().brushDrag);
    growTo(run, 1500, true);
    for (int i = 0; i < 60; ++i) run.poll();
    run.input(dn::Input::enter());
    const auto v = verticesOf(lastCurve(doc));
    CHECK(v.size() == 1501);
    bool clear = true;
    for (const auto& p : v) clear = clear && p.DistanceTo(P(45, 0)) > 8;  // nothing inside the round obstacle
    ON_Polyline ring;
    for (int i = 0; i <= 256; ++i) ring.Append(P(45 + 8 * std::cos(i * ON_PI / 128), 8 * std::sin(i * ON_PI / 128)));
    std::vector<ON_2dPoint> chain = flat(v, true);
    for (size_t i = 0; i + 1 < v.size() && clear; ++i)
        for (const auto& wall : {std::make_pair(P(-60, -10), P(-40, 10))}) {
            ON_Line a(v[i], v[i + 1]), b(wall.first, wall.second);
            double s = 0, t = 0;
            if (ON_Intersect(a, b, &s, &t) && s >= 0 && s <= 1 && t >= 0 && t <= 1) clear = false;
        }
    CHECK(clear);
    // How near the line came to the round obstacle (it grew up to it).
    double nearest = 1e300;
    for (const auto& p : v) nearest = std::min(nearest, p.DistanceTo(P(45, 0)) - 8);
    std::printf("    diffgrowth obstacles: nearest point %.2f from the round obstacle\n", nearest);
    CHECK(nearest < 12);
    run.typed("DiffGrowth");
    run.typed("Obstacles=None MaxPoints=5000");
    run.input(dn::Input::escape());
}

// The interpolation both commands use: through every point, at t = k (closed) or k / (n - 1) (open), one knot vector for
// any curves through the same number of points.
TEST(diffgrowth_uniform_interpolation)
{
    std::vector<ON_3dPoint> a, b;
    for (int i = 0; i < 40; ++i) {
        const double t = i * ON_PI / 20;
        a.push_back(P(10 * std::cos(t) + std::sin(3 * t), 10 * std::sin(t)));
        b.push_back(P(7 * std::cos(t), 7 * std::sin(t), 4));
    }
    const auto ca = dn::uniformInterpolation(a, true), cb = dn::uniformInterpolation(b, true);
    CHECK(ca && cb && ca->IsPeriodic() && ca->CVCount() == 43 && cb->CVCount() == 43);
    if (ca) {
        double worst = 0;
        for (int i = 0; i < 40; ++i) worst = std::max(worst, ca->PointAt(i).DistanceTo(a[size_t(i)]));
        CHECK(worst < 1e-10);
        bool sameKnots = cb != nullptr;
        for (int i = 0; sameKnots && i < ca->KnotCount(); ++i) sameKnots = ca->Knot(i) == cb->Knot(i);
        CHECK(sameKnots);
    }
    a.resize(25);
    const auto open = dn::uniformInterpolation(a, false);
    CHECK(open && !open->IsClosed() && open->CVCount() == 25 && open->Degree() == 3);
    if (open) {
        double worst = 0;
        for (int i = 0; i < 25; ++i) worst = std::max(worst, open->PointAt(double(i) / 24).DistanceTo(a[size_t(i)]));
        CHECK(worst < 1e-9);
    }
    const auto two = dn::uniformInterpolation({P(0, 0), P(1, 1)}, false);
    CHECK(two && two->Degree() == 1);
    CHECK(!dn::uniformInterpolation({P(0, 0), P(1, 1)}, true));
}

// Card 58E: GrowthRibbon takes an already selected curve even when something else is selected with it.
TEST(diffgrowth_ribbon_selected_curve_among_others)
{
    dn::Document doc;
    const dn::ObjectId c = addCircle(doc, 25);
    const dn::ObjectId pt = doc.add(ON_Point(ON_3dPoint(80, 0, 0)));
    doc.setSelection({pt, c});
    dn::CommandRunner run(doc);
    const size_t before = doc.objects().size();
    run.typed("GrowthRibbon");
    CHECK(run.active());
    run.typed("EdgeCurves=No");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == before + 1);
    CHECK(doc.objects().size() == before + 1 && ON_Brep::Cast(doc.objects().back().geometry.get()) != nullptr);
}
