// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh's soundness and edge flow, and the staged Retopo (docs/commands/remesh_retopo.md, 修正 2026-11-17: the user
// found QuadRemesh's results broken and its lines messy, and wanted retopology in levels, not drawn lines).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/MeshPrimitives.h"
#include "core/Polygroups.h"
#include "core/QuadRemesh.h"
#include "core/RetopoStaged.h"
#include "core/Sculpt.h"
#include "core/SubD.h"
#include "core/VoxelField.h"
#include "core/VoxelRemesh.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_Mesh sphere(double r, int nu = 40, int nv = 60)
{
    return *dn::meshEllipsoid(ON_xy_plane, r, r, r, nu, nv);
}

// A box-ish SubD (a 3 x 2 x 2 net, smooth), as the mesh QuadRemesh reads from it.
ON_Mesh boxishSubD()
{
    std::array<ON_3dPoint, 8> c = {P(-6, -4, -4), P(6, -4, -4), P(6, 4, -4), P(-6, 4, -4), P(-6, -4, 4), P(6, -4, 4), P(6, 4, 4), P(-6, 4, 4)};
    const ON_Mesh box = *dn::meshBox(c, 3, 2, 2);
    auto s = dn::subdFromMesh(box, false);
    return s ? dn::meshForRemesh(*s) : ON_Mesh();
}

// A sphere with a few Clay and Inflate strokes, through the sculpt brushes themselves.
ON_Mesh sculptedBlob()
{
    ON_Mesh m = sphere(5, 80, 120);
    auto net = dn::sculptNetOf(m);
    if (!net) return m;
    dn::SculptSettings s;
    s.radius = 1.8;
    s.strength = 80;
    s.symX = false;
    auto stroke = [&](dn::SculptBrush b, ON_3dPoint from, ON_3dPoint to, int dabs) {
        for (int k = 0; k < dabs; ++k) {
            const ON_3dPoint c = from + (double(k) / std::max(1, dabs - 1)) * (to - from);
            ON_3dVector d = c - ON_3dPoint::Origin;
            d.Unitize();
            dn::SculptStep step;
            std::vector<int> slot;
            dn::sculptDab(*net, s, b, false, {ON_3dPoint::Origin + 5.2 * d}, step, slot);
            const auto moved = dn::sculptApply(*net, step);
            dn::sculptRefresh(*net, &moved);
        }
    };
    for (int pass = 0; pass < 3; ++pass) {
        stroke(dn::SculptBrush::Clay, P(5, -2, 1), P(3, 3, 3), 14);
        stroke(dn::SculptBrush::Clay, P(-4, -3, -2), P(-2, 2, -4), 12);
        stroke(dn::SculptBrush::Inflate, P(0, -5, 0), P(0, -4, 2), 8);
        stroke(dn::SculptBrush::Inflate, P(1, 1, 5), P(-1, 2, 4.5), 8);
    }
    auto g = dn::sculptRebuild(m, *net);
    if (const auto* out = g ? ON_Mesh::Cast(g.get()) : nullptr) return *out;
    return m;
}

// VoxelRemesh's result of two overlapping balls.
ON_Mesh voxelResult()
{
    ON_Mesh a = sphere(4), b = *dn::meshEllipsoid(ON_Plane(P(5, 0, 0), ON_3dVector::ZAxis), 3, 3, 3, 30, 40);
    dn::VoxelRemeshSettings vs;
    vs.resolution = 96;
    const auto r = dn::voxelRemesh({&a, &b}, vs);
    return r.mesh;
}

struct Case {
    const char* name;
    ON_Mesh mesh;
    int target = 1500;
};

ON_Mesh cube()
{
    std::array<ON_3dPoint, 8> c = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return *dn::meshBox(c, 1, 1, 1);
}

std::vector<Case> cases()
{
    return {{"sphere", sphere(5)}, {"boxish SubD", boxishSubD()}, {"sculpted blob", sculptedBlob()}, {"VoxelRemesh", voxelResult()},
            {"cube (hard)", cube(), 300}};
}

}  // namespace

// QuadRemesh on closed inputs: a closed manifold of quads only, consistently turned, no fold, and tidy lines.
TEST(retopo_staged_1_quadremesh_sound_and_tidy)
{
    for (const auto& c : cases()) {
        CHECK(c.mesh.m_F.Count() > 0);
        const auto in = dn::quadMeshQuality(c.mesh);
        CHECK(in.closedManifold());
        dn::QuadRemeshSettings s;
        s.targetQuads = c.target;
        const auto r = dn::quadRemesh(c.mesh, s);
        CHECK(r.ok);
        const auto q = dn::quadMeshQuality(r.pts, r.faces);
        std::printf("    %-14s %s; %zu creases, %zu corners\n", c.name, dn::describeQuality(q).c_str(), r.creases.size(), r.corners.size());
        CHECK(q.closedManifold());
        CHECK(q.foldedEdges == 0);
        CHECK(q.triangles == 0 && q.others == 0);
        CHECK(q.valence4Share > 0.85);
        CHECK(q.meanAngleDev < 12);
        CHECK(q.meanAspect < 1.35);
        CHECK(std::abs(q.quads - c.target) < 0.5 * c.target);
        auto subd = dn::quadRemeshSubD(r);
        CHECK(subd != nullptr);
    }
}

// The staged Retopo on the sculpted blob: a coarse cage, then levels; each level four times the faces, closer to the
// target, sound; stepping back and forth keeps the levels made.
TEST(retopo_staged_2_levels)
{
    const ON_Mesh blob = sculptedBlob();
    dn::RetopoStagedSettings s;
    s.targetQuads = 300;
    s.levels = 3;
    dn::StagedRetopo R;
    std::string why;
    CHECK(R.begin(blob, {}, s, &why));
    if (!R.started()) return;
    const ON_3dVector size = blob.BoundingBox().Diagonal();
    const double longest = std::max({size.x, size.y, size.z});
    std::vector<double> mean;
    std::vector<unsigned> faces;
    for (int l = 0; l <= 3; ++l) {
        if (l > 0) CHECK(R.next(&why));
        CHECK(R.level() == l);
        const auto q = R.quality(l);
        const auto [m, worst] = R.distance(l);
        std::printf("    level %d: %s; off the target mean %.4f (%.3f %%), worst %.4f\n", l, dn::describeQuality(q).c_str(), m,
                    100 * m / longest, worst);
        CHECK(q.closedManifold());
        CHECK(q.foldedEdges == 0);
        CHECK(q.triangles == 0 && q.others == 0);
        mean.push_back(m);
        faces.push_back(R.current()->FaceCount());
    }
    CHECK(std::abs(int(faces[0]) - 300) < 150);
    for (int l = 1; l <= 3; ++l) CHECK(faces[size_t(l)] == 4 * faces[size_t(l) - 1]);
    CHECK(mean[3] < mean[0]);
    CHECK(mean[3] < 0.003 * longest);
    // The last level allowed: no further.
    CHECK(!R.next(&why));
    CHECK(R.level() == 3);
    // Back and forth: the levels kept (the same objects, not made again).
    const ON_SubD* l2 = R.subd(2);
    CHECK(R.back() && R.back());
    CHECK(R.level() == 1);
    CHECK(R.next() && R.subd(2) == l2 && R.level() == 2);
    CHECK(R.back() && R.back() && !R.back() && R.level() == 0);
    // Smooth changed: the levels above the current one go and are made again.
    R.setSmooth(0.6);
    CHECK(R.made() == 1);
    CHECK(R.next());
    CHECK(R.made() == 2);
    // The control net as a mesh, its points at their smooth surface points (on the target, as fitted).
    const ON_Mesh m = R.mesh(1);
    CHECK(m.m_F.Count() == int(R.subd(1)->FaceCount()));
    double off = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) off = std::max(off, R.target()->nearest(m.Vertex(i)).distance);
    CHECK(off < 0.01 * longest);
}

// KeepPolygroups: a ball in two polygroups (above and below its middle): the cage has a ring of edges along the border.
TEST(retopo_staged_3_polygroups)
{
    ON_Mesh ball = sphere(5, 40, 60);
    std::vector<int> groups;
    for (int f = 0; f < ball.m_F.Count(); ++f) {
        const ON_MeshFace& F = ball.m_F[f];
        double z = 0;
        for (int k = 0; k < (F.IsQuad() ? 4 : 3); ++k) z += ball.Vertex(F.vi[k]).z;
        groups.push_back(z > 0 ? 1 : 0);
    }
    dn::setMeshPolygroups(ball, groups);
    const auto borders = dn::polygroupBorders(ball);
    CHECK(!borders.empty());
    dn::RetopoStagedSettings s;
    s.targetQuads = 200;
    s.levels = 1;
    dn::StagedRetopo with, without;
    CHECK(with.begin(ball, borders, s));
    CHECK(without.begin(ball, {}, s));
    if (!with.started() || !without.started()) return;
    // Points whose smooth surface point lies on the border (within a little of z = 0): a full ring with, few without.
    auto onBorder = [](const ON_SubD& d) {
        int n = 0;
        ON_SubDVertexIterator it(d);
        for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) n += std::abs(v->SurfacePoint().z) < 0.05 ? 1 : 0;
        return n;
    };
    const int a = onBorder(*with.current()), b = onBorder(*without.current());
    std::printf("    on the border: %d with KeepPolygroups, %d without\n", a, b);
    CHECK(a >= 12);
    CHECK(a > 2 * b);
    CHECK(with.quality(0).closedManifold());
    // The next level keeps the ring: twice the points, their smooth surface points on the border.
    CHECK(with.next());
    const int a1 = onBorder(*with.current());
    std::printf("    level 1: %d on the border\n", a1);
    CHECK(a1 >= 2 * a - 2);
}

// The Retopo command: picks the object, shows level 0, NextLevel / Back / Done, Enter keeps the level shown; Escape adds
// nothing; Output=Mesh gives the quad mesh on the target.
TEST(retopo_staged_4_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& t) { said += t + "\n"; });
    const auto ball = doc.add(sphere(5, 40, 60));
    doc.setSelection({ball});
    run.typed("Retopo");
    CHECK(run.active());
    // First the groups and the density, shown before any quads.
    CHECK(run.promptLine().find("Groups shown") != std::string::npos);
    CHECK(run.promptLine().find("Kind=Organic") != std::string::npos);
    CHECK(!run.preview(ON_3dPoint::Origin).meshes.empty());
    run.typed("Show=Density");
    CHECK(run.promptLine().find("Density shown") != std::string::npos);
    run.typed("TargetQuads=150");
    CHECK(run.promptLine().find("Level 0") == std::string::npos);
    run.input(dn::Input::enter());  // builds the base cage
    CHECK(run.promptLine().find("Level 0 of 3") != std::string::npos);
    CHECK(run.promptLine().find("NextLevel") != std::string::npos);
    // Back from level 0: the groups again; Build: the cage again.
    run.typed("Back");
    CHECK(run.promptLine().find("shown") != std::string::npos);
    run.typed("Build");
    CHECK(run.promptLine().find("Level 0 of 3") != std::string::npos);
    run.typed("NextLevel");
    CHECK(run.promptLine().find("Level 1 of 3") != std::string::npos);
    run.typed("NextLevel");
    CHECK(run.promptLine().find("Level 2 of 3") != std::string::npos);
    run.typed("Back");
    CHECK(run.promptLine().find("Level 1 of 3") != std::string::npos);
    const size_t before = doc.objects().size();
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.objects().size() == before + 1);
    const auto sel = doc.selected();
    CHECK(sel.size() == 1);
    const dn::Object* o = sel.empty() ? nullptr : doc.find(sel[0]);
    const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    CHECK(s != nullptr);
    if (s) {
        CHECK(dn::quadMeshQuality(*s).closedManifold());
        CHECK(s->FaceCount() > 4 * 75 && s->FaceCount() < 4 * 250);  // level 1: four times the cage
    }
    CHECK(said.find("Retopo level 1") != std::string::npos);
    // Escape: nothing added.
    doc.setSelection({ball});
    run.typed("Retopo");
    const size_t before2 = doc.objects().size();
    run.input(dn::Input::escape());
    CHECK(!run.active() && doc.objects().size() == before2);
    // Output=Mesh, Done at the base.
    doc.setSelection({ball});
    run.typed("Retopo");
    run.typed("Output=Mesh");
    run.typed("Build");
    run.typed("Done");
    CHECK(!run.active());
    const auto sel2 = doc.selected();
    const dn::Object* o2 = sel2.empty() ? nullptr : doc.find(sel2[0]);
    const auto* m = o2 ? ON_Mesh::Cast(o2->geometry.get()) : nullptr;
    CHECK(m != nullptr);
    if (m) CHECK(dn::quadMeshQuality(*m).closedManifold() && dn::quadMeshQuality(*m).triangles == 0);
}

// Kinds, groups and density (the peer's notes on ZRetopoIt, 2026-11-17): a plain ball is one group with no density to
// speak of; a cube as HardSurface is six panels with loops and creases along the edges; the sculpted blob as Organic is
// split into its bulges and hollows (shown, not forced as loops), is denser at its strokes, and its cage's quads are
// smaller there; Cloth is split too; the object's own groups are kept and are loops of the cage.
TEST(retopo_staged_5_kinds_groups_density)
{
    CHECK(dn::retopoKindNamed("hard") == dn::RetopoKind::HardSurface);
    CHECK(dn::retopoKindNamed("Cloth") == dn::RetopoKind::Cloth);
    CHECK(dn::retopoKindNamed("o") == dn::RetopoKind::Organic);
    CHECK(!dn::retopoKindNamed("x"));

    const auto ball = dn::retopoPrepare(sphere(5), dn::RetopoKind::Organic, {});
    double worst = 0;
    for (double d : ball.density) worst = std::max(worst, std::abs(d));
    std::printf("    ball: %d groups, density at most %.3f\n", dn::polygroupCount(ball.groups), worst);
    CHECK(ball.groups.empty() || dn::polygroupCount(ball.groups) == 1);
    CHECK(worst < 0.25);

    const auto box = dn::retopoPrepare(cube(), dn::RetopoKind::HardSurface, {});
    std::printf("    cube: %d groups, %zu border lines\n", dn::polygroupCount(box.groups), box.borders.size());
    CHECK(dn::polygroupCount(box.groups) == 6);
    CHECK(!box.borders.empty());
    {
        dn::RetopoStagedSettings s;
        s.kind = dn::RetopoKind::HardSurface;
        s.targetQuads = 300;
        s.detectHardEdges = dn::retopoPreset(s.kind).hardEdges;
        dn::StagedRetopo R;
        CHECK(R.begin(box, s));
        if (R.started()) {
            const auto q = R.quality(0);
            std::printf("    cube cage: %s\n", dn::describeQuality(q).c_str());
            CHECK(q.closedManifold() && q.triangles == 0 && q.foldedEdges == 0);
            // Creased along the cube's edges.
            int creased = 0;
            ON_SubDEdgeIterator it(*R.current());
            for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) creased += e->IsCrease() ? 1 : 0;
            CHECK(creased >= 12);
        }
    }

    const ON_Mesh blobMesh = sculptedBlob();
    const auto blob = dn::retopoPrepare(blobMesh, dn::RetopoKind::Organic, {});
    const auto cloth = dn::retopoPrepare(blobMesh, dn::RetopoKind::Cloth, {});
    std::printf("    blob: %d groups as Organic, %d as Cloth\n", dn::polygroupCount(blob.groups), dn::polygroupCount(cloth.groups));
    CHECK(dn::polygroupCount(blob.groups) >= 2);
    CHECK(dn::polygroupCount(cloth.groups) >= 2);
    CHECK(blob.target.m_C.Count() == blob.target.m_V.Count());
    // Denser at the strokes than on the untouched far side of the ball (the strokes are on +x, -x, -y and +z).
    double nearStroke = 0, far = 0;
    int nn = 0, nf = 0;
    for (int i = 0; i < blob.target.m_V.Count(); ++i) {
        const ON_3dPoint p = blob.target.Vertex(i);
        if (p.DistanceTo(P(5, -2, 1)) < 1.5) nearStroke += blob.density[size_t(i)], ++nn;
        if (p.y > 3.5 && std::abs(p.z) < 2) far += blob.density[size_t(i)], ++nf;
    }
    nearStroke /= std::max(1, nn);
    far /= std::max(1, nf);
    std::printf("    blob density: %.2f at a stroke, %.2f on the plain side\n", nearStroke, far);
    CHECK(nearStroke > far + 0.2);
    {
        dn::RetopoStagedSettings s;
        s.targetQuads = 400;
        dn::StagedRetopo R;
        CHECK(R.begin(blob, s));
        if (R.started()) {
            const auto q = R.quality(0);
            std::printf("    blob cage: %s\n", dn::describeQuality(q).c_str());
            CHECK(q.closedManifold() && q.triangles == 0 && q.foldedEdges == 0);
        }
    }
    // The density makes the quads at the strokes smaller against the plain side than without it.
    {
        double ratio[2] = {0, 0};
        for (int dp = 0; dp < 2; ++dp) {
            dn::QuadRemeshSettings q;
            q.targetQuads = 400;
            q.adaptiveSize = 0;
            q.detectHardEdges = false;
            q.densityPaint = dp == 1;
            const auto r = dn::quadRemesh(blob.target, q);
            double a = 0, b = 0;
            int na = 0, nb2 = 0;
            for (const auto& F : r.faces) {
                ON_3dPoint c(0, 0, 0);
                for (int v : F) c += r.pts[size_t(v)];
                c /= double(F.size());
                double l = 0;
                for (size_t k = 0; k < F.size(); ++k) l += r.pts[size_t(F[k])].DistanceTo(r.pts[size_t(F[(k + 1) % F.size()])]);
                l /= double(F.size());
                if (c.DistanceTo(P(5, -2, 1)) < 2.5) a += l, ++na;
                if (c.y > 3.5 && std::abs(c.z) < 2) b += l, ++nb2;
            }
            ratio[dp] = (a / std::max(1, na)) / std::max(1e-9, b / std::max(1, nb2));
        }
        std::printf("    quads at the stroke over the plain side: %.3f without the density, %.3f with\n", ratio[0], ratio[1]);
        // Card 39T3: without the density the layout is now chosen for the shape too, and the one chosen here happens to
        // have smaller quads at the stroke already (0.87; 1.14 before): the painted stroke still has clearly smaller
        // quads than the plain side, and smaller than without.
        CHECK(ratio[1] < 0.9 && ratio[1] < ratio[0]);
    }
    // The object's own groups are kept as they are.
    ON_Mesh grouped = sphere(5, 40, 60);
    std::vector<int> two;
    for (int f = 0; f < grouped.m_F.Count(); ++f) two.push_back(grouped.Vertex(grouped.m_F[f].vi[0]).z > 0 ? 1 : 0);
    const auto own = dn::retopoPrepare(grouped, dn::RetopoKind::HardSurface, two);
    CHECK(own.ownGroups && own.groups == two && !own.borders.empty());
    // The pieces shown: one a group; five density bands at most, all faces in them.
    CHECK(dn::retopoGroupPieces(box).size() == 6);
    const auto bands = dn::retopoDensityPieces(blob);
    int faces = 0;
    for (const auto& [c, m] : bands) faces += m.m_F.Count();
    CHECK(bands.size() <= 5 && faces == blob.target.m_F.Count());
}



// Every level of an Organic and a HardSurface (creased) Retopo is a valid SubD a document takes (the user's box: level 1
// of a creased cage could not be added).
TEST(retopo_staged_6_levels_valid)
{
    std::array<ON_3dPoint, 8> c = {P(0, 0, 0), P(10, 0, 0), P(10, 6, 0), P(0, 6, 0), P(0, 0, 4), P(10, 0, 4), P(10, 6, 4), P(0, 6, 4)};
    const ON_Mesh box = *dn::meshBox(c, 10, 10, 10);
    for (int kind = 0; kind < 2; ++kind) {
        const auto prep = dn::retopoPrepare(kind ? box : sculptedBlob(), kind ? dn::RetopoKind::HardSurface : dn::RetopoKind::Organic, {}, true, 300);
        dn::RetopoStagedSettings s;
        s.kind = prep.kind;
        s.targetQuads = 300;
        s.detectHardEdges = dn::retopoPreset(s.kind).hardEdges;
        dn::StagedRetopo R;
        CHECK(R.begin(prep, s));
        for (int l = 0; l < 3; ++l) {
            if (l) CHECK(R.next());
            CHECK(R.current()->IsValid());
            dn::Document doc;
            CHECK(doc.add(*R.current()) != 0);
        }
    }
}

// A box whose sides are no whole number of quads (10 x 6 x 4, the user's MeshBox), meshed 1, 3 and 10 faces a side:
// QuadRemesh with hard edges keeps all eight corners sharp, quads only, no folds; Retopo HardSurface too, every level a
// valid SubD (in the user's run its level 1 could not be added and an end of the box came out lumpy).
TEST(retopo_staged_7_box_corners)
{
    std::array<ON_3dPoint, 8> c = {P(0, 0, 0), P(10, 0, 0), P(10, 6, 0), P(0, 6, 0), P(0, 0, 4), P(10, 0, 4), P(10, 6, 4), P(0, 6, 4)};
    for (int n : {1, 3, 10}) {
        const ON_Mesh b = *dn::meshBox(c, n, n, n);
        dn::QuadRemeshSettings q;
        q.targetQuads = 300;
        q.adaptiveSize = 0;
        const auto r = dn::quadRemesh(b, q);
        const auto m = dn::quadMeshQuality(r.pts, r.faces);
        std::printf("    box %d a side: %s; %zu creases, %zu corners\n", n, dn::describeQuality(m).c_str(), r.creases.size(), r.corners.size());
        CHECK(r.corners.size() == 8);
        CHECK(m.closedManifold() && m.foldedEdges == 0 && m.triangles == 0);
    }
    const auto prep = dn::retopoPrepare(*dn::meshBox(c, 10, 10, 10), dn::RetopoKind::HardSurface, {}, true, 300);
    CHECK(dn::polygroupCount(prep.groups) == 6);
    dn::RetopoStagedSettings s;
    s.kind = dn::RetopoKind::HardSurface;
    s.targetQuads = 300;
    s.detectHardEdges = true;
    dn::StagedRetopo R;
    CHECK(R.begin(prep, s));
    if (!R.started()) return;
    int corners = 0;
    ON_SubDVertexIterator it(*R.current());
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) corners += v->IsCorner() ? 1 : 0;
    double creased = 0;
    {
        ON_SubDEdgeIterator eit(*R.current());
        for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge())
            if (e->IsCrease()) creased += e->Vertex(0)->SurfacePoint().DistanceTo(e->Vertex(1)->SurfacePoint());
    }
    std::printf("    box cage: %s; %d corner vertices, creased edges %.1f long (the box's edges: 80)\n", dn::describeQuality(R.quality(0)).c_str(), corners, creased);
    CHECK(corners == 8);
    CHECK(creased > 0.95 * 80);  // a short stretch can stay uncreased where a corner quad folded (noted in the card)
    const double diag = ON_3dPoint(0, 0, 0).DistanceTo(ON_3dPoint(10, 6, 4));
    for (int l = 1; l <= 2; ++l) {
        CHECK(R.next());
        CHECK(R.current()->IsValid());
        const auto [mean, worst] = R.distance(l);
        std::printf("    box level %d: off the box %.4f on average, %.4f at most\n", l, mean, worst);
        CHECK(mean < 0.001 * diag);
        CHECK(worst < (l == 1 ? 0.012 : 0.006) * diag);
    }
}
