// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// PointDeviation (docs/commands/point_deviation.md, section 5).
#include <array>
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/PointDeviation.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
std::unique_ptr<ON_Brep> plane(double x0, double y0, double sx, double sy)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + sx), true);
    ps->SetExtents(1, ON_Interval(y0, y0 + sy), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    // PointDeviation on the targets, then the points; Enter after each.
    void measure(std::vector<dn::ObjectId> targets, std::vector<dn::ObjectId> points)
    {
        said.clear();
        doc.setSelection(targets);
        run.typed("PointDeviation");
        doc.setSelection(points);
        run.input(dn::Input::enter());
    }
    // Dots shown per colour: green, yellow, red, grey (by the marks' colours).
    std::array<size_t, 4> dots()
    {
        std::array<size_t, 4> n{};
        for (const auto& m : run.preview(ON_3dPoint::UnsetPoint).marks) {
            const int g = m.color.Green() > 150 && m.color.Red() < 100 ? 0 : m.color.Red() > 200 && m.color.Green() > 150 ? 1 : m.color.Red() > 200 ? 2 : 3;
            n[size_t(g)] += m.dots.size();
        }
        return n;
    }
};
}  // namespace

TEST(point_deviation_1_6)
{
    // 1: points 0.005, 0.05 and 0.5 above a plane: green, yellow, red; the largest 0.5.
    Session s;
    const auto pl = s.doc.add(*plane(0, 0, 10, 10));
    const auto a = s.doc.add(ON_Point(P(2, 2, 0.005))), b = s.doc.add(ON_Point(P(5, 5, 0.05))), c = s.doc.add(ON_Point(P(8, 8, 0.5)));
    const bool couldUndo = s.doc.canUndo();
    s.measure({pl}, {a, b, c});
    CHECK(has(s.said, "3 points: 1 good, 1 within 0.1, 1 bad. Largest 0.500"));
    CHECK((s.dots() == std::array<size_t, 4>{1, 1, 1, 0}));
    // The red one has its line, the others none (Lines=Bad).
    size_t lines = 0;
    for (const auto& m : s.run.preview(ON_3dPoint::UnsetPoint).marks) lines += m.curves.size();
    CHECK(lines == 1);
    // 8: Good 0.1: the yellow one turns green at once.
    s.run.typed("Good");
    s.run.typed("0.1");
    CHECK((s.dots() == std::array<size_t, 4>{2, 0, 1, 0}));
    s.run.typed("Good");
    s.run.typed("0.01");
    // 9: Enter: gone, nothing changed.
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.run.preview(ON_3dPoint::UnsetPoint).marks.empty() && s.doc.canUndo() == couldUndo);

    // 2: a ball of radius 5: 0.001 and 0.2.
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    const ON_3dVector dir(1, 2, 3);
    ON_3dVector u = dir;
    u.Unitize();
    const auto d2 = dn::pointDistances({ball.get()}, {ON_3dPoint(u * 5.001), ON_3dPoint(u * 5.2)});
    CHECK(std::abs(d2[0].distance - 0.001) < 1e-7 && std::abs(d2[1].distance - 0.2) < 1e-7);

    // 3: a curve: the same as its nearest point.
    ON_ArcCurve arc(ON_Arc(ON_Circle(P(0, 0), 4), 2.0));
    const ON_3dPoint q(3, 3, 1);
    const auto d3 = dn::pointDistances({&arc}, {q});
    CHECK(std::abs(d3[0].distance - q.DistanceTo(arc.PointAt(dn::closestParameter(arc, q)))) < 1e-12);

    // 4: two objects: the nearer one.
    std::unique_ptr<ON_Brep> far(plane(0, 0, 10, 10));
    far->Translate(ON_3dVector(0, 0, 3));
    std::unique_ptr<ON_Brep> near(plane(0, 0, 10, 10));
    const auto d4 = dn::pointDistances({far.get(), near.get()}, {P(5, 5, 1)});
    CHECK(std::abs(d4[0].distance - 1) < 1e-12);

    // 5: a plane with a hole, the point over the hole's middle: the distance to the hole's edge.
    Session h;
    ON_3dPointArray sq;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) sq.Append(p);
    const auto outer = h.doc.add(ON_PolylineCurve(sq));
    const auto hole = h.doc.add(ON_ArcCurve(ON_Circle(P(7, 5), 2)));
    h.doc.setSelection({outer, hole});
    h.run.typed("PlanarSrf");
    const ON_Brep* face = nullptr;
    for (const auto& o : h.doc.objects())
        if (const auto* b2 = ON_Brep::Cast(o.geometry.get())) face = b2;
    CHECK(face != nullptr);
    if (face) {
        const auto d5 = dn::pointDistances({face}, {P(7, 5, 0), P(7, 5, 1.5)});
        CHECK(std::abs(d5[0].distance - 2) < 1e-7 && std::abs(d5[1].distance - 2.5) < 1e-7);
    }

    // 6: Ignore 1: a point 5 away is grey and left out of the figures.
    Session g;
    const auto pl2 = g.doc.add(*plane(0, 0, 10, 10));
    const auto p1 = g.doc.add(ON_Point(P(1, 1, 0.005))), p2 = g.doc.add(ON_Point(P(2, 2, 5)));
    g.doc.setSelection({pl2});
    g.run.typed("PointDeviation");
    g.run.typed("Ignore");
    g.run.typed("1");
    g.doc.setSelection({p1, p2});
    g.run.input(dn::Input::enter());
    CHECK(has(g.said, "2 points: 1 good, 0 within 0.1, 0 bad. Largest 0.005") && has(g.said, "1 ignored (farther than 1)"));
    CHECK((g.dots() == std::array<size_t, 4>{1, 0, 0, 1}));
    g.run.typed("Ignore");
    g.run.typed("0");
    g.run.input(dn::Input::enter());
}

TEST(point_deviation_7_many_points)
{
    // 7: 100 points (a point cloud's, measured as the command measures a cloud's: point clouds cannot be shown or
    // selected in DNURBS yet), all measured.
    std::unique_ptr<ON_Brep> pl(plane(0, 0, 10, 10));
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 100; ++i) pts.push_back(P(0.1 * i, 5, 0.001 * i));
    const auto d = dn::pointDistances({pl.get()}, pts);
    size_t good = 0, found = 0;
    for (const auto& x : d) {
        found += x.found;
        good += dn::gradeOf(x.distance, 0.01, 0.1, 0) == dn::PointGrade::Good;
    }
    CHECK(d.size() == 100 && found == 100 && good == 11);
    // As point objects through the command: the same.
    Session s;
    const auto t = s.doc.add(*pl);
    std::vector<dn::ObjectId> ids;
    for (const auto& p : pts) ids.push_back(s.doc.add(ON_Point(p)));
    s.measure({t}, ids);
    CHECK(has(s.said, "100 points: 11 good, 89 within 0.1, 0 bad."));
    s.run.input(dn::Input::enter());
}
