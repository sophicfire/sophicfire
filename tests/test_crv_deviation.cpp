// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CrvDeviation (docs/commands/crv_deviation.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/CurveDeviation.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Rebuild.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
const double tol = 0.001;
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
};
ON_NurbsCurve wavy()
{
    ON_3dPoint cv[6] = {P(0, 0), P(3, 4), P(6, -2), P(9, 5), P(12, -1), P(15, 2)};
    ON_NurbsCurve c(3, false, 4, 6);
    c.MakeClampedUniformKnotVector(1);
    for (int i = 0; i < 6; ++i) c.SetCV(i, cv[i]);
    return c;
}
}  // namespace

TEST(crv_deviation_1_5)
{
    // 1: a line and the line moved 0.5: 0.5 and 0.5.
    const dn::CurveDeviation a = dn::curveDeviation(ON_LineCurve(P(0, 0), P(10, 0)), ON_LineCurve(P(0, 0.5), P(10, 0.5)), tol);
    CHECK(a.ok && std::abs(a.largest.distance - 0.5) < 1e-9 && std::abs(a.smallest.distance - 0.5) < 1e-9 && a.overlap > 0.995);

    // 2: a curve and its rebuild with fewer points: the largest as a dense brute-force scan finds it (from the original's
    // points: there the rebuild is farthest), where it is.
    const ON_NurbsCurve w = wavy();
    double dev = 0;
    std::string why;
    auto rb = dn::rebuildCurve(w, 5, 3, false, dev, why);
    CHECK(rb != nullptr);
    if (rb) {
        const dn::CurveDeviation r = dn::curveDeviation(w, *rb, tol);
        double brute = 0;
        ON_3dPoint at;
        for (int i = 0; i <= 20000; ++i) {
            const ON_3dPoint p = w.PointAt(w.Domain().ParameterAt(i / 20000.0));
            const double d = p.DistanceTo(rb->PointAt(dn::closestParameter(*rb, p)));
            if (d > brute) brute = d, at = p;
        }
        CHECK(r.ok && std::abs(r.largest.distance - brute) <= 1e-6 * brute + 1e-9);
        CHECK(r.largest.a.DistanceTo(at) < 0.01);
        CHECK(r.largest.distance >= brute - 1e-12);  // never less than the scan's
    }

    // 3: circles of radius 10 and 10.2 round one centre: 0.2 and 0.2.
    const dn::CurveDeviation c = dn::curveDeviation(ON_ArcCurve(ON_Circle(P(0, 0), 10)), ON_ArcCurve(ON_Circle(P(0, 0), 10.2)), tol);
    CHECK(c.ok && std::abs(c.largest.distance - 0.2) < 1e-9 && std::abs(c.smallest.distance - 0.2) < 1e-9);

    // 4: curves crossing: the smallest is 0, where they cross.
    const dn::CurveDeviation x = dn::curveDeviation(ON_LineCurve(P(0, 0), P(10, 10)), ON_LineCurve(P(0, 10), P(10, 0)), tol);
    CHECK(x.ok && x.smallest.distance < 1e-9 && x.smallest.a.DistanceTo(P(5, 5)) < 1e-7);

    // 5: a short line with half of it alongside a long one: that half only.
    const dn::CurveDeviation h = dn::curveDeviation(ON_LineCurve(P(0, 0), P(20, 0)), ON_LineCurve(P(15, 1), P(25, 1)), tol);
    CHECK(h.ok && h.overlapping && std::abs(h.overlap - 0.5) < 0.02 && std::abs(h.largest.distance - 1) < 1e-9);
    // Far apart, not alongside: all compared, said so.
    const dn::CurveDeviation f = dn::curveDeviation(ON_LineCurve(P(0, 0), P(10, 0)), ON_LineCurve(P(20, 5), P(30, 5)), tol);
    CHECK(f.ok && !f.overlapping);
}

TEST(crv_deviation_6_8_command)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 0.5), P(10, 0.5)));
    const bool couldUndo = s.doc.canUndo();
    // 6: one curve only.
    s.doc.setSelection({a});
    s.run.typed("CrvDeviation");
    s.run.input(dn::Input::enter());
    CHECK(has(s.said, "Select exactly two curves."));
    s.run.input(dn::Input::escape());
    // Two: the figures and the marks.
    s.said.clear();
    s.doc.setSelection({a, b});
    s.run.typed("CrvDeviation");
    CHECK(has(s.said, "Maximum deviation = 0.5000") && has(s.said, "Minimum deviation = 0.5000") && has(s.said, "the whole of the shorter curve"));
    CHECK(s.run.preview(ON_3dPoint::UnsetPoint).marks.size() == 2);
    // 7: Hair=Yes: grey lines along the way.
    s.run.typed("Hair");
    const dn::Preview pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.marks.size() == 3 && pv.marks[0].curves.size() >= 50);
    s.run.typed("Hair");
    // 8: Enter: gone, nothing changed.
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.run.preview(ON_3dPoint::UnsetPoint).marks.empty() && s.doc.canUndo() == couldUndo);
}
