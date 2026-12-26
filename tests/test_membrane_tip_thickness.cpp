// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// A membrane with a thickness, at its tips (docs/commands/membrane.md, section 10). The user, 2026-12-26: "这种尖在加厚
// 度的时候，底下那层就会穿出来。" Their membrane: a sheet of one face, an anchor drawn up to a point that leans out over
// the cloth round it, Thickness=2. The two sides were made along the average of the faces round each point; at a
// leaning tip that average faced away from one of them (their two tips: -0.51 and -0.07 against that face), so the
// lower side's tip went out through that face of the upper side: the smooth surface cut through itself in 22 to 56
// places at every thickness from 0.1 on, and in none without a thickness.
#include <cmath>
#include <memory>
#include <string>

#include "core/Membrane.h"
#include "core/MeshHealth.h"
#include "core/ModelCheck.h"
#include "core/QuadRemesh.h"
#include "core/SubD.h"
#include "testing.h"

namespace {

using namespace dn;

ON_Mesh sheet(int nx, int ny, double cell)
{
    ON_Mesh m;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m.SetVertex(m.VertexCount(), ON_3dPoint(i * cell, j * cell, 0));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) m.SetQuad(m.FaceCount(), j * (nx + 1) + i, j * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i);
    return m;
}

// Where the smooth surface of the SubD result, and the mesh result, cut through themselves.
struct Cuts {
    size_t subd = 0, mesh = 0;
    bool made = false;
};
Cuts cutsOf(const MembraneModel& m, int result, double thickness)
{
    Cuts c;
    const MembraneShape s = relaxMembrane(m);
    const MembraneShape r = membraneResult(m, s, result);
    const auto subd = membraneSubD(r, thickness);
    if (!subd) return c;
    c.made = true;
    bool checked = false;
    c.subd = meshSelfIntersections(subdSurfaceMesh(*subd, 3), 1e-6, 5000, &checked).size();
    c.made = c.made && checked;
    c.mesh = meshSelfIntersections(membraneMesh(s, thickness), 1e-6, 5000, &checked).size();
    c.made = c.made && checked;
    return c;
}

// The longest and the shortest of what the points go by, and how many are not their normal's length.
struct Lengths {
    double longest = 0, shortest = 1e9;
    int changed = 0;
};
Lengths lengthsOf(const MembraneShape& s)
{
    Lengths l;
    for (const ON_3dVector& n : thicknessNormals(s.x, s.faces)) {
        l.longest = std::max(l.longest, n.Length()), l.shortest = std::min(l.shortest, n.Length());
        l.changed += std::abs(n.Length() - 1) > 1e-9;
    }
    return l;
}

}  // namespace

// The user's case: a sheet of one face, anchors drawn up to tips that lean out over the cloth. (Made the way it was
// before, along the normals alone, these two tips' SubD cut through itself in 26, 22 and 8 places at Thickness 0.1, 0.5
// and 1, and the mesh in 12 to 14 at every thickness.)
TEST(membrane_tip_thickness_leaning_tips)
{
    MembraneModel m = membraneOf(sheet(1, 1, 70), 1);
    anchorCorners(m);
    CHECK(m.faces.size() == 1 && m.anchors.size() == 4);
    if (m.anchors.size() != 4) return;
    m.s.density = 8, m.s.elasticity = 40;
    m.anchors.push_back({0, 0.75, 0.30, ON_3dPoint(66, 0, 31)});  // from (52.5, 21, 0): up 31, and 25 aside (theirs: 31 and 23)
    m.anchors.push_back({0, 0.22, 0.35, ON_3dPoint(2, 8, 22)});   // from (15.4, 24.5, 0): up 22, and 21 aside
    const MembraneShape s = relaxMembrane(m);
    const MembraneShape r = membraneResult(m, s, 8);
    // The case is the one meant: at the tips the points go another way than their normals, and farther.
    const Lengths cloth = lengthsOf(s), net = lengthsOf(r);
    std::printf("    leaning tips: the cloth's points go by %.3f to %.3f (%d not by 1), the result's by %.3f to %.3f (%d)\n", cloth.shortest, cloth.longest, cloth.changed, net.shortest, net.longest, net.changed);
    CHECK(net.changed >= 2 && net.longest > 1.5 && net.longest <= 2 + 1e-9 && net.shortest >= 1 - 1e-9);
    for (int result : {8, 4})
        for (double thickness : {0.1, 0.5, 1.0, 2.0, 4.0}) {
            const Cuts c = cutsOf(m, result, thickness);
            std::printf("    leaning tips, ResultDensity %d, Thickness %g: the SubD cuts through itself in %zu places, the mesh in %zu\n", result, thickness, c.subd, c.mesh);
            CHECK(c.made && c.subd == 0 && c.mesh == 0);
        }
    // Without a thickness nothing is changed: one sheet.
    const auto thin = membraneSubD(r, 0);
    CHECK(thin && meshSelfIntersections(subdSurfaceMesh(*thin, 3), 1e-6, 5000).empty());
}

// A corner of the sheet drawn up and in over the cloth: a tip on the rim.
TEST(membrane_tip_thickness_a_corner_drawn_up)
{
    MembraneModel m = membraneOf(sheet(2, 2, 35), 1);
    anchorCorners(m);
    CHECK(m.faces.size() == 4 && m.anchors.size() == 4);
    if (m.anchors.size() != 4) return;
    m.s.density = 8, m.s.elasticity = 40;
    int moved = 0;
    for (MembraneAnchor& a : m.anchors)
        if (a.at.DistanceTo(ON_3dPoint(70, 70, 0)) < 1e-6) a.at = ON_3dPoint(52, 55, 45), ++moved;
    CHECK(moved == 1);
    for (int result : {4, 2})
        for (double thickness : {0.5, 1.0, 2.0}) {
            const Cuts c = cutsOf(m, result, thickness);
            std::printf("    a corner drawn up, ResultDensity %d, Thickness %g: the SubD cuts through itself in %zu places, the mesh in %zu\n", result, thickness, c.subd, c.mesh);
            CHECK(c.made && c.subd == 0 && c.mesh == 0);
        }
}

// A membrane without sharp places is made as before: every point goes along its normal, by one.
TEST(membrane_tip_thickness_gentle_ones_as_before)
{
    MembraneModel m = membraneOf(sheet(3, 3, 25), 1);
    anchorCorners(m);
    CHECK(m.faces.size() == 9 && m.anchors.size() == 4);
    if (m.anchors.size() != 4) return;
    m.s.density = 8, m.s.elasticity = 40;
    m.anchors[0].at.z = 12, m.anchors[2].at.z = 9;
    m.anchors.push_back({4, 0.5, 0.5, ON_3dPoint(37.5, 37.5, 8)});
    const MembraneShape s = relaxMembrane(m);
    const MembraneShape r = membraneResult(m, s, 2);
    const Lengths cloth = lengthsOf(s), net = lengthsOf(r);
    std::printf("    a gentle membrane: %d of the cloth's points and %d of the result's go another way than their normals\n", cloth.changed, net.changed);
    CHECK(cloth.changed == 0 && net.changed == 0);
    const Cuts c = cutsOf(m, 2, 2.0);
    CHECK(c.made && c.subd == 0 && c.mesh == 0);
}

// The user, 2026-12-26: "改成和预览一样". With a thickness the SubD made at Done had its wall rounded off, so its
// corners ended short of their anchors (4 to 6 on their sheet of 78 with Thickness 2), where the cloth shown in the
// tool reaches them. Each side's rim is an edge now, and a tip is a tip on both sides.
TEST(membrane_tip_thickness_corners_reach_their_anchors)
{
    MembraneModel m = membraneOf(sheet(1, 1, 70), 1);
    anchorCorners(m);
    CHECK(m.anchors.size() == 4);
    if (m.anchors.size() != 4) return;
    m.s.density = 8, m.s.elasticity = 40;
    m.anchors.push_back({0, 0.5, 0.5, ON_3dPoint(35, 35, 25)});
    const MembraneShape cloth = relaxMembrane(m);
    const MembraneShape r = membraneResult(m, cloth, 2);
    const ON_3dPoint corner[4] = {ON_3dPoint(0, 0, 0), ON_3dPoint(70, 0, 0), ON_3dPoint(70, 70, 0), ON_3dPoint(0, 70, 0)};
    auto nearest = [](const ON_Mesh& mesh, const ON_3dPoint& p) {
        double d = 1e9;
        for (int i = 0; i < mesh.VertexCount(); ++i) d = std::min(d, p.DistanceTo(ON_3dPoint(mesh.Vertex(i))));
        return d;
    };
    for (double t : {0.5, 2.0, 4.0}) {
        const auto subd = membraneSubD(r, t);
        CHECK(subd != nullptr);
        if (!subd) continue;
        const ON_Mesh smooth = subdSurfaceMesh(*subd, 3), shown = membraneMesh(cloth, t);
        double far = 0;
        for (const ON_3dPoint& c : corner) far = std::max(far, nearest(smooth, c));
        ON_BoundingBox a = smooth.BoundingBox(), b = shown.BoundingBox();
        // In plan the two reach the same places; the tip drawn up inside stands a little lower than shown (the result's
        // net is coarser than the cloth, its tip blunter, so it is given less beyond its point: under 0.3 of the thickness).
        const double plan = std::max({std::abs(a.m_min.x - b.m_min.x), std::abs(a.m_min.y - b.m_min.y), std::abs(a.m_max.x - b.m_max.x), std::abs(a.m_max.y - b.m_max.y)});
        const double top = std::abs(a.m_max.z - b.m_max.z), bottom = std::abs(a.m_min.z - b.m_min.z);
        bool checked = false;
        const size_t cuts = meshSelfIntersections(smooth, 1e-6, 5000, &checked).size();
        std::printf("    Thickness %.1f: the SubD's corners end at most %.3f from their anchors; against the cloth as shown its outline in plan differs by %.3f, its lowest point by %.3f, the top of the tip inside by %.3f; it cuts through itself in %zu places\n",
                    t, far, plan, bottom, top, cuts);
        CHECK(far < 0.05 * t + 0.02);
        CHECK(plan < 0.06 * t + 0.05 && bottom < 0.06 * t + 0.05 && top < 0.3 * t);
        CHECK(checked && cuts == 0 && subd->IsSolid());
    }
}

// A flat one with a thickness, on a sheet askew to the axes: what `check mesh_health` says of it (the mesh the check
// takes of a SubD). Its wall is flat between two rim points and meshed in rows; the check counted those rows as passing
// through each other (63 on a sheet like this, 112 in the window: MeshHealth.cpp, segmentHits), so a clean solid was
// reported as cutting through itself.
TEST(membrane_tip_thickness_a_flat_one_is_a_clean_solid)
{
    ON_Mesh q;
    q.SetVertex(0, ON_3dPoint(7.3, 61.2, 0)), q.SetVertex(1, ON_3dPoint(-0.4, -9.4, 0)), q.SetVertex(2, ON_3dPoint(73.9, -13.3, 0)), q.SetVertex(3, ON_3dPoint(77.8, 38.7, 0));
    q.SetQuad(0, 0, 1, 2, 3);
    MembraneModel m = membraneOf(q, 1);
    anchorCorners(m);
    CHECK(m.anchors.size() == 4);
    if (m.anchors.size() != 4) return;
    m.s.density = 8, m.s.elasticity = 40;
    const MembraneShape r = membraneResult(m, relaxMembrane(m), 2);
    for (double t : {0.5, 2.0}) {
        const auto subd = membraneSubD(r, t);
        CHECK(subd != nullptr);
        if (!subd) continue;
        const MeshHealth h = meshHealth(meshForRemesh(*subd));
        const ON_BoundingBox box = subdSurfaceMesh(*subd, 3).BoundingBox();
        std::printf("    flat, Thickness %.1f: %s; from %.2f to %.2f across (the sheet: -0.40 to 77.80)\n", t, h.text().c_str(), box.m_min.x, box.m_max.x);
        CHECK(h.closedSolid() && h.selfIntersections == 0);
        CHECK(std::abs(box.m_min.x + 0.4) < 0.01 && std::abs(box.m_max.x - 77.8) < 0.01 && std::abs(box.m_max.z - t / 2) < 1e-6);
    }
}
