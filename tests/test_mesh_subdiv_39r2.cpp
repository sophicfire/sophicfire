// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39R2 (docs/commands/batch39_plan.md): what 39R left — Crease Angle on the user's graph, Loop on the thickened
// frame, Thicken's ground ring.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <memory>
#include <set>
#include <string>

#include "core/MeshFromCurves.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/PolyMesh.h"
#include "testing.h"

using namespace dn;

namespace {

ON_3dPoint P39r2(double x, double y, double z) { return ON_3dPoint(x, y, z); }

// The user's 30 lines (as tests/test_mesh_subdiv_39r.cpp has them).
std::vector<ON_Line> userLines39r2()
{
    const ON_3dPoint A(6.09569, 12.9857, 27.775);
    const std::vector<ON_3dPoint> bottom = {P39r2(-14.0808, 27.8446, 0), P39r2(-36.0958, 6.38155, 0), P39r2(-7.0886, -20.3465, 0),
                                            P39r2(25.6099, -11.9739, 0), P39r2(34.9174, 12.0922, 0), P39r2(25.156, 27.3672, 0)};
    const std::vector<ON_3dPoint> top = {P39r2(-14.0808, 38.0194, 10.4023), P39r2(-55.4034, 6.38155, 26.1098), P39r2(-7.0886, -20.3465, 22.4975),
                                         P39r2(25.6099, -23.4911, 23.0574), P39r2(49.9742, 12.0922, 24.5574),   P39r2(25.156, 37.049, 26.1098)};
    std::vector<ON_Line> out;
    for (const auto* ring : {&bottom, &top})
        for (size_t i = 0; i < ring->size(); ++i) out.emplace_back((*ring)[i], (*ring)[(i + 1) % ring->size()]);
    for (const ON_3dPoint& t : top) out.emplace_back(A, t);
    const std::vector<std::pair<ON_3dPoint, ON_3dPoint>> lines = {
        {top[3], bottom[2]}, {top[3], bottom[3]}, {top[4], bottom[4]}, {bottom[3], top[4]}, {top[5], bottom[4]}, {top[5], bottom[5]},
        {top[0], bottom[0]}, {top[1], bottom[1]}, {top[2], bottom[2]}, {top[2], bottom[1]}, {bottom[1], top[0]}, {top[0], bottom[5]}};
    for (const auto& [a, b] : lines) out.emplace_back(a, b);
    return out;
}

PolyMesh userSolid39r2(FrameJoints joints, ThickenReport* rep = nullptr)
{
    const LinesMesh r = meshFromLines(userLines39r2(), ON_3dVector::ZAxis, 0.001);
    const PolyMesh frames = frameFaces(polyFromMesh(r.mesh), std::vector<double>{2.8}, false, nullptr, nullptr, joints);
    return thicken(frames, std::vector<double>{3.31}, false, rep);
}

struct Solid39r2 {
    int naked = 0, over = 0;
    double volume = 0, thinnest = 0, thinShare = 0;
    size_t crossings = 0;
    bool checked = false;
    ON_3dPoint at;
    std::vector<ON_3dPoint> where;
};

Solid39r2 measure39r2(const PolyMesh& pm, const std::string& what)
{
    Solid39r2 s;
    const PolyEdges e = polyEdges(pm);
    for (const auto& fs : e.faces) {
        if (fs.size() > 2) ++s.over;
        if (fs.size() == 1) ++s.naked;
    }
    const ON_Mesh m = meshFromPoly(pm);
    s.volume = meshSignedVolume(m);
    s.where = meshSelfIntersections(m, 0.001, 50, &s.checked);
    s.crossings = s.where.size();
    auto g = std::make_shared<ON_Mesh>(m);
    const WallResult w = thinnestWall(g, 3.31 / 2);
    s.thinnest = w.measured ? w.thinnest : -1;
    if (!w.measured) std::printf("  not measured: %s\n", w.why.c_str());
    s.at = w.at;
    s.thinShare = w.thinShare;
    std::printf("  39R2 %s: %d faces, naked %d, over %d, volume %.1f, crossings %zu, thinnest %.3f at (%.2f, %.2f, %.2f), thin %.2f%%\n",
                what.c_str(), m.m_F.Count(), s.naked, s.over, s.volume, s.crossings, s.thinnest, s.at.x, s.at.y, s.at.z, s.thinShare * 100);
    return s;
}

bool printable39r2(const Solid39r2& s) { return s.naked == 0 && s.over == 0 && s.volume > 0 && s.checked && s.crossings == 0; }

}  // namespace

// Item 1: Crease Angle 60 on the user's graph. Before card 39R2 every level of all three crossed itself (50 crossings
// or more from Level 1 on: on the long creases of Point joints the curve rule moves points 5 to 6 units, more than the
// 3.31 walls). Now each level's crossing faces are drawn back towards the plain split: Loop clean at every level,
// Catmull-Clark and Doo-Sabin clean at Level 1 (their Levels 2 and 3 still cross: see the plan's 39R2 section).
TEST(mesh_subdiv_39r2_1_creases_user_graph)
{
    for (FrameJoints joints : {FrameJoints::Point, FrameJoints::Node}) {
        const std::string jn = joints == FrameJoints::Node ? "node" : "point";
        const PolyMesh solid = userSolid39r2(joints);
        CHECK(printable39r2(measure39r2(catmullClark(solid, 1, false, 60), "cc L1 crease 60 " + jn)));
        CHECK(printable39r2(measure39r2(dooSabin(solid, 1, false, 60), "ds L1 crease 60 " + jn)));
        for (int lvl = 1; lvl <= 3; ++lvl)
            CHECK(printable39r2(measure39r2(loopSubdivide(solid, lvl, false, 60), "loop L" + std::to_string(lvl) + " crease 60 " + jn)));
    }
}

// Items 2 and 3: the thinnest walls on the user's graph without creases (Level 3), as left. With Point joints the
// thin spots sit on the sharp edges where the walls along the open ground ring meet a layer (Thicken 0.19, Loop 0.43,
// Catmull-Clark 0.97, Doo-Sabin 0.98); with Joints Node Thicken and Loop are above 1 (the recommended way, in the
// guides).
TEST(mesh_subdiv_39r2_2_thinnest_node)
{
    const PolyMesh node = userSolid39r2(FrameJoints::Node);
    const Solid39r2 t = measure39r2(node, "thicken node");
    const Solid39r2 lp = measure39r2(loopSubdivide(node, 3, false), "loop L3 node");
    CHECK(printable39r2(t) && printable39r2(lp));
    CHECK(t.thinnest > 1 && lp.thinnest > 1);
}

// Item 4 is in tests/test_blocks.cpp (blocks_3_block_edit_one_undo).
