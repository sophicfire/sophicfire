// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39Y (docs/commands/batch39_plan.md): the fast path from a generated mesh. A chair-like frame made here (round
// bars as an SDF's surface: four legs, a seat ring, a back rail, plus a seat plate) stands in for an image-to-3D mesh:
// MeshSkeleton finds its centre lines, junctions and bar sizes; MeshSections counts the legs at a height and reads
// their size; the mirror plane is found on a turned and moved copy and AlignReference Mirror=Align Level= puts it right;
// QuadRemesh Symmetry=X on it gives a valid SubD (the seam was closed by a fan before and the mirror doubled those
// faces) of the right size, the thin bars kept (they closed up before); get_object on a big SubD skips the NURBS seams.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshSkeleton.h"
#include "core/QuadRemesh.h"
#include "core/SubD.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

double segDist(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector d = b - a;
    const double t = std::clamp(((p - a) * d) / std::max(d * d, 1e-300), 0.0, 1.0);
    return p.DistanceTo(a + t * d);
}

struct Bar {
    ON_3dPoint a, b;
    double r;
};

// The frame's bars (mm): legs 0..450 at (+-200, +-180), a seat ring at 450, a back rail at 800 on the back legs going up.
std::vector<Bar> frameBars()
{
    std::vector<Bar> bars;
    const double x = 200, y = 180, r = 14;
    for (double sx : {-1.0, 1.0}) {
        bars.push_back(Bar{ON_3dPoint(sx * x, -y, 0), ON_3dPoint(sx * x, -y, 450), r});   // front legs
        bars.push_back(Bar{ON_3dPoint(sx * x, y, 0), ON_3dPoint(sx * x, y, 800), r});     // back legs up to the rail
        bars.push_back(Bar{ON_3dPoint(sx * x, -y, 450), ON_3dPoint(sx * x, y, 450), r});  // side rails
    }
    bars.push_back(Bar{ON_3dPoint(-x, -y, 450), ON_3dPoint(x, -y, 450), r});  // front rail
    bars.push_back(Bar{ON_3dPoint(-x, y, 450), ON_3dPoint(x, y, 450), r});    // back seat rail
    bars.push_back(Bar{ON_3dPoint(-x, y, 800), ON_3dPoint(x, y, 800), r});    // top back rail
    return bars;
}

// The frame's surface (and a seat plate when `plate`), as a closed mesh.
ON_Mesh frameMesh(bool plate)
{
    const auto bars = frameBars();
    ON_BoundingBox box(ON_3dPoint(-240, -220, -40), ON_3dPoint(240, 220, 840));
    dn::ScalarGrid g = dn::ScalarGrid::over(box, 5, 0);
    for (size_t k = 0; k < g.nz; ++k)
        for (size_t j = 0; j < g.ny; ++j)
            for (size_t i = 0; i < g.nx; ++i) {
                const ON_3dPoint p = g.node(i, j, k);
                double d = 1e300;
                for (const auto& b : bars) d = std::min(d, segDist(p, b.a, b.b) - b.r);
                if (plate) {  // a slab 12 thick on the ring, inside it
                    const double dx = std::abs(p.x) - 200, dy = std::abs(p.y) - 180, dz = std::abs(p.z - 456) - 6;
                    const double out = std::sqrt(std::pow(std::max(dx, 0.0), 2) + std::pow(std::max(dy, 0.0), 2) + std::pow(std::max(dz, 0.0), 2));
                    d = std::min(d, out + std::min(0.0, std::max({dx, dy, dz})));
                }
                g.v[g.at(i, j, k)] = float(-d);  // positive inside
            }
    ON_Mesh m = dn::isoSurface(g, 0);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

TEST(c39y_skeleton_of_a_frame)
{
    const ON_Mesh m = frameMesh(false);
    CHECK(m.FaceCount() > 1000);
    dn::SkeletonSettings s;
    const auto r = dn::meshSkeleton(m, s);
    std::printf("    %s\n", dn::skeletonText(r, 20).c_str());
    CHECK(r.ok);
    int ends = 0, junctions = 0;
    for (const auto& n : r.nodes) ends += n.degree == 1, junctions += n.degree >= 3;
    // Four feet are the ends; the corners where three bars meet are junctions (front corners 3, back seat corners 3,
    // top corners: back leg and top rail, a bend, not a junction).
    CHECK(ends == 4);
    CHECK(junctions >= 4 && junctions <= 6);
    // Every foot near its place.
    for (double sx : {-1.0, 1.0})
        for (double sy : {-1.0, 1.0}) {
            double best = 1e300;
            for (const auto& n : r.nodes)
                if (n.degree == 1) best = std::min(best, n.at.DistanceTo(ON_3dPoint(sx * 200, sy * 180, 0)));
            CHECK(best < 25);
        }
    // Sections across the bars: round, 28 across, within 15%.
    int measured = 0;
    for (const auto& b : r.branches)
        for (const auto& sec : b.sections)
            if (sec.found) {
                ++measured;
                CHECK(std::abs(sec.width - 28) < 0.15 * 28 && std::abs(sec.thickness - 28) < 0.15 * 28);
            }
    CHECK(measured >= 8);
    // Total centre-line length near the bars' (with the junctions' overlaps).
    double total = 0, want = 0;
    for (const auto& b : r.branches) total += b.length;
    for (const auto& b : frameBars()) want += b.a.DistanceTo(b.b);
    std::printf("    centre lines %.0f, bars %.0f\n", total, want);
    CHECK(std::abs(total - want) < 0.1 * want);
}

TEST(c39y_sections_count_legs)
{
    const ON_Mesh m = frameMesh(true);
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = doc.add(m);
    run.start("MeshSections", "Id=" + std::to_string(id) + " Z=200,456");
    const std::string t = run.lastEnded().message;
    std::printf("    %s\n", t.substr(0, 900).c_str());
    CHECK(t.find("z = 200: 4 loops") != std::string::npos);
    const auto legs = dn::meshSectionsAt(m, ON_Plane(ON_3dPoint(0, 0, 200), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0)));
    CHECK(legs.size() == 4);
    for (const auto& l : legs) CHECK(std::abs(l.width - 28) < 2 && std::abs(l.area - ON_PI * 14 * 14) < 0.06 * ON_PI * 14 * 14);
    // The seat plate's level: one loop round all of it.
    const auto seat = dn::meshSectionsAt(m, ON_Plane(ON_3dPoint(0, 0, 456), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0)));
    CHECK(!seat.empty() && seat[0].width > 400);
    // Create=Yes makes polylines, one undo step.
    const size_t before = doc.objects().size();
    run.start("MeshSections", "Id=" + std::to_string(id) + " Z=200 Create=Yes");
    CHECK(doc.objects().size() == before + 4);
}

TEST(c39y_mirror_level_align)
{
    ON_Mesh m = frameMesh(true);
    // The seat's level before any change: the plate's top (462).
    const auto u = dn::upwardLevel(m);
    CHECK(u && std::abs(u->z - 462) < 5);
    // Turned 25 degrees about z and moved off: the mirror plane is found there.
    ON_Xform rot;
    rot.Rotation(25 * ON_PI / 180, ON_3dVector(0, 0, 1), ON_3dPoint::Origin);
    m.Transform(ON_Xform::TranslationTransformation(37, -12, 5) * rot);
    const auto mp = dn::findVerticalMirror(m);
    CHECK(mp.has_value());
    if (mp) {
        std::printf("    mirror angle %.2f point (%.1f, %.1f) mean %.3f\n", mp->angle, mp->point.x, mp->point.y, mp->meanError);
        CHECK(std::abs(mp->angle - 25) < 1.0);
        // The plane through (37, -12) with normal at 25 degrees.
        const ON_3dVector n(std::cos(25 * ON_PI / 180), std::sin(25 * ON_PI / 180), 0);
        CHECK(std::abs((mp->point - ON_3dPoint(37, -12, 0)) * n) < 3);
        CHECK(mp->relError < 0.01);
    }
    // AlignReference Mirror=Align Level=450 puts it right in one step: the seat at 450, the mirror plane x = 0.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = doc.add(m);
    doc.setReference(id, true);
    run.start("AlignReference", "Mirror=Align Level=450");
    const std::string t = run.lastEnded().message;
    std::printf("    %s\n", t.c_str());
    CHECK(t.find("Mirror plane: a clear mirror") != std::string::npos);
    const ON_Mesh* after = ON_Mesh::Cast(doc.find(id)->geometry.get());
    CHECK(after != nullptr);
    if (after) {
        const auto u2 = dn::upwardLevel(*after);
        const ON_BoundingBox b = after->BoundingBox();
        CHECK(u2 && std::abs(u2->z - b.m_min.z - 450) < 3);
        CHECK(std::abs(b.m_min.z) < 1e-3);
        const auto mp2 = dn::findVerticalMirror(*after);
        CHECK(mp2 && (mp2->angle < 1 || mp2->angle > 179) && std::abs(mp2->point.x) < 2);
        // The frame's width (x) back to 428 (turned back square), scaled by 450 / 476 (the seat top 462 over the feet'
        // bottom -14).
        CHECK(std::abs((b.m_max.x - b.m_min.x) - 428 * 450 / 476.0) < 6);
    }
}

TEST(c39y_quadremesh_symmetry_thin_bars)
{
    const ON_Mesh m = frameMesh(true);
    const ON_BoundingBox in = m.BoundingBox();
    for (int sym : {0, 1}) {
        dn::QuadRemeshSettings s;
        s.targetQuads = 1500;
        s.symmetry = sym;
        s.thinParts = true;  // round 2: opt-in
        const dn::QuadRemeshResult r = dn::quadRemesh(m, s);
        CHECK(r.ok);
        if (!r.ok) continue;
        ON_BoundingBox out;
        for (const auto& p : r.pts) out.Set(p, out.IsValid());
        const dn::QuadMeshQuality q = dn::quadMeshQuality(r.pts, r.faces);
        std::printf("    symmetry %d: %d quads %d triangles, %s\n    note: %s\n    size %.0f x %.0f x %.0f (input %.0f x %.0f x %.0f)\n", sym, r.quads,
                    r.triangles, dn::describeQuality(q).c_str(), r.note.c_str(), out.Diagonal().x, out.Diagonal().y, out.Diagonal().z, in.Diagonal().x,
                    in.Diagonal().y, in.Diagonal().z);
        for (int k = 0; k < 3; ++k) CHECK(std::abs(out.Diagonal()[k] - in.Diagonal()[k]) < 0.02 * in.Diagonal()[k]);
        std::string why;
        const auto sd = dn::quadRemeshSubD(r, &why);
        CHECK(sd != nullptr);
        if (sd) CHECK(sd->IsValid());
        // ThinParts raises the count where needed, at most four times (and says so).
        CHECK(r.quads + r.triangles > 1500 && r.quads + r.triangles < 4.5 * 1500);
        CHECK(r.note.find("ThinParts:") != std::string::npos);
    }
}

TEST(c39y_skeleton_plate)
{
    // The frame with its seat plate: the plate comes out as one plate (about 12 thick, 400 x 360), not as branches.
    const ON_Mesh m = frameMesh(true);
    const auto r = dn::meshSkeleton(m, dn::SkeletonSettings{});
    std::printf("    %s\n", dn::skeletonText(r, 12).substr(0, 1500).c_str());
    CHECK(r.ok && r.plates.size() == 1);
    if (r.plates.size() == 1) {
        const auto& P = r.plates[0];
        CHECK(std::abs(P.normal.z) > 0.95);
        CHECK(std::abs(P.centre.z - 456) < 15);
        CHECK(P.width > 380 && P.width < 460 && P.depth > 340 && P.depth < 420);
        CHECK(P.thickness > 5 && P.thickness < 30);
    }
    // The legs are still branches down to four ends.
    int ends = 0;
    for (const auto& n : r.nodes) ends += n.degree == 1 && !n.onPlate;
    CHECK(ends == 4);
    CHECK(r.branches.size() < 20);
}

TEST(c39y_quadremesh_thin_note_default_off)
{
    // Without ThinParts the layout is as before 39Y; the answer only says how much is thin and what count keeps it.
    const ON_Mesh m = frameMesh(false);
    dn::QuadRemeshSettings s;
    s.targetQuads = 800;
    const dn::QuadRemeshResult r = dn::quadRemesh(m, s);
    std::printf("    note: %s\n", r.note.c_str());
    CHECK(r.ok && r.note.find("thinner than the quads") != std::string::npos && r.note.find("ThinParts=Yes") != std::string::npos);
}
