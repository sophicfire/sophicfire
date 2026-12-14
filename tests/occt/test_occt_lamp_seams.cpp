// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Found while building a lamp from a reference image (docs/建模逻辑示例, 2026-11-21): a post with side arms, their seams
// rounded. (1) A seam that crosses the post's own seam line: OCCT's result came back "not valid" (a seam curve not on
// the face's boundary) — now its curves are put back on the boundary. (2) Several separate seams rounded together that
// neither kernel did at once — now they are rounded one chain at a time. (3) A failed OCCT fillet no longer crashes.
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Boolean.h"
#include "core/HardSurface.h"
#include "core/SolidKernel.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {
// A post along z (its seam line on +x) with arms along x, y ... at the heights given.
std::unique_ptr<ON_Brep> postWithArms(const std::vector<std::pair<double, double>>& armAngleAndHeight, double armR,
                                      std::vector<std::unique_ptr<ON_Brep>>& parts)
{
    parts.clear();
    parts.push_back(cylinder(ON_xy_plane, 50, 600));
    for (const auto& [deg, z] : armAngleAndHeight) {
        const double a = deg * ON_PI / 180;
        const ON_3dVector dir(std::cos(a), std::sin(a), 0);
        ON_Plane base(ON_3dPoint(0, 0, z), dir);
        parts.push_back(cylinder(base, armR, 120));
    }
    std::unique_ptr<ON_Brep> cur(parts[0]->Duplicate());
    for (size_t i = 1; i < parts.size(); ++i) {
        dn::BooleanResult u = dn::booleanSolids(*cur, *parts[i], dn::BooleanOp::Union, kTol);
        if (u.breps.size() != 1) return nullptr;
        cur = std::move(u.breps[0]);
    }
    return cur;
}
}  // namespace

TEST(occt_lamp_seam_across_the_posts_seam_line)
{
    dn::occt::installEdgeRounding();
    std::vector<std::unique_ptr<ON_Brep>> parts;
    auto u = postWithArms({{0, 300}}, 35, parts);  // the arm straddles the post's seam line (+x)
    CHECK(u != nullptr);
    if (!u) return;
    std::vector<const ON_Brep*> in;
    for (const auto& p : parts) in.push_back(p.get());
    const std::vector<int> seams = dn::edgesWhereMet(*u, in, kTol);
    CHECK(!seams.empty());
    dn::EdgeRoundResult f = dn::finishEdges(*u, seams, dn::EdgeFinish::Fillet, 8, kTol);
    std::printf("    seam across the seam line: kernel %s, %zu failed%s%s\n", f.kernel.c_str(), f.failed.size(),
                f.fallback.empty() ? "" : "; ", f.fallback.c_str());
    CHECK(f.brep && f.failed.empty() && f.brep->IsValid() && f.brep->IsSolid());
}

TEST(occt_lamp_three_separate_seams)
{
    dn::occt::installEdgeRounding();
    std::vector<std::unique_ptr<ON_Brep>> parts;
    auto u = postWithArms({{30, 450}, {150, 300}, {270, 150}}, 40, parts);
    CHECK(u != nullptr);
    if (!u) return;
    std::vector<const ON_Brep*> in;
    for (const auto& p : parts) in.push_back(p.get());
    const std::vector<int> seams = dn::edgesWhereMet(*u, in, kTol);
    CHECK(seams.size() >= 3);
    // One chain at a time, each with whichever kernel does it.
    dn::EdgeRoundResult c = dn::roundByChains(*u, seams, 10, false, kTol);
    std::printf("    three seams one chain at a time: kernel %s, %zu failed\n", c.kernel.c_str(), c.failed.size());
    CHECK(c.brep && c.failed.empty() && c.brep->IsValid() && c.brep->IsSolid());
    // And through the usual entry (Auto): done, together or by chains.
    dn::EdgeRoundResult a = dn::roundEdges(*u, seams, 10, false, kTol, dn::SolidKernel::Auto);
    CHECK(a.brep && a.failed.empty());
}

TEST(occt_lamp_failed_fillet_does_not_crash)
{
    dn::occt::installEdgeRounding();
    std::vector<std::unique_ptr<ON_Brep>> parts;
    auto u = postWithArms({{0, 300}}, 35, parts);
    CHECK(u != nullptr);
    if (!u) return;
    std::vector<const ON_Brep*> in;
    for (const auto& p : parts) in.push_back(p.get());
    const std::vector<int> seams = dn::edgesWhereMet(*u, in, kTol);
    // A radius far too large for the post: OCCT fails; asking which chains failed used to read freed data.
    dn::EdgeRoundResult f = dn::roundEdges(*u, seams, 400, false, kTol, dn::SolidKernel::OCCT);
    CHECK(!f.brep || !f.failed.empty());
}
