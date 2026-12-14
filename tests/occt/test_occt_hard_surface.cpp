// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34D (docs/commands/ai_freeform.md, 硬表面) with OCCT rounding the edges, as the app does (Kernel=Auto): a groove's
// lips filleted and chamfered where they turn corners (a groove ending inside a face: its opening is a ring with inner
// corners), the parting line round a rounded block with its lips filleted, a box boss's foot filleted by
// BooleanUnion Fillet=, a recess's rim and floor rounded, and FilletChain's radius spread along the edges round a face.
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Boolean.h"
#include "core/CurveCorners.h"
#include "core/FilletEdge.h"
#include "core/HardSurface.h"
#include "core/SurfaceTools.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {
int edgeNear(const ON_Brep& b, const ON_3dPoint& m)
{
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].PointAt(b.m_E[e].Domain().Mid()).DistanceTo(m) < 1e-6) return e;
    return -1;
}
}  // namespace

TEST(occt_hard_groove_lips_with_corners)
{
    dn::occt::installEdgeRounding();
    auto b = box(0, 0, 0, 20, 10, 10);
    ON_LineCurve path(P(4, 5, 10), P(16, 5, 10));
    for (dn::EdgeFinish f : {dn::EdgeFinish::Fillet, dn::EdgeFinish::Chamfer}) {
        dn::GrooveOptions o;
        o.width = 2, o.depth = 1, o.lips = f, o.lipSize = 0.3, o.floorRadius = 0.2;
        const dn::GrooveResult r = dn::cutGroove(*b, path, o, kTol);
        CHECK(r.brep && r.brep->IsSolid() && r.brep->IsValid());
        if (!r.brep) {
            std::printf("    groove lips %s: %s\n", dn::edgeFinishName(f), r.why.c_str());
            continue;
        }
        std::printf("    groove lips %s: %s; kernel %s; %s\n", dn::edgeFinishName(f), r.text().c_str(), r.kernel.c_str(), r.rounding.text().c_str());
        CHECK(r.kernel.find("OCCT") != std::string::npos);
        CHECK(r.lipEdges == 4 && r.rounding.faces >= 4);
        CHECK(std::abs(r.widthMin - 2) < 0.01 && std::abs(r.depthMin - 1) < 0.01);
        if (f == dn::EdgeFinish::Fillet) CHECK(std::abs(r.rounding.radiusMin - 0.2) < 0.01 && r.rounding.g1 > 0);
    }
}

TEST(occt_hard_parting_line_lips)
{
    dn::occt::installEdgeRounding();
    auto b = box(0, 0, 0, 20, 20, 10);
    std::vector<int> ups;
    for (const ON_3dPoint& m : {P(0, 0, 5), P(20, 0, 5), P(20, 20, 5), P(0, 20, 5)}) ups.push_back(edgeNear(*b, m));
    auto block = dn::filletEdges(*b, ups, 2, kTol);
    CHECK(block.brep != nullptr);
    if (!block.brep) return;
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(0, 0, 5), P(20, 0, 5), P(20, 20, 5), P(0, 20, 5), P(0, 0, 5)}) pl.Append(p);
    ON_PolylineCurve sq(pl);
    const dn::CornersResult rc = dn::filletCorners(sq, 2, kTol, ON_PI / 180);
    dn::GrooveOptions o;
    o.width = 1, o.depth = 0.5, o.lips = dn::EdgeFinish::Fillet, o.lipSize = 0.15;
    const dn::GrooveResult r = dn::cutGroove(*block.brep, *rc.curve, o, kTol);
    CHECK(r.brep && r.brep->IsSolid());
    if (!r.brep) {
        std::printf("    parting line: %s\n", r.why.c_str());
        return;
    }
    std::printf("    parting line: %s; kernel %s; %s\n", r.text().c_str(), r.kernel.c_str(), r.rounding.text().c_str());
    CHECK(r.facesCrossed == 8 && r.rounding.faces > 0 && std::abs(r.rounding.radiusMin - 0.15) < 0.01);
    CHECK(std::abs(r.widthMin - 1) < 0.02 && std::abs(r.depthMin - 0.5) < 0.02);
}

TEST(occt_hard_boolean_box_boss_filleted)
{
    dn::occt::installEdgeRounding();
    auto plate = box(0, 0, 0, 30, 20, 4), boss = box(10, 5, 2, 20, 15, 10);
    dn::BooleanResult u = dn::booleanSolids(*plate, *boss, dn::BooleanOp::Union, kTol);
    CHECK(u.breps.size() == 1);
    if (u.breps.size() != 1) return;
    const std::vector<int> seams = dn::edgesWhereMet(*u.breps[0], {plate.get(), boss.get()}, kTol);
    CHECK(seams.size() == 4);
    dn::EdgeRoundResult f = dn::finishEdges(*u.breps[0], seams, dn::EdgeFinish::Fillet, 1, kTol);
    CHECK(f.brep && f.failed.empty() && f.kernel == "OCCT");
    if (!f.brep) return;
    const dn::RoundingReport rep = dn::roundingReport(*u.breps[0], *f.brep, kTol);
    std::printf("    box boss foot: %s\n", rep.text().c_str());
    CHECK(rep.faces >= 4 && std::abs(rep.radiusMin - 1) < 0.01 && rep.g1 > 0);
}

TEST(occt_hard_recess_rim_and_floor)
{
    dn::occt::installEdgeRounding();
    auto b = box(0, 0, 0, 20, 10, 10);
    const int top = topFace(*b);
    dn::RecessOptions o;
    o.depth = 2, o.margin = 2, o.draft = 5, o.rim = dn::EdgeFinish::Chamfer, o.rimSize = 0.3, o.floorRadius = 0.5;
    const dn::RecessResult r = dn::recessFace(*b, top, nullptr, o, kTol);
    CHECK(r.brep && r.brep->IsSolid());
    if (!r.brep) {
        std::printf("    recess: %s\n", r.why.c_str());
        return;
    }
    std::printf("    recess: %s; kernel %s; %s\n", r.text().c_str(), r.kernel.c_str(), r.rounding.text().c_str());
    CHECK(std::abs(r.depthMeasured - 2) < 0.01 && r.rimEdges == 4 && r.rounding.faces >= 8);
}

TEST(occt_hard_fillet_chain_variable)
{
    dn::occt::installEdgeRounding();
    auto b = box(0, 0, 0, 20, 10, 10);
    const int top = topFace(*b);
    const std::vector<int> ring = dn::faceLoopEdges(*b, top);
    CHECK(ring.size() == 4);
    // One edge, then the tangent chain is itself: 1 at its start to 3 at its end.
    const std::vector<int> one = {ring[0]};
    dn::EdgeRoundResult f = dn::shapeEdges(*b, dn::chainShapes(*b, one, {1, 3}), false, kTol);
    CHECK(f.brep && f.failed.empty());
    if (!f.brep) {
        std::printf("    variable: %s\n", f.why.empty() ? "" : f.why[0].c_str());
        return;
    }
    const dn::RoundingReport rep = dn::roundingReport(*b, *f.brep, kTol);
    std::printf("    variable chain: %s\n", rep.text().c_str());
    CHECK(rep.faces >= 1 && rep.radiusMin > 0.9 && rep.radiusMin < 1.1);
    // Between the constant 1 and constant 3 fillets of the same edge.
    auto r1 = dn::roundEdges(*b, one, 1, false, kTol), r3 = dn::roundEdges(*b, one, 3, false, kTol);
    if (r1.brep && r3.brep) {
        const double v = dn::meshVolume(*f.brep), v1 = dn::meshVolume(*r1.brep), v3 = dn::meshVolume(*r3.brep);
        std::printf("    volumes: r1 %.3f, variable %.3f, r3 %.3f\n", v1, v, v3);
        CHECK(v < v1 - 0.5 && v > v3 + 0.5);
    }
}
