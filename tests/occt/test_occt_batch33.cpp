// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33C (docs/commands/ai_native_intents.md, card 33C): push_face's OCCT stretch leaves the sides' edges whole. The
// solid was cut below the face and sewn again, and the upright edges stayed in pieces where it had been cut (a stretched
// box said 33 edges and 26 vertices for 9 faces). Built only with OCCT.
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#include "core/DirectEdit.h"
#include "occt/OcctFillet.h"
#include "occt/OcctStretch.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

TEST(occt_b33_stretch_edges_whole)
{
    dn::occt::installDirectEdit();
    // A 40 x 30 x 20 box with its four upright edges rounded: 10 faces, 24 edges, 16 vertices.
    auto b = box(0, 0, 0, 40, 30, 20);
    std::vector<int> upright;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_3dVector d = b->m_E[i].PointAtEnd() - b->m_E[i].PointAtStart();
        if (std::abs(d.z) > 1) upright.push_back(i);
    }
    auto r = dn::occt::roundEdges(*b, upright, 2, false, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    int top = -1;
    for (int i = 0; i < r.brep->m_F.Count(); ++i)
        if (r.brep->m_F[i].BoundingBox().m_min.z > 19.999) top = i;
    CHECK(top >= 0);
    dn::FaceDrag d;
    d.kind = dn::FaceDrag::Kind::Push;
    d.distance = 10;
    const dn::FaceDragResult s = dn::dragFaces(*r.brep, {top}, d, kTol);
    CHECK(s.brep != nullptr);
    if (!s.brep) return;
    const ON_BoundingBox bb = s.brep->BoundingBox();
    std::printf("    %s: faces %d, edges %d, vertices %d (before: %d, %d, %d), z %g..%g\n", s.how.c_str(), s.brep->m_F.Count(), s.brep->m_E.Count(),
                s.brep->m_V.Count(), r.brep->m_F.Count(), r.brep->m_E.Count(), r.brep->m_V.Count(), bb.m_min.z, bb.m_max.z);
    CHECK(s.how == "stretch");
    CHECK(s.brep->IsSolid() && s.brep->IsValid());
    CHECK(s.brep->m_F.Count() == r.brep->m_F.Count());
    CHECK(s.brep->m_E.Count() == r.brep->m_E.Count());
    CHECK(s.brep->m_V.Count() == r.brep->m_V.Count());
    double topZ = -1;
    for (int i = 0; i < s.brep->m_V.Count(); ++i) topZ = std::max(topZ, s.brep->m_V[i].point.z);
    CHECK(std::abs(topZ - 30) < 1e-6);
}
