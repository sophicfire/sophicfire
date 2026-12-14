// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// UnrollSrf (docs/commands/unroll_srf.md, section 5).
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Loft.h"
#include "core/Measure.h"
#include "core/SplitBrep.h"
#include "core/Unroll.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

double length(const ON_Curve& c)
{
    double len = 0;
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= 2000; ++i) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 2000.0));
        len += p.DistanceTo(prev);
        prev = p;
    }
    return len;
}

bool flatAtZero(const ON_Brep& b) { return std::abs(b.BoundingBox().m_min.z) < 1e-9 && std::abs(b.BoundingBox().m_max.z) < 1e-9; }

}  // namespace

TEST(unroll_1_2)
{
    const double tol = 0.001;
    // 1: a cylinder r 10, h 20: a 62.83 x 20 rectangle, the same area.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false));
    dn::UnrollResult r = dn::unrollFace(*cyl, 0, tol);
    CHECK(r.brep && r.brep->IsValid() && flatAtZero(*r.brep));
    if (r.brep) {
        const ON_BoundingBox bb = r.brep->BoundingBox();
        const double a = bb.m_max.x - bb.m_min.x, b = bb.m_max.y - bb.m_min.y;
        CHECK((std::abs(a - 20 * ON_PI) < 0.01 && std::abs(b - 20) < 0.01) || (std::abs(b - 20 * ON_PI) < 0.01 && std::abs(a - 20) < 0.01));
        CHECK(std::abs(r.areaAfter - r.areaBefore) < 1e-4 * r.areaBefore && r.stretch < 1e-3);
    }
    // 2: a cone (r 10 at the bottom, 5 at the top, 10 high): a ring sector, its arcs 62.83 and 31.42 long.
    ON_ArcCurve bottom(ON_Circle(ON_Plane::World_xy, 10)), top(ON_Circle(ON_Plane(P(0, 0, 10), ON_3dVector::ZAxis), 5));
    dn::LoftResult cone = dn::loftCurves({&bottom, &top}, dn::LoftStyle::Straight, false, tol);
    CHECK(cone.brep != nullptr);
    if (cone.brep) {
        dn::UnrollResult c = dn::unrollFace(*cone.brep, 0, tol);
        CHECK(c.brep && c.brep->IsValid() && flatAtZero(*c.brep));
        if (c.brep) {
            bool big = false, small = false;
            for (int e = 0; e < c.brep->m_E.Count(); ++e) {
                const double l = length(c.brep->m_E[e]);
                big = big || std::abs(l - 20 * ON_PI) < 0.02;
                small = small || std::abs(l - 10 * ON_PI) < 0.02;
            }
            CHECK(big && small);
            CHECK(std::abs(c.areaAfter - c.areaBefore) < 1e-4 * c.areaBefore);
        }
    }
}

TEST(unroll_3_6)
{
    const double tol = 0.001;
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false));
    const ON_Surface* s = cyl->m_F[0].SurfaceOf();
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    auto cut = [&](const std::vector<std::pair<double, double>>& f) {
        ON_3dPointArray a2, a3;
        for (const auto& [x, y] : f) {
            const double u = du.ParameterAt(x), v = dv.ParameterAt(y);
            a2.Append(ON_3dPoint(u, v, 0)), a3.Append(s->PointAt(u, v));
        }
        ON_PolylineCurve uv(a2), c3(a3);
        return dn::splitFaces(*cyl, {dn::FaceCurve{0, &uv, &c3}}, tol);
    };
    // 3: cut along a wavy line all the way round: each piece unrolls with its area.
    std::vector<std::pair<double, double>> wave;
    for (int i = 0; i <= 64; ++i) wave.emplace_back(i / 64.0, 0.5 + 0.2 * std::sin(2 * ON_PI * i / 64.0));
    dn::SplitResult w = cut(wave);
    CHECK(w.brep && w.brep->m_F.Count() == 2);
    if (w.brep)
        for (int f = 0; f < w.brep->m_F.Count(); ++f) {
            dn::UnrollResult r = dn::unrollFace(*w.brep, f, tol);
            CHECK(r.brep && r.brep->IsValid() && std::abs(r.areaAfter - r.areaBefore) < 1e-3 * r.areaBefore);
        }
    // 4: a round hole: still there after unrolling (two loops), the area kept.
    std::vector<std::pair<double, double>> hole;
    for (int i = 0; i <= 48; ++i) hole.emplace_back(0.5 + 0.05 * std::cos(2 * ON_PI * i / 48), 0.5 + 0.15 * std::sin(2 * ON_PI * i / 48));
    dn::SplitResult h = cut(hole);
    CHECK(h.brep && h.brep->m_F.Count() == 2);
    if (h.brep)
        for (int f = 0; f < h.brep->m_F.Count(); ++f)
            if (h.brep->m_F[f].m_li.Count() == 2) {
                dn::UnrollResult r = dn::unrollFace(*h.brep, f, tol);
                CHECK(r.brep && r.brep->IsValid() && r.brep->m_F[0].m_li.Count() == 2);
                if (r.brep) CHECK(std::abs(r.areaAfter - r.areaBefore) < 1e-3 * r.areaBefore);
            }
    // 5: a gently twisted surface between two skew lines: made, with its stretch told (a strong twist, beyond 10 %
    // stretch, is refused like a sphere).
    ON_LineCurve l1(P(0, 0, 0), P(10, 0, 0)), l2(P(0, 10, 0), P(10, 10, 2));
    dn::LoftResult twist = dn::loftCurves({&l1, &l2}, dn::LoftStyle::Straight, false, tol);
    CHECK(twist.brep != nullptr);
    if (twist.brep) {
        dn::UnrollResult t = dn::unrollFace(*twist.brep, 0, tol);
        CHECK(t.brep && t.stretch > 1e-4 && t.stretch < 0.1);
    }
    // 6: a sphere (its rows meet at the poles): it cannot be laid out at all; the command says it is not developable.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto sphere = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(0, 0), 5))));
    doc.setSelection({sphere});
    run.typed("UnrollSrf");
    CHECK(said.find("not a developable surface") != std::string::npos && doc.objects().size() == 1);
    // A cone running to a point is developable: its tip becomes one point of a sector.
    ON_ArcCurve base(ON_Circle(ON_Plane::World_xy, 6));
    ON_LineCurve side(P(6, 0, 0), P(0, 0, 8));
    std::unique_ptr<ON_Brep> pointed(ON_BrepCone(ON_Cone(ON_Plane(P(0, 0, 8), -ON_3dVector::ZAxis), 8, 6), false));
    if (pointed) {
        dn::UnrollResult k = dn::unrollFace(*pointed, 0, tol);
        CHECK(k.brep && k.brep->IsValid() && std::abs(k.areaAfter - k.areaBefore) < 1e-3 * k.areaBefore);
    }
}

TEST(unroll_7_8_box)
{
    // 7, 8: a box: six flat rectangles in a row beside it, their area kept; Undo in one step.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto box = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0), P(10, 0), P(10, 5), P(0, 5), P(0, 0, 3), P(10, 0, 3), P(10, 5, 3), P(0, 5, 3)}.data())));
    // (Step two lays a polysurface out in one piece; Explode gives the faces apart, as step one did.)
    run.typed("UnrollSrf");
    run.typed("Explode");
    doc.setSelection({box});
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 7 && said.find("6 faces unrolled in 6 pieces") != std::string::npos);
    double area = 0;
    for (size_t i = 1; i < doc.objects().size(); ++i) {
        const ON_Brep* b = ON_Brep::Cast(doc.objects()[i].geometry.get());
        area += dn::brepAreaProperties(*b).size;
        CHECK(flatAtZero(*b) && b->BoundingBox().m_min.x > 10);  // beside the box, not on it
    }
    CHECK(std::abs(area - 2 * (50 + 30 + 15)) < 1e-6);
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
    // Back to the default for the tests after (an option is kept only when the command finishes).
    doc.setSelection({});
    run.typed("UnrollSrf");
    run.typed("Explode");
    doc.setSelection({box});
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    run.typed("Undo");
    CHECK(said.find("6 faces unrolled in 1 piece") != std::string::npos && doc.objects().size() == 1);
}
