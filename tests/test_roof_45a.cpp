// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45A (docs/commands/procedural_architecture.md): the weighted straight skeleton, roofs, mitred offsets and the
// middle lines. The skeleton is checked by what must hold for any polygon: the faces cover the polygon exactly (their
// areas add up to its area, none negative), every node of a face lies on its edge's moving line at its time (so the
// lifted faces are planes at their pitch), every edge has a face. Roofs: closed, the volumes the formulas give, Boolean
// with a wall.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

#include "core/Boolean.h"
#include "core/SolidOrientation.h"
#include "core/arch/Roof.h"
#include "core/arch/StraightSkeleton.h"
#include "testing.h"
#include "timing.h"

using namespace dn::arch;
using skel::Loop;

namespace {

std::vector<ON_2dPoint> pts(std::initializer_list<std::pair<double, double>> l)
{
    std::vector<ON_2dPoint> v;
    for (const auto& p : l) v.push_back(ON_2dPoint(p.first, p.second));
    return v;
}

Loop loop(std::initializer_list<std::pair<double, double>> l, std::vector<double> speeds = {})
{
    Loop L;
    L.pts = pts(l);
    L.speeds = std::move(speeds);
    return L;
}

Loop rect(double x0, double y0, double x1, double y1)
{
    return loop({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}});
}

struct Checked {
    bool ok = false;
    skel::Result r;
};

// The invariants. `quiet`: print only when they fail.
Checked checkSkeleton(const char* name, const std::vector<Loop>& loops, double maxTime = 0, bool quiet = false)
{
    Checked c;
    skel::Options o;
    if (maxTime > 0) o.maxTime = maxTime;
    c.r = skel::compute(loops, o);
    const skel::Result& r = c.r;
    if (!r.ok) {
        std::printf("    %s: %s\n", name, r.why.c_str());
        return c;
    }
    double area = 0, scale = 0;
    const auto depth = skel::nestingDepth(loops);
    for (size_t i = 0; i < loops.size(); ++i) {
        area += (depth[i] % 2 ? -1 : 1) * std::fabs(skel::signedArea(loops[i].pts));
        for (const auto& p : loops[i].pts) scale = std::max(scale, std::max(std::fabs(p.x), std::fabs(p.y)));
    }
    double sum = 0, minA = 1e300, planeErr = 0;
    std::vector<int> count(r.lines.size(), 0);
    for (const auto& f : r.faces) {
        std::vector<ON_2dPoint> p;
        const skel::Line& l = r.lines[size_t(f.line)];
        for (int n : f.nodes) {
            const auto& N = r.nodes[size_t(n)];
            p.push_back(N.p);
            planeErr = std::max(planeErr, std::fabs(l.n * ON_2dVector(N.p) - (l.c + l.speed * N.t)));
        }
        const double a = skel::signedArea(p);
        sum += a;
        minA = std::min(minA, a);
        ++count[size_t(f.line)];
    }
    for (const auto& t : r.top) {
        std::vector<ON_2dPoint> p;
        for (int n : t) p.push_back(r.nodes[size_t(n)].p);
        sum += skel::signedArea(p);
    }
    int missing = 0;
    for (size_t i = 0; i < r.lines.size(); ++i)
        if (count[i] == 0 && !r.lines[i].sources.empty()) ++missing;
    const double err = std::fabs(sum - area) / std::max(area, 1e-300);
    c.ok = err < 1e-7 && minA > -1e-9 * area && planeErr < 1e-8 * std::max(1.0, scale) && missing == 0;
    if (!c.ok || !quiet)
        std::printf("    %s: %s faces %zu events %d area %.6g err %.2g min face %.3g plane %.2g missing %d\n", name, c.ok ? "ok" : "BAD", r.faces.size(), r.events, area,
                    err, minA, planeErr, missing);
    return c;
}

double nodeHeight(const skel::Result& r)
{
    double h = 0;
    for (const auto& n : r.nodes) h = std::max(h, n.t);
    return h;
}

Loop lPlan() { return loop({{0, 0}, {20, 0}, {20, 8}, {8, 8}, {8, 20}, {0, 20}}); }

}  // namespace

TEST(skeleton_45a_shapes)
{
    {
        const auto c = checkSkeleton("square", {rect(0, 0, 10, 10)});
        CHECK(c.ok);
        CHECK(std::fabs(nodeHeight(c.r) - 5) < 1e-12);
        CHECK(c.r.faces.size() == 4);
    }
    {
        // A rectangle: one ridge 10 long at height 5, four faces.
        const auto c = checkSkeleton("rectangle", {rect(0, 0, 20, 10)});
        CHECK(c.ok);
        double ridge = 0;
        for (const auto& a : c.r.arcs)
            if (std::fabs(c.r.nodes[size_t(a.a)].t - 5) < 1e-9 && std::fabs(c.r.nodes[size_t(a.b)].t - 5) < 1e-9)
                ridge += c.r.nodes[size_t(a.a)].p.DistanceTo(c.r.nodes[size_t(a.b)].p);
        CHECK(std::fabs(ridge - 10) < 1e-9);
    }
    CHECK(checkSkeleton("L", {lPlan()}).ok);
    CHECK(checkSkeleton("courtyard", {rect(0, 0, 30, 30), rect(10, 10, 20, 20)}).ok);
    {
        // The hole given in the same direction as the outline: turned round by nesting.
        Loop h = rect(10, 10, 20, 20);
        CHECK(checkSkeleton("courtyard same sense", {rect(0, 0, 30, 30), h}).ok);
        Loop o = rect(0, 0, 30, 30);
        std::reverse(o.pts.begin(), o.pts.end());
        CHECK(checkSkeleton("outline clockwise", {o, h}).ok);
    }
    // Two reflex corners meeting at once (a vertex event) and many events at one time.
    CHECK(checkSkeleton("H", {loop({{0, 0}, {10, 0}, {10, 8}, {20, 8}, {20, 0}, {30, 0}, {30, 20}, {20, 20}, {20, 12}, {10, 12}, {10, 20}, {0, 20}})}).ok);
    CHECK(checkSkeleton("plus", {loop({{10, 0}, {20, 0}, {20, 10}, {30, 10}, {30, 20}, {20, 20}, {20, 30}, {10, 30}, {10, 20}, {0, 20}, {0, 10}, {10, 10}})}).ok);
    {
        Loop comb = loop({{0, 0}, {40, 0}});
        for (int i = 9; i >= 0; --i)
            for (const auto& p : pts({{i * 4.0 + 4, 10}, {i * 4.0 + 2, 10}, {i * 4.0 + 2, 4}, {i * 4.0, 4}})) comb.pts.push_back(p);
        CHECK(checkSkeleton("comb", {comb}).ok);
    }
    // A notch: a reflex corner splits the opposite edge.
    {
        const auto c = checkSkeleton("notch", {loop({{0, 0}, {20, 0}, {20, 10}, {11, 10}, {10, 2}, {9, 10}, {0, 10}})});
        CHECK(c.ok);
        CHECK(c.r.faces.size() == 7);
    }
    // Collinear points: one line, the same faces as without them.
    {
        const auto c = checkSkeleton("collinear", {loop({{0, 0}, {5, 0}, {10, 0}, {10, 5}, {10, 10}, {5, 10}, {0, 10}, {0, 5}})});
        CHECK(c.ok);
        CHECK(c.r.faces.size() == 4);
        CHECK(c.r.lines[0].sources.size() == 2);
    }
    // Parallel edges facing each other: a long corridor ends in a ridge, and two islands far apart stay apart.
    CHECK(checkSkeleton("corridor", {rect(0, 0, 100, 1)}).ok);
    CHECK(checkSkeleton("islands", {rect(0, 0, 10, 10), rect(20, 0, 30, 10)}).ok);
    // A very small and a very large plan (millimetres).
    CHECK(checkSkeleton("small", {loop({{0, 0}, {2e-3, 0}, {2e-3, 1e-3}, {1e-3, 1e-3}, {1e-3, 2e-3}, {0, 2e-3}})}).ok);
    CHECK(checkSkeleton("large", {loop({{0, 0}, {20000, 0}, {20000, 8000}, {8000, 8000}, {8000, 20000}, {0, 20000}})}).ok);
}

TEST(skeleton_45a_weights)
{
    // Gable ends (speed 0): the ridge runs the whole length; the end faces stand upright.
    {
        Loop g = rect(0, 0, 20, 10);
        g.speeds = {1, 0, 1, 0};
        const auto c = checkSkeleton("gable", {g});
        CHECK(c.ok);
        double ridge = 0;
        for (const auto& a : c.r.arcs)
            if (std::fabs(c.r.nodes[size_t(a.a)].t - 5) < 1e-9 && std::fabs(c.r.nodes[size_t(a.b)].t - 5) < 1e-9)
                ridge += c.r.nodes[size_t(a.a)].p.DistanceTo(c.r.nodes[size_t(a.b)].p);
        CHECK(std::fabs(ridge - 20) < 1e-9);
    }
    // Steeper on one side: the ridge moves toward the steep side (time = height, a speed is distance per height).
    {
        Loop w = rect(0, 0, 20, 10);
        w.speeds = {1, 1, 3, 1};  // the top edge moves 3 per unit of height
        const auto c = checkSkeleton("uneven", {w});
        CHECK(c.ok);
        CHECK(std::fabs(nodeHeight(c.r) - 2.5) < 1e-9);  // 10 = 1 * h + 3 * h
    }
    // Collinear edges of different speeds: a short upright wall between them, still exact.
    CHECK(checkSkeleton("collinear weighted", {loop({{0, 0}, {5, 0}, {10, 0}, {10, 5}, {10, 10}, {5, 10}, {0, 10}, {0, 5}}, {1, 2, 1, 1, 1, 1, 1, 1})}).ok);
    CHECK(checkSkeleton("collinear weighted 2", {loop({{0, 0}, {10, 0}, {20, 0}, {20, 10}, {0, 10}}, {0.5, 2, 1, 1, 1})}).ok);
    // L with gable ends.
    CHECK(checkSkeleton("L gables", {loop({{0, 0}, {20, 0}, {20, 8}, {8, 8}, {8, 20}, {0, 20}}, {1.7, 0, 1.7, 1.7, 0, 1.7})}).ok);
    // Stopped at a height: the faces and the flat top together cover the plan.
    {
        const auto c = checkSkeleton("L stopped", {lPlan()}, 2);
        CHECK(c.ok);
        CHECK(c.r.top.size() == 1);
    }
    // Everything at speed 0 never closes: an error, not a hang.
    {
        Loop z = rect(0, 0, 1, 1);
        z.speeds = {0, 0, 0, 0};
        const auto r = skel::compute({z});
        CHECK(!r.ok);
    }
}

TEST(skeleton_45a_random)
{
    std::mt19937 rng(45);
    std::uniform_real_distribution<double> U(0, 1);
    int bad = 0, runs = 0;
    for (int k = 0; k < 400; ++k) {
        // Star-shaped polygons, plain and weighted (some edges upright).
        Loop l;
        const int m = 3 + int(U(rng) * 60);
        for (int i = 0; i < m; ++i) {
            const double a = 2 * ON_PI * (i + 0.8 * U(rng)) / m, r = 3 + 10 * U(rng);
            l.pts.push_back(ON_2dPoint(r * std::cos(a), r * std::sin(a)));
        }
        ++runs;
        bad += !checkSkeleton("star", {l}, 0, true).ok;
        Loop w = l;
        bool moving = false;
        for (int i = 0; i < m; ++i) {
            w.speeds.push_back(U(rng) < 0.2 ? 0.0 : 0.3 + 2 * U(rng));
            moving |= w.speeds.back() > 0;
        }
        if (moving && m > 3) {
            ++runs;
            const auto c = checkSkeleton("weighted star", {w}, 0, true);
            // Upright edges can leave a pocket no moving edge reaches: that is reported, never wrong.
            if (c.r.ok) bad += !c.ok;
        }
        // Integer points: collinear edges and simultaneous events everywhere.
        Loop g;
        for (int i = 0; i < m; ++i) {
            const double a = 2 * ON_PI * (i + 0.8 * U(rng)) / m, r = 3 + 10 * U(rng);
            g.pts.push_back(ON_2dPoint(std::round(r * std::cos(a)), std::round(r * std::sin(a))));
        }
        if (std::fabs(skel::signedArea(g.pts)) > 1 && g.pts.size() >= 3) {
            // Rounding can make the loop touch itself; only simple loops count.
            bool simple = true;
            const size_t n = g.pts.size();
            for (size_t i = 0; i < n && simple; ++i)
                for (size_t j = i + 1; j < n; ++j) {
                    if (g.pts[i].DistanceTo(g.pts[j]) < 1e-9) simple = false;
                    if (j == i + 1 || (i == 0 && j == n - 1)) continue;
                    const ON_2dPoint a = g.pts[i], b = g.pts[(i + 1) % n], c = g.pts[j], d = g.pts[(j + 1) % n];
                    auto side = [](const ON_2dPoint& p, const ON_2dPoint& q, const ON_2dPoint& r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
                    const double s1 = side(a, b, c), s2 = side(a, b, d), s3 = side(c, d, a), s4 = side(c, d, b);
                    if (((s1 >= 0 && s2 <= 0) || (s1 <= 0 && s2 >= 0)) && ((s3 >= 0 && s4 <= 0) || (s3 <= 0 && s4 >= 0))) simple = false;
                    if (!simple) break;
                }
            if (simple) {
                ++runs;
                bad += !checkSkeleton("integer star", {g}, 0, true).ok;
            }
        }
    }
    // Orthogonal staircases with a hole: many parallel and collinear edges, events at one time.
    for (int k = 0; k < 300; ++k) {
        Loop l;
        const int m = 2 + int(U(rng) * 14);
        std::vector<int> h;
        h.resize(size_t(m));
        for (int i = 0; i < m; ++i) h[size_t(i)] = 1 + int(U(rng) * 5);
        l.pts.push_back(ON_2dPoint(0, 0));
        l.pts.push_back(ON_2dPoint(m, 0));
        for (int i = m - 1; i >= 0; --i) {
            l.pts.push_back(ON_2dPoint(i + 1, h[size_t(i)]));
            l.pts.push_back(ON_2dPoint(i, h[size_t(i)]));
        }
        ++runs;
        bad += !checkSkeleton("staircase", {l}, 0, true).ok;
        ++runs;
        bad += !checkSkeleton("staircase with hole", {l, rect(0.25, 0.25, 0.75, 0.75)}, 0, true).ok;
        ++runs;
        bad += !checkSkeleton("staircase stopped", {l}, 0.3 + U(rng), true).ok;
    }
    std::printf("    %d random polygons, %d bad\n", runs, bad);
    CHECK(bad == 0);
}

TEST(skeleton_45a_speed)
{
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> U(0, 1);
    Loop l;
    for (int i = 0; i < 500; ++i) {
        const double a = 2 * ON_PI * i / 500, r = 50 + 20 * std::sin(7 * a) + 5 * U(rng);
        l.pts.push_back(ON_2dPoint(r * std::cos(a), r * std::sin(a)));
    }
    const auto t0 = std::chrono::steady_clock::now();
    const auto c = checkSkeleton("500 points", {l});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    500-point polygon: %.1f ms\n", ms);
    CHECK(c.ok);
    CHECK(ms < testing::loadScaled(2000));
    // A 500-point orthogonal comb (all events at a few times).
    Loop comb = loop({{0, 0}, {500, 0}});
    for (int i = 124; i >= 0; --i)
        for (const auto& p : pts({{i * 4.0 + 4, 10}, {i * 4.0 + 2, 10}, {i * 4.0 + 2, 4}, {i * 4.0, 4}})) comb.pts.push_back(p);
    const auto t1 = std::chrono::steady_clock::now();
    CHECK(checkSkeleton("500-point comb", {comb}).ok);
    std::printf("    500-point comb: %.1f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count());
}

TEST(offset_45a_mitred)
{
    auto area = [](const std::vector<skel::OffsetLoop>& ls) {
        double a = 0;
        for (const auto& l : ls) a += skel::signedArea(l.pts);
        return a;
    };
    {
        const auto in = skel::offsetMitred({rect(0, 0, 10, 10)}, -1);
        CHECK(in.size() == 1);
        CHECK(std::fabs(area(in) - 64) < 1e-9);
        const auto out = skel::offsetMitred({rect(0, 0, 10, 10)}, 1);
        CHECK(out.size() == 1);
        CHECK(std::fabs(area(out) - 144) < 1e-9);
        // Each edge knows the edge it came from.
        CHECK(out.size() == 1 && out[0].sources.size() == 4);
        bool src = true;
        for (const auto& s : out[0].sources) src &= s.first == 0 && s.second >= 0 && s.second < 4;
        CHECK(src);
    }
    // A courtyard: inward the hole grows; outward the hole shrinks, and closes when it is offset past half its width.
    {
        const auto in = skel::offsetMitred({rect(0, 0, 30, 30), rect(10, 10, 20, 20)}, -2);
        CHECK(in.size() == 2);
        CHECK(std::fabs(area(in) - (26 * 26 - 14 * 14)) < 1e-9);
        const auto out = skel::offsetMitred({rect(0, 0, 30, 30), rect(10, 10, 20, 20)}, 2);
        CHECK(out.size() == 2);
        CHECK(std::fabs(area(out) - (34 * 34 - 6 * 6)) < 1e-9);
        const auto shut = skel::offsetMitred({rect(0, 0, 30, 30), rect(10, 10, 20, 20)}, 6);
        CHECK(shut.size() == 1);
        CHECK(std::fabs(area(shut) - 42 * 42) < 1e-9);
    }
    // Two blocks close together merge outward; an L split in two inward where it is thin.
    {
        const auto out = skel::offsetMitred({rect(0, 0, 10, 10), rect(11, 0, 21, 10)}, 1);
        CHECK(out.size() == 1);
        CHECK(std::fabs(area(out) - 23 * 12) < 1e-9);
        const auto in = skel::offsetMitred({loop({{0, 0}, {20, 0}, {20, 8}, {11, 8}, {11, 2}, {9, 2}, {9, 8}, {0, 8}})}, -1.5);
        CHECK(in.size() == 2);
    }
    // Inward past the middle: nothing left.
    CHECK(skel::offsetMitred({rect(0, 0, 10, 10)}, -6).empty());
}

TEST(medial_45a_axis)
{
    // A corridor: one middle line, carried to both ends, width 2.
    {
        const auto ax = skel::medialAxis({rect(0, 0, 20, 2)}, true, 0);
        CHECK(ax.size() == 1);
        if (!ax.empty()) {
            const auto& l = ax[0];
            CHECK(l.pts.size() == 2);
            const double x0 = std::min(l.pts.front().x, l.pts.back().x), x1 = std::max(l.pts.front().x, l.pts.back().x);
            CHECK(std::fabs(x0) < 1e-9 && std::fabs(x1 - 20) < 1e-9);
            CHECK(std::fabs(l.pts.front().y - 1) < 1e-9);
            CHECK(std::fabs(l.width[1] - 2) < 1e-9);
        }
        const auto noExt = skel::medialAxis({rect(0, 0, 20, 2)}, false, 0);
        CHECK(noExt.size() == 1 && noExt[0].pts.size() == 2 && std::fabs(noExt[0].pts[0].DistanceTo(noExt[0].pts[1]) - 18) < 1e-9);
    }
    // An L-shaped corridor 2 wide: one connected line turning the corner.
    {
        const auto ax = skel::medialAxis({loop({{0, 0}, {20, 0}, {20, 2}, {2, 2}, {2, 20}, {0, 20}})}, true, 0);
        double len = 0;
        for (const auto& l : ax)
            for (size_t i = 1; i < l.pts.size(); ++i) len += l.pts[i].DistanceTo(l.pts[i - 1]);
        CHECK(std::fabs(len - 38) < 1e-6);  // (20 - 1) + (20 - 1)
    }
    // A cross of two roads: four arms meeting in the middle.
    {
        const auto ax = skel::medialAxis({loop({{10, 0}, {12, 0}, {12, 10}, {22, 10}, {22, 12}, {12, 12}, {12, 22}, {10, 22}, {10, 12}, {0, 12}, {0, 10}, {10, 10}})}, true, 0);
        double len = 0;
        for (const auto& l : ax)
            for (size_t i = 1; i < l.pts.size(); ++i) len += l.pts[i].DistanceTo(l.pts[i - 1]);
        CHECK(std::fabs(len - 44) < 1e-6);
    }
}

namespace {

roof::Result makeRoof(const std::vector<std::vector<ON_2dPoint>>& plan, roof::Type t, double overhang = 0, double fascia = 0, double limit = 0)
{
    roof::Params p;
    p.type = t;
    p.overhang = overhang;
    p.fascia = fascia;
    p.ridgeLimit = limit;
    return roof::build(plan, p, 1e-6);
}

}  // namespace

TEST(roof_45a_volumes)
{
    const double tp = std::tan(30 * ON_PI / 180);
    const auto rectPlan = std::vector<std::vector<ON_2dPoint>>{pts({{0, 0}, {20, 0}, {20, 10}, {0, 10}})};
    {
        const auto r = makeRoof(rectPlan, roof::Type::Hip);
        CHECK(r.ok && r.closed);
        const double h = 5 * tp;
        CHECK(std::fabs(r.topZ - h) < 1e-9);
        CHECK(std::fabs(r.volume - 10 * h * (3 * 20 - 10) / 6) < 1e-6);
        CHECK(r.ridges.size() == 1 && std::fabs(r.ridges[0].Length() - 10) < 1e-9);
        CHECK(r.hips.size() == 4);
        CHECK(r.valleys.empty());
    }
    {
        const auto r = makeRoof(rectPlan, roof::Type::Gable);
        CHECK(r.ok && r.closed);
        CHECK(r.gableEdges == std::vector<int>({1, 3}));
        CHECK(std::fabs(r.volume - 20 * 10 * 5 * tp / 2) < 1e-6);
        int gables = 0;
        for (const auto& f : r.faces) gables += f.kind == roof::FaceKind::Gable;
        CHECK(gables == 2);
    }
    {
        const auto r = makeRoof(rectPlan, roof::Type::Shed);
        CHECK(r.ok && r.closed);
        CHECK(std::fabs(r.volume - 20 * 10 * 10 * tp / 2) < 1e-6);
    }
    {
        // Fascia: the plan's area times its thickness more; overhang: the eave is lower than the wall top.
        const auto a = makeRoof(rectPlan, roof::Type::Hip, 0, 0.2);
        CHECK(a.ok && a.closed);
        CHECK(std::fabs(a.volume - (10 * 5 * tp * (3 * 20 - 10) / 6 + 200 * 0.2)) < 1e-6);
        const auto b = makeRoof(rectPlan, roof::Type::Hip, 0.5, 0.2);
        CHECK(b.ok && b.closed);
        CHECK(std::fabs(b.eaveZ - -0.5 * tp) < 1e-9);
        CHECK(std::fabs(b.topZ - (5.5 * tp - 0.5 * tp)) < 1e-9);
    }
    {
        // The ridge limit: flat above it (a hip roof cut at height 1).
        const auto r = makeRoof(rectPlan, roof::Type::Hip, 0, 0, 1);
        CHECK(r.ok && r.closed);
        CHECK(std::fabs(r.topZ - 1) < 1e-9);
        int flat = 0;
        for (const auto& f : r.faces) flat += f.kind == roof::FaceKind::Flat;
        CHECK(flat == 1);
        // The frustum: full hip minus the hip above height 1 (a smaller hip of the inner rectangle).
        const double d = 1 / tp;
        const double hTop = (5 - d) * tp;
        const double full = 10 * 5 * tp * (3 * 20 - 10) / 6, above = (10 - 2 * d) * hTop * (3 * (20 - 2 * d) - (10 - 2 * d)) / 6;
        CHECK(std::fabs(r.volume - (full - above)) < 1e-6);
    }
}

TEST(roof_45a_types_on_plans)
{
    const std::vector<std::vector<ON_2dPoint>> L{pts({{0, 0}, {20, 0}, {20, 8}, {8, 8}, {8, 20}, {0, 20}})};
    const std::vector<std::vector<ON_2dPoint>> court{pts({{0, 0}, {30, 0}, {30, 24}, {0, 24}}), pts({{9, 8}, {21, 8}, {21, 16}, {9, 16}})};
    const roof::Type types[] = {roof::Type::Hip, roof::Type::Gable, roof::Type::Shed, roof::Type::HipAndGable, roof::Type::HalfHip, roof::Type::FlatTop, roof::Type::Mansard};
    for (const auto* plan : {&L, &court})
        for (roof::Type t : types) {
            const auto r = makeRoof(*plan, t, 0.5, 0.2);
            const bool good = r.ok && r.closed && r.volume > 0 && r.solid && r.solid->IsValid();
            if (!good) std::printf("    %s on %s: ok %d closed %d volume %g %s\n", roof::typeName(t), plan == &L ? "L" : "courtyard", r.ok, r.closed, r.volume, r.why.c_str());
            CHECK(good);
            // The brep's own volume agrees with the faces'.
            if (good) {
                const double bv = std::fabs(dn::signedSolidVolume(*r.solid));
                if (std::fabs(bv - r.volume) > 1e-3 * std::max(1.0, r.volume)) std::printf("    brep volume %g, faces %g\n", bv, r.volume);
                CHECK(std::fabs(bv - r.volume) < 1e-3 * std::max(1.0, r.volume));
                // Every face described; slopes carry their pitch and a level downhill direction.
                CHECK(r.faceOfBrepFace.size() == size_t(r.solid->m_F.Count()));
                for (const auto& f : r.faces)
                    if (f.kind == roof::FaceKind::Slope) {
                        CHECK(f.pitch > 1 && f.pitch < 89);
                        CHECK(std::fabs(f.downhill.Length() - 1) < 1e-9 && f.downhill.z == 0);
                        CHECK(f.normal.z > 0);
                    }
            }
        }
    // The L gets gables at its two wing ends; the hip-and-gable roof has upright gable triangles above hips.
    CHECK(roof::autoGables(L) == std::vector<int>({1, 4}));
    {
        const auto r = makeRoof(L, roof::Type::HipAndGable);
        int gables = 0, slopes = 0;
        for (const auto& f : r.faces) gables += f.kind == roof::FaceKind::Gable, slopes += f.kind == roof::FaceKind::Slope;
        CHECK(gables == 2);
        CHECK(slopes >= 8);
        CHECK(!r.valleys.empty());
    }
    {
        // Mansard: steep lower faces at 70 degrees, upper at the pitch.
        const auto r = makeRoof(L, roof::Type::Mansard);
        int steep = 0, low = 0;
        for (const auto& f : r.faces) steep += std::fabs(f.pitch - 70) < 1e-6, low += std::fabs(f.pitch - 30) < 1e-6;
        CHECK(steep == 6 && low >= 6);
    }
}

TEST(roof_45a_boolean_with_walls)
{
    // A courtyard house: a wall ring 0.24 thick and 3 high under a hip roof joined into one solid.
    const std::vector<std::vector<ON_2dPoint>> court{pts({{0, 0}, {30, 0}, {30, 24}, {0, 24}}), pts({{9, 8}, {21, 8}, {21, 16}, {9, 16}})};
    roof::Params p;
    p.type = roof::Type::Hip;
    p.overhang = 0.5;
    p.fascia = 0.2;
    p.wallTop = 3;
    const auto r = roof::build(court, p, 1e-6);
    CHECK(r.ok && r.closed);
    if (!r.ok || !r.closed) return;
    // The wall: a box with the courtyard cut out (from the same kind of faces).
    auto prism = [](double x0, double y0, double x1, double y1, double z0, double z1) {
        ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                           ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
        return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
    };
    auto wall = prism(0, 0, 30, 24, 0, 3);
    auto cut = prism(0.24, 0.24, 29.76, 23.76, -1, 4);
    const auto ring = dn::booleanSets({wall.get()}, {cut.get()}, dn::BooleanOp::Difference, 1e-6);
    CHECK(ring.breps.size() == 1);
    if (ring.breps.empty()) return;
    const auto u = dn::booleanSets({ring.breps[0].get(), r.solid.get()}, {}, dn::BooleanOp::Union, 1e-6);
    CHECK(u.breps.size() == 1);
    if (!u.breps.empty()) {
        CHECK(u.breps[0]->IsSolid());
        const double a = std::fabs(dn::signedSolidVolume(*u.breps[0])), b = std::fabs(dn::signedSolidVolume(*ring.breps[0])),
                     c = std::fabs(dn::signedSolidVolume(*r.solid));
        std::printf("    union %.4f, wall %.4f, roof %.4f\n", a, b, c);
        // The wall top pokes into the roof solid: the union is less than the sum, more than either.
        CHECK(a < b + c - 1e-6 && a > c);
    }
}
