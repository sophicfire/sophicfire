// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Smooth and SoftMove (docs/commands/smooth_softmove.md, section 5).
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/MeshPrimitives.h"
#include "core/Smooth.h"
#include "core/commands/SmoothCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

void reset()
{
    dn::SmoothCommand::remembered() = dn::SmoothSettings{};
    dn::SoftMoveCommand::rememberedRadius() = 10;
}

ON_NurbsCurve zigzag()
{
    ON_NurbsCurve c(3, false, 4, 9);
    c.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < 9; ++i) c.SetCV(i, P(i, i % 2 ? 1 : -1, 0.3 * (i % 3)));
    return c;
}

std::vector<ON_3dPoint> pointsOf(const dn::Document& doc, dn::ObjectId id) { return dn::controlPoints(*doc.find(id)->geometry); }

// A flat surface with n x n control points one apart.
ON_Brep gridSurface(int n)
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, n, n);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) s->SetCV(i, j, P(i, j));
    ON_Brep b;
    b.Create(s);
    return b;
}

// A little noise that is the same every run.
double noise(unsigned& seed)
{
    seed = seed * 1103515245u + 12345u;
    return double((seed >> 8) & 0xffff) / 65535.0 - 0.5;
}

double stddevZ(const std::vector<ON_3dPoint>& pts, const std::vector<char>& use)
{
    double s = 0, s2 = 0;
    int n = 0;
    for (size_t i = 0; i < pts.size(); ++i)
        if (use[i]) s += pts[i].z, s2 += pts[i].z * pts[i].z, ++n;
    const double m = s / n;
    return std::sqrt(std::max(0.0, s2 / n - m * m));
}

}  // namespace

// 1: a curve whose control points go up and down, factor 1, once: inner points at their neighbours' middle, ends kept.
TEST(smooth_1_zigzag_curve)
{
    reset();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(zigzag());
    const auto before = pointsOf(doc, id);
    run.typed("Smooth");
    CHECK(run.prompt().selectObjects && run.prompt().pickPoints);
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(run.promptLine().find("Factor=0.5") != std::string::npos && run.promptLine().find("FixBoundaries=Yes") != std::string::npos);
    CHECK(!run.preview(ON_3dPoint::UnsetPoint).shapes.empty());  // the result shows before Enter
    run.typed("Factor=1");
    CHECK(run.promptLine().find("Factor=1 ") != std::string::npos);
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("Smoothed 1 object, factor 1, 1 step.") != std::string::npos);
    const auto after = pointsOf(doc, id);
    CHECK(after.size() == before.size());
    CHECK(after.front() == before.front() && after.back() == before.back());
    bool mid = true;
    for (size_t i = 1; i + 1 < after.size(); ++i) mid = mid && after[i].DistanceTo(0.5 * (before[i - 1] + before[i + 1])) < 1e-12;
    CHECK(mid);
    CHECK(dn::SmoothCommand::remembered().factor == 1);
    reset();
}

// 2: only Z: the points move only up and down.
TEST(smooth_2_only_z)
{
    reset();
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_NurbsCurve c(3, false, 4, 9);
    c.MakeClampedUniformKnotVector(1.0);
    unsigned seed = 7;
    for (int i = 0; i < 9; ++i) c.SetCV(i, P(i + noise(seed), noise(seed), noise(seed)));
    const auto id = doc.add(c);
    const auto before = pointsOf(doc, id);
    doc.setSelection({id});
    run.typed("Smooth");
    run.typed("X");
    run.typed("Y");
    CHECK(run.promptLine().find("X=No Y=No Z=Yes") != std::string::npos);
    run.input(dn::Input::enter());
    const auto after = pointsOf(doc, id);
    bool onlyZ = true, zMoved = false;
    for (size_t i = 0; i < after.size(); ++i) {
        onlyZ = onlyZ && after[i].x == before[i].x && after[i].y == before[i].y;
        zMoved = zMoved || after[i].z != before[i].z;
    }
    CHECK(onlyZ && zMoved);
    // In a turned construction plane, its Z.
    dn::PointNet net;
    CHECK(dn::pointNet(c, net));
    ON_Plane tilted(ON_3dPoint::Origin, ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));  // its Z is the world's -Y
    dn::SmoothSettings s;
    s.x = s.y = false;
    s.cplane = true;
    const auto moved = dn::smoothPoints(net, {}, s, tilted);
    bool alongY = true;
    for (size_t i = 0; i < moved.size(); ++i) alongY = alongY && moved[i].x == net.points[i].x && moved[i].z == net.points[i].z;
    CHECK(alongY);
    reset();
}

// 3: a mesh plane with noise, 5 steps: the bumps less than half as large, the boundary where it was.
TEST(smooth_3_noisy_mesh)
{
    reset();
    auto m = dn::meshPlane({P(0, 0), P(20, 0), P(20, 20), P(0, 20)}, 20, 20);
    unsigned seed = 11;
    for (int i = 0; i < m->VertexCount(); ++i) {
        ON_3dPoint p = m->Vertex(i);
        if (p.x > 0 && p.x < 20 && p.y > 0 && p.y < 20) p.z = noise(seed);
        m->SetVertex(i, p);
    }
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(*m);
    const auto before = pointsOf(doc, id);
    std::vector<char> inner(before.size());
    for (size_t i = 0; i < before.size(); ++i) inner[i] = before[i].x > 0 && before[i].x < 20 && before[i].y > 0 && before[i].y < 20;
    doc.setSelection({id});
    run.typed("Smooth");
    run.typed("Steps");
    CHECK(run.prompt().text == "Smoothing steps <1>");
    run.typed("5");
    run.input(dn::Input::enter());
    const auto after = pointsOf(doc, id);
    CHECK(after.size() == before.size());
    const double s0 = stddevZ(before, inner), s1 = stddevZ(after, inner);
    std::printf("  noise %.4f -> %.4f\n", s0, s1);
    CHECK(s1 < 0.5 * s0);
    bool edgeKept = true;
    for (size_t i = 0; i < after.size(); ++i)
        if (!inner[i]) edgeKept = edgeKept && after[i] == before[i];
    CHECK(edgeKept);
    // Without FixBoundaries the edge moves too.
    dn::PointNet net;
    CHECK(dn::pointNet(*doc.find(id)->geometry, net));
    dn::SmoothSettings s;
    s.fixBoundaries = false;
    const auto loose = dn::smoothPoints(net, {}, s, ON_xy_plane);
    bool edgeMoved = false;
    for (size_t i = 0; i < loose.size(); ++i)
        if (net.boundary[i]) edgeMoved = edgeMoved || loose[i] != net.points[i];
    CHECK(edgeMoved);
    reset();
}

// Selected control points only; a surface's grid edges stay.
TEST(smooth_points_and_surface)
{
    reset();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(zigzag());
    const auto before = pointsOf(doc, id);
    doc.setPointsOn(id, true);
    doc.selectPoint(id, 4);
    run.typed("Smooth");
    run.input(dn::Input::enter());
    const auto after = pointsOf(doc, id);
    for (size_t i = 0; i < after.size(); ++i)
        if (i == 4) CHECK(after[i].DistanceTo(0.5 * before[i] + 0.25 * (before[i - 1] + before[i + 1])) < 1e-12);
        else CHECK(after[i] == before[i]);
    // A bumpy surface: the inner points move, the grid's edge does not.
    ON_Brep b = gridSurface(6);
    std::vector<ON_3dPoint> cp = dn::controlPoints(b);
    cp[14].z = 3;  // (2, 2)
    auto bumpy = dn::withControlPoints(b, cp);
    CHECK(bumpy != nullptr);
    if (bumpy) {
        dn::PointNet net;
        CHECK(dn::pointNet(*bumpy, net));
        int edge = 0;
        for (char e : net.boundary) edge += e;
        CHECK(edge == 20 && net.neighbours[14].size() == 4);
        auto sm = dn::smoothed(*bumpy, {}, dn::SmoothSettings{}, ON_xy_plane, 0.001);
        CHECK(sm != nullptr);
        if (sm) {
            const auto out = dn::controlPoints(*sm);
            CHECK(std::fabs(out[14].z - 1.5) < 1e-12 && std::fabs(out[8].z - 0.375) < 1e-12 && out[2].z == 0);
        }
    }
    reset();
}

// The window: each change shows in the preview; Cancel leaves everything as it was.
TEST(smooth_window)
{
    reset();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(zigzag());
    const auto before = pointsOf(doc, id);
    size_t previews = 0;
    bool cancel = true;
    run.setSmoothAsker([&](const dn::SmoothSettings& start, std::function<void(const dn::SmoothSettings&)> changed) -> std::optional<dn::SmoothSettings> {
        CHECK(start.fixBoundaries && start.factor == 0.5);
        dn::SmoothSettings s = start;
        s.factor = 1;
        changed(s);
        const auto pv = run.preview(ON_3dPoint::UnsetPoint);
        previews += pv.shapes.size();
        CHECK(pv.highlight && pv.quiet.size() == 1);
        if (cancel) return std::nullopt;
        s.steps = 2;
        return s;
    });
    doc.setSelection({id});
    run.typed("Smooth");
    CHECK(previews > 0 && !run.active() && pointsOf(doc, id) == before);
    cancel = false;
    run.typed("Smooth");
    CHECK(!run.active() && pointsOf(doc, id) != before && dn::SmoothCommand::remembered().steps == 2);
    reset();
}

// The share: 1 at the base point, 0 at the radius and beyond, flat at both ends, falling all the way.
TEST(softmove_weight)
{
    CHECK(dn::softMoveWeight(0, 5) == 1);
    CHECK(dn::softMoveWeight(5, 5) == 0 && dn::softMoveWeight(7, 5) == 0);
    const double h = 1e-6;
    CHECK(std::fabs(dn::softMoveWeight(h, 5) - 1) < 1e-9);
    CHECK(std::fabs(dn::softMoveWeight(5 - h, 5)) < 1e-9);
    bool falling = true;
    for (double d = 0.1; d < 5; d += 0.1) falling = falling && dn::softMoveWeight(d, 5) < dn::softMoveWeight(d - 0.1, 5);
    CHECK(falling);
}

namespace {

// Checks the points of a 20 x 20 grid (one apart, x + 20 y numbered or matched by place) after the middle one went up 5
// with radius 5.
void checkBump(const std::vector<ON_3dPoint>& before, const std::vector<ON_3dPoint>& after, const ON_3dPoint& base)
{
    CHECK(before.size() == after.size());
    bool centre = false, outsideKept = true, shares = true;
    for (size_t i = 0; i < after.size() && i < before.size(); ++i) {
        const double d = before[i].DistanceTo(base);
        const double dz = after[i].z - before[i].z;
        if (d == 0) centre = std::fabs(dz - 5) < 1e-12;
        if (d >= 5) outsideKept = outsideKept && after[i] == before[i];
        else shares = shares && std::fabs(dz - 5 * dn::softMoveWeight(d, 5)) < 1e-12 && after[i].x == before[i].x && after[i].y == before[i].y;
    }
    CHECK(centre);
    CHECK(outsideKept);
    CHECK(shares);
}

}  // namespace

// 4: a surface of 20 x 20 points, the middle one up 5 with radius 5.
TEST(softmove_4_surface)
{
    reset();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(gridSurface(20));
    const auto before = pointsOf(doc, id);
    run.typed("SoftMove");
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(run.prompt().text == "Base point (the point that is dragged)");
    run.input(dn::Input::picked(P(10, 10)));
    CHECK(run.prompt().text == "Radius <10>");
    // The reach shows as circles while the radius is chosen.
    CHECK(run.preview(P(13, 10)).guides.size() >= 3);
    run.typed("5");
    CHECK(run.prompt().text == "Point to move to");
    CHECK(!run.preview(P(10, 10, 5)).shapes.empty());
    run.input(dn::Input::picked(P(10, 10, 5)));
    CHECK(!run.active() && said.find("Moved 69 control points of 1 object.") != std::string::npos);
    checkBump(before, pointsOf(doc, id), P(10, 10));
    CHECK(dn::SoftMoveCommand::rememberedRadius() == 5);
    reset();
}

// 5: the same on a mesh plane (its vertices).
TEST(softmove_5_mesh)
{
    reset();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(*dn::meshPlane({P(0, 0), P(19, 0), P(19, 19), P(0, 19)}, 19, 19));
    const auto before = pointsOf(doc, id);
    CHECK(before.size() == 400);
    doc.setSelection({id});
    run.typed("SoftMove");
    run.typed("10,10");
    run.input(dn::Input::picked(P(15, 10)));  // the radius as a point 5 away
    run.typed("10,10,5");
    checkBump(before, pointsOf(doc, id), P(10, 10));
    reset();
}

// 6: one undo step; Esc changes nothing (and keeps no radius).
TEST(smooth_softmove_6_undo_escape)
{
    reset();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(gridSurface(8));
    const auto before = pointsOf(doc, id);
    doc.setSelection({id});
    run.typed("SoftMove");
    run.input(dn::Input::picked(P(4, 4)));
    run.typed("3");
    run.input(dn::Input::escape());
    CHECK(!run.active() && pointsOf(doc, id) == before && dn::SoftMoveCommand::rememberedRadius() == 10);
    run.typed("SoftMove");
    run.input(dn::Input::picked(P(4, 4)));
    run.input(dn::Input::enter());  // keeps 10
    run.input(dn::Input::picked(P(4, 4, 2)));
    CHECK(pointsOf(doc, id) != before);
    run.typed("Undo");
    CHECK(pointsOf(doc, id) == before);
    doc.setSelection({id});
    run.typed("Smooth");
    run.input(dn::Input::escape());
    CHECK(!run.active() && pointsOf(doc, id) == before);
    // A radius reaching nothing says so.
    run.typed("SoftMove");
    run.input(dn::Input::picked(P(40, 40)));
    run.typed("1");
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.input(dn::Input::picked(P(40, 40, 1)));
    CHECK(said.find("No control points within the radius") != std::string::npos && pointsOf(doc, id) == before);
    reset();
}
