// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ON_Brep -> OCCT -> ON_Brep (docs/commands/occt_boolean_fillet.md, acceptance row 1): volume, face and edge counts
// unchanged. Built only with OCCT (dnurbs_occt_tests).
#include <cmath>
#include <cstdio>

#include "core/Measure.h"
#include "occt/OcctConvert.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

// Round trip of one solid: the OCCT shape is valid and closed with OCCT's volume, and the brep back is a valid solid
// with the same faces, edges and volume.
void roundTrip(const ON_Brep* b, const char* name)
{
    CHECK(b != nullptr);
    if (!b) return;
    CHECK(b->IsValid() && b->IsSolid());
    std::string why;
    const TopoDS_Shape s = dn::occt::toShape(*b, why);
    if (s.IsNull()) std::printf("  %s to OCCT: %s\n", name, why.c_str());
    CHECK(!s.IsNull());
    if (s.IsNull()) return;
    CHECK(dn::occt::shapeValid(s));
    CHECK(dn::occt::shapeClosedSolid(s));
    CHECK(dn::occt::shapeFaceCount(s) == b->m_F.Count());
    CHECK(dn::occt::shapeEdgeCount(s) == b->m_E.Count());
    const double v0 = dn::brepVolume(*b).value;
    const double vo = dn::occt::shapeVolume(s);
    auto back = dn::occt::toBreps(s, why);
    if (back.size() != 1) std::printf("  %s back from OCCT: %s\n", name, why.c_str());
    CHECK(back.size() == 1);
    if (back.size() != 1) return;
    const ON_Brep& r = *back[0];
    CHECK(r.IsValid());
    CHECK(r.IsSolid());
    CHECK(r.m_F.Count() == b->m_F.Count());
    CHECK(r.m_E.Count() == b->m_E.Count());
    const double v1 = dn::brepVolume(r).value;
    std::printf("  %-14s faces %d edges %d  volume %.9f  OCCT %.9f  back %.9f  (rel. %.1e)\n", name, b->m_F.Count(),
                b->m_E.Count(), v0, vo, v1, std::abs(v1 - v0) / v0);
    CHECK(std::abs(v1 - v0) < 1e-6 * v0);
    CHECK(std::abs(vo - v0) < 1e-6 * v0);
}

}  // namespace

TEST(occt_round_trip_box) { roundTrip(box(0, 0, 0, 10, 6, 4).get(), "box"); }

TEST(occt_round_trip_cylinder) { roundTrip(cylinder(ON_Plane(P(1, 2, 0), ON_3dVector::ZAxis), 3, 7).get(), "cylinder"); }

TEST(occt_round_trip_sphere) { roundTrip(sphere(5, P(1, 1, 1)).get(), "sphere"); }

TEST(occt_round_trip_plate_with_hole) { roundTrip(plateWithHole().get(), "plate+hole"); }

TEST(occt_round_trip_loft_solid) { roundTrip(loftSolid().get(), "loft solid"); }

TEST(occt_round_trip_rounded_slab) { roundTrip(roundedSlab().get(), "rounded slab"); }
