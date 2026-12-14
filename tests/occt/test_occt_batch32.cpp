// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 32A (docs/commands/ai_native_features.md): BooleanUnion of coaxial parts whose faces lie exactly on each other (a
// tube and the plug filling its bore: a mug's bottom), made by OCCT when DNURBS's own Boolean cannot join it; and two
// coaxial cylinders on one base united with the base one face and the seam a true circle. Built only with OCCT.
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Boolean.h"
#include "core/Measure.h"
#include "occt/OcctFillet.h"
#include "occt/OcctStretch.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {
std::unique_ptr<ON_Brep> upright(double r, double z0, double h) { return cylinder(ON_Plane(P(0, 0, z0), ON_3dVector::ZAxis), r, h); }
double vol(const ON_Brep& b) { return std::abs(dn::brepVolume(b).value); }
}  // namespace

TEST(occt_b32_union_tube_and_plug)
{
    dn::occt::installDirectEdit();
    dn::BooleanResult t = dn::booleanSolids(*upright(40, 0, 100), *upright(36, -1, 102), dn::BooleanOp::Difference, kTol);
    CHECK(t.breps.size() == 1);
    if (t.breps.size() != 1) return;
    const ON_Brep& tube = *t.breps[0];
    auto plug = upright(36, 0, 5);
    dn::BooleanResult u = dn::booleanSolids(tube, *plug, dn::BooleanOp::Union, kTol);
    std::printf("    union: %s, %zu solids\n", u.error.c_str(), u.breps.size());
    CHECK(u.error.empty() && u.breps.size() == 1);
    if (u.breps.size() != 1) return;
    CHECK(u.breps[0]->IsSolid() && u.breps[0]->IsValid());
    const double want = ON_PI * (40 * 40 - 36 * 36) * 100 + ON_PI * 36 * 36 * 5;
    CHECK(std::abs(vol(*u.breps[0]) - want) < 1e-3 * want);
}

TEST(occt_b32_union_coaxial_true_circle)
{
    dn::occt::installDirectEdit();
    dn::BooleanResult u = dn::booleanSolids(*upright(20, 0, 5), *upright(12, 0, 30), dn::BooleanOp::Union, kTol);
    CHECK(u.error.empty() && u.breps.size() == 1);
    if (u.breps.size() != 1) return;
    const ON_Brep& b = *u.breps[0];
    int atBase = 0;
    for (int i = 0; i < b.m_F.Count(); ++i)
        if (b.m_F[i].BoundingBox().m_max.z < 1e-6) ++atBase;
    CHECK(atBase == 1);
    // The seam where the shaft meets the flange's top: a circle of radius 12 round the axis.
    bool seam = false;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        ON_Arc arc;
        if (std::abs(e.PointAtStart().z - 5) < 1e-6 && e.IsArc(nullptr, &arc, 1e-7) && std::abs(arc.Radius() - 12) < 1e-7 &&
            arc.Center().DistanceTo(P(0, 0, 5)) < 1e-7)
            seam = true;
    }
    std::printf("    faces %d, base faces %d, true seam %d\n", b.m_F.Count(), atBase, int(seam));
    CHECK(seam);
}

// push_face's stretch of a box with rounded upright edges: each round stays one face (it was cut into three).
TEST(occt_b32_stretch_keeps_rounds_whole)
{
    auto b = box(0, 0, 0, 40, 30, 20);
    std::vector<int> upright;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_3dVector d = b->m_E[i].PointAtEnd() - b->m_E[i].PointAtStart();
        if (std::abs(d.z) > 1) upright.push_back(i);
    }
    auto r = dn::occt::roundEdges(*b, upright, 2, false, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    const int before = r.brep->m_F.Count();
    const dn::MoveFacesResult s = dn::occt::stretchSolid(*r.brep, ON_Plane(P(0, 0, 19), ON_3dVector::ZAxis), 10, kTol);
    std::printf("    faces %d -> %d (%s)\n", before, s.brep ? s.brep->m_F.Count() : -1, s.why.c_str());
    CHECK(s.brep && s.brep->m_F.Count() == before);
}
