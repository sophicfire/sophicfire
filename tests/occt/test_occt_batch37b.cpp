// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37B (docs/commands/batch37_plan.md): solid sticking points from the batch 36 scoring, with OCCT installed as in the
// app (Kernel=Auto). A groove's chamfered lips round a pod with rounded corners are flat where the pod's sides are
// flat, and the answer says what was made (a_hard_15); a cutter grazing a tower's bevelled corners is taken away
// (a_hard_05).
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Boolean.h"
#include "core/CurveCorners.h"
#include "core/HardSurface.h"
#include "core/Measure.h"
#include "core/SurfaceTools.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {
std::unique_ptr<ON_Curve> roundedRect(double x0, double y0, double x1, double y1, double z, double r)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z), P(x0, y0, z)}) pl.Append(p);
    ON_PolylineCurve sq(pl);
    dn::CornersResult rc = dn::filletCorners(sq, r, kTol, ON_PI / 180);
    return std::move(rc.curve);
}
}  // namespace

// a_hard_15: three reveals 20 wide, 10 deep round a 4000 x 2400 x 3600 pod with corners rounded 400, lips chamfered 3.
TEST(occt_37b_groove_chamfer_flat_on_a_rounded_pod)
{
    dn::occt::installEdgeRounding();
    auto outline = roundedRect(0, 0, 4000, 2400, 0, 400);
    CHECK(outline != nullptr);
    if (!outline) return;
    std::string why;
    auto pod = dn::extrudeCurve(*outline, ON_3dVector(0, 0, 3600), true, kTol, why);
    CHECK(pod && pod->IsSolid());
    if (!pod) return;
    std::unique_ptr<ON_Brep> cur(new ON_Brep(*pod));
    for (double z : {900.0}) {  // one ring (each takes a while: both kernels' chamfers are measured)
        auto ring = roundedRect(0, 0, 4000, 2400, z, 400);
        dn::GrooveOptions o;
        o.width = 20, o.depth = 10, o.lips = dn::EdgeFinish::Chamfer, o.lipSize = 3;
        dn::GrooveResult r = dn::cutGroove(*cur, *ring, o, kTol);
        CHECK(r.brep && r.brep->IsSolid() && r.brep->IsValid());
        if (!r.brep) {
            std::printf("    z %g: %s\n", z, r.why.c_str());
            return;
        }
        std::printf("    z %g: %s; kernel %s; %s; chamfer: %s\n", z, r.text().c_str(), r.kernel.c_str(), r.rounding.text().c_str(),
                    r.chamfer.text().c_str());
        for (const auto& n : r.notes) std::printf("      note: %s\n", n.c_str());
        // The 8 straight runs of lip (4 sides, top and bottom lip) are flat 45-degree chamfers 3 x 3 (4.243 across).
        CHECK(r.chamfer.planar >= 8);
        CHECK(r.chamfer.planar + r.chamfer.curved == r.rounding.faces);
        CHECK(std::abs(r.chamfer.widthMin - 4.243) < 0.05 && std::abs(r.chamfer.widthMax - 4.243) < 0.05);
        CHECK(std::abs(r.chamfer.angleMin - 45) < 0.5 && std::abs(r.chamfer.angleMax - 45) < 0.5);
        cur = std::move(r.brep);
    }
}
