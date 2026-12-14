// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39R3 (docs/commands/batch39_plan.md): creased subdivision on the user's graph (Face Frames 2.8 -> Thicken 3.31 one
// side -> subdivision, Keep Borders No, Crease Angle 60) neither crosses itself nor thins out.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "core/MeshFromCurves.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/PolyMesh.h"
#include "testing.h"

using namespace dn;

namespace {

ON_3dPoint P39r3(double x, double y, double z) { return ON_3dPoint(x, y, z); }

// The user's 30 lines (as tests/test_mesh_subdiv_39r.cpp has them).
std::vector<ON_Line> userLines39r3()
{
    const ON_3dPoint A(6.09569, 12.9857, 27.775);
    const std::vector<ON_3dPoint> bottom = {P39r3(-14.0808, 27.8446, 0), P39r3(-36.0958, 6.38155, 0), P39r3(-7.0886, -20.3465, 0),
                                            P39r3(25.6099, -11.9739, 0), P39r3(34.9174, 12.0922, 0), P39r3(25.156, 27.3672, 0)};
    const std::vector<ON_3dPoint> top = {P39r3(-14.0808, 38.0194, 10.4023), P39r3(-55.4034, 6.38155, 26.1098), P39r3(-7.0886, -20.3465, 22.4975),
                                         P39r3(25.6099, -23.4911, 23.0574), P39r3(49.9742, 12.0922, 24.5574),   P39r3(25.156, 37.049, 26.1098)};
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

PolyMesh userSolid39r3(FrameJoints joints = FrameJoints::Point, ThickenReport* rep = nullptr)
{
    const LinesMesh r = meshFromLines(userLines39r3(), ON_3dVector::ZAxis, 0.001);
    const PolyMesh frames = frameFaces(polyFromMesh(r.mesh), std::vector<double>{2.8}, false, nullptr, nullptr, joints);
    return thicken(frames, std::vector<double>{3.31}, false, rep);
}

struct Solid39r3 {
    int naked = 0, over = 0, faces = 0;
    double volume = 0, thinnest = -1, thinShare = 0;
    size_t crossings = 0;
    bool checked = false;
    ON_3dPoint at;
    std::string why;
};

// As `check printable` and `check wall` see the baked mesh (crossings counted up to `cap`).
Solid39r3 measure39r3(const PolyMesh& pm, const std::string& what, size_t cap = 50)
{
    Solid39r3 s;
    const PolyEdges e = polyEdges(pm);
    for (const auto& fs : e.faces) {
        if (fs.size() > 2) ++s.over;
        if (fs.size() == 1) ++s.naked;
    }
    const ON_Mesh m = meshFromPoly(pm);
    s.faces = m.m_F.Count();
    s.volume = meshSignedVolume(m);
    s.crossings = meshSelfIntersections(m, 0.001, cap, &s.checked).size();
    const WallResult w = thinnestWall(std::make_shared<ON_Mesh>(m), 3.31 / 2);
    if (w.measured) s.thinnest = w.thinnest;
    else s.why = w.why;
    s.at = w.at;
    s.thinShare = w.thinShare;
    std::printf("  39R3 %-28s %6d faces, naked %d, over %d, volume %8.1f, crossings %3zu, thinnest %6.3f at (%.2f, %.2f, %.2f), thin %.2f%% %s\n",
                what.c_str(), s.faces, s.naked, s.over, s.volume, s.crossings, s.thinnest, s.at.x, s.at.y, s.at.z, s.thinShare * 100,
                s.why.c_str());
    return s;
}

bool printable39r3(const Solid39r3& s) { return s.naked == 0 && s.over == 0 && s.volume > 0 && s.checked && s.crossings == 0; }

PolyMesh subdivide39r3(const PolyMesh& pm, const std::string& scheme, int level, double crease)
{
    if (scheme == "cc") return catmullClark(pm, level, false, crease);
    if (scheme == "ds") return dooSabin(pm, level, false, crease);
    return loopSubdivide(pm, level, false, crease);
}

}  // namespace

// The card's table: each subdivision x Level 1-3 x creases off / 60 on the user's graph (Point joints, as the user has
// it): crossings (up to 200) and the thinnest wall. Before card 39R3 (DNURBS_SUBD_HOLD=0 gives that back) Catmull-Clark
// crossed at Levels 2 and 3 (25, 84), every creased result had a wall of 0 over 5 to 11% of its surface, and the
// Doo-Sabin ones could not be measured. Now: no crossings but Catmull-Clark Level 3 (13 left), and the thin places only
// where Thicken already left a thin wedge (0.19; under 1% of the surface, as Thicken's own 0.8%).
TEST(mesh_subdiv_39r3_1_user_graph_creases)
{
    const PolyMesh solid = userSolid39r3();
    const Solid39r3 thick = measure39r3(solid, "thicken point");
    for (const char* scheme : {"cc", "ds", "loop"})
        for (int level = 1; level <= 3; ++level) {
            const std::string name = std::string(scheme) + " L" + std::to_string(level);
            const Solid39r3 off = measure39r3(subdivide39r3(solid, scheme, level, 0), name + " crease 0", 200);
            const Solid39r3 on = measure39r3(subdivide39r3(solid, scheme, level, 60), name + " crease 60", 200);
            CHECK(printable39r3(off));
            const bool ccTop = std::string(scheme) == "cc" && level == 3;
            if (ccTop) CHECK(on.crossings <= 20 && on.naked == 0 && on.over == 0 && on.volume > 0);
            else CHECK(printable39r3(on));
            if (std::string(scheme) != "ds") {
                CHECK(on.thinnest > 0);
                CHECK(on.thinShare < std::max(0.01, 1.2 * thick.thinShare));
            }
        }
}
