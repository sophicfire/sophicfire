// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// UnrollSrf step two (docs/commands/unroll_srf_2.md, section 5).
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveTools.h"
#include "core/Measure.h"
#include "core/Unroll.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(bool sidesOnly)
{
    std::array<ON_3dPoint, 8> c{P(0, 0), P(10, 0), P(10, 5), P(0, 5), P(0, 0, 3), P(10, 0, 3), P(10, 5, 3), P(0, 5, 3)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c.data()));
    if (sidesOnly) {
        // Delete the top and the bottom (the faces lying flat).
        for (int f = b->m_F.Count() - 1; f >= 0; --f) {
            const ON_BoundingBox bb = b->m_F[f].BoundingBox();
            if (bb.m_max.z - bb.m_min.z < 1e-9) b->DeleteFace(b->m_F[f], true);
        }
        b->Compact();
    }
    return b;
}

// Two faces of a piece overlap: their laid boxes share more than a sliver.
bool facesOverlap(const ON_Brep& b)
{
    for (int i = 0; i < b.m_F.Count(); ++i)
        for (int j = i + 1; j < b.m_F.Count(); ++j) {
            const ON_BoundingBox a = b.m_F[i].BoundingBox(), c = b.m_F[j].BoundingBox();
            const double w = std::min(a.m_max.x, c.m_max.x) - std::max(a.m_min.x, c.m_min.x);
            const double h = std::min(a.m_max.y, c.m_max.y) - std::max(a.m_min.y, c.m_min.y);
            if (w > 1e-6 && h > 1e-6) return true;
        }
    return false;
}

int nakedEdges(const ON_Brep& b)
{
    int n = 0;
    for (int e = 0; e < b.m_E.Count(); ++e) n += b.m_E[e].m_ti.Count() == 1;
    return n;
}

}  // namespace

TEST(unroll2_1_3_pieces)
{
    const double tol = 0.001;
    // 1: a box: one piece, its faces joined along shared edges, not overlapping, the area kept.
    dn::UnrollAllResult r = dn::unrollBrep(*box(false), {}, false, tol);
    CHECK(r.faces == 6 && r.pieces.size() == 1);
    if (r.pieces.size() == 1) {
        const ON_Brep& p = *r.pieces[0];
        CHECK(p.IsValid() && p.m_F.Count() == 6 && !facesOverlap(p));
        CHECK(std::abs(dn::brepAreaProperties(p).size - 190) < 1e-6);
        CHECK(nakedEdges(p) < 24 && nakedEdges(p) >= 14);  // 5 of the 12 edges shared in the layout: 24 - 10 naked
    }
    // 2: the four sides alone: one strip 30 x 3.
    dn::UnrollAllResult s = dn::unrollBrep(*box(true), {}, false, tol);
    CHECK(s.pieces.size() == 1);
    if (s.pieces.size() == 1) {
        const ON_BoundingBox bb = s.pieces[0]->BoundingBox();
        const double w = bb.m_max.x - bb.m_min.x, h = bb.m_max.y - bb.m_min.y;
        CHECK((std::abs(w - 30) < 1e-6 && std::abs(h - 3) < 1e-6) || (std::abs(h - 30) < 1e-6 && std::abs(w - 3) < 1e-6));
        CHECK(s.pieces[0]->m_F.Count() == 4 && s.pieces[0]->IsValid());
    }
    // 3: a cylinder with its bottom: unrolled (one piece or two), valid, the area kept.
    std::unique_ptr<ON_Brep> cup(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 5), 10), true, false));
    dn::UnrollAllResult c = dn::unrollBrep(*cup, {}, false, tol);
    CHECK(c.faces == 2 && !c.pieces.empty());
    double area = 0;
    for (const auto& p : c.pieces) {
        area += dn::brepAreaProperties(*p).size;
        CHECK(p->IsValid());
    }
    CHECK(std::abs(area - (2 * ON_PI * 5 * 10 + ON_PI * 25)) < 1e-3 * area);
}

TEST(unroll2_4_8_curves)
{
    const double tol = 0.001;
    // 4: a line round the four sides at z = 1.5: one straight line 30 long across the strip.
    ON_3dPointArray ring;
    for (const auto& p : {P(0, 0, 1.5), P(10, 0, 1.5), P(10, 5, 1.5), P(0, 5, 1.5), P(0, 0, 1.5)}) ring.Append(p);
    const ON_PolylineCurve around(ring);
    dn::UnrollAllResult s = dn::unrollBrep(*box(true), {&around}, false, tol);
    CHECK(s.curves.size() == 1 && s.curvesSkipped == 0);
    if (s.curves.size() == 1) {
        const ON_Curve& k = *s.curves[0];
        CHECK(std::abs(k.PointAtStart().DistanceTo(k.PointAtEnd()) - 30) < 0.01);
        CHECK(k.IsLinear(0.01));
    }
    // 5: a helix on a cylinder: a straight line on its unrolled rectangle.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false));
    std::vector<ON_3dPoint> h;
    for (int i = 0; i <= 40; ++i) h.push_back(P(10 * std::cos(0.1 + i * 1.5 * ON_PI / 40), 10 * std::sin(0.1 + i * 1.5 * ON_PI / 40), 2 + i * 0.3));
    const auto helix = dn::curveThroughPoints(h, 3, false);
    dn::UnrollAllResult hc = dn::unrollBrep(*cyl, {helix.get()}, false, tol);
    CHECK(hc.curves.size() == 1 && hc.curves.size() == 1 && hc.curves[0]->IsLinear(0.05));
    // 6: a curve off the surfaces: left out.
    const ON_LineCurve away(P(50, 50, 50), P(60, 50, 50));
    dn::UnrollAllResult a = dn::unrollBrep(*cyl, {&away}, false, tol);
    CHECK(a.curves.empty() && a.curvesSkipped == 1);
    // 7, 8: the command: Explode gives the faces apart; by default one piece with the curve; Undo.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto sides = doc.add(*box(true)), line = doc.add(around);
    doc.setSelection({sides, line});
    run.typed("UnrollSrf");
    CHECK(said.find("4 faces unrolled in 1 piece; 1 curve laid flat") != std::string::npos && doc.objects().size() == 4);
    run.typed("Undo");
    CHECK(doc.objects().size() == 2);
    run.typed("UnrollSrf");
    run.typed("Explode");
    doc.setSelection({sides});
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    CHECK(said.find("4 faces unrolled in 4 pieces") != std::string::npos);
    // Back to the default (an option is kept only when the command finishes).
    doc.setSelection({});
    run.typed("UnrollSrf");
    run.typed("Explode");
    doc.setSelection({sides});
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    CHECK(said.rfind("4 faces unrolled in 1 piece") > said.find("4 faces unrolled in 4 pieces"));
}
