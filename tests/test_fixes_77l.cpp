// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77L: the geometry items card 77I left (docs/commands/batch58_plan.md, batch58_scores.md, batch77_plan.md): sharp SDF
// edges, SDFToMesh closed, buildings the same in every unit, hinges joined to their parts, form styles in time, kernels.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CrvOnSrf.h"
#include "core/Document.h"
#include "core/HardSurface.h"
#include "core/IntentChecks.h"
#include "core/Intents.h"
#include "core/Boolean.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/SdfSharpen.h"
#include "core/SurfaceTools.h"
#include "core/TraceryBars.h"
#include "core/TraceryMotifs.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

// How a mesh stands: open and over-shared sides (by the points' places), the length of its sharp sides (turning 30 degrees
// or more), and how far its points and its faces' middles are from the field's surface.
struct MeshState {
    int open = 0, shared = 0;
    double sharp = 0, off = 0;
    double folded = 0;  // the sharpest fold, degrees
};
MeshState stateOf(const ON_Mesh& m, const dn::SdfTree& t)
{
    MeshState s;
    const ON_MeshTopology& top = m.Topology();
    ON_Mesh q(m);
    q.ComputeFaceNormals();
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& E = top.m_tope[e];
        if (E.m_topf_count < 2) ++s.open;
        else if (E.m_topf_count > 2) ++s.shared;
        else {
            const ON_3dVector a(q.m_FN[E.m_topfi[0]]), b(q.m_FN[E.m_topfi[1]]);
            const double turn = std::acos(std::clamp(a * b, -1.0, 1.0)) * 180 / ON_PI;
            const double len = ON_3dPoint(top.TopVertexPoint(E.m_topvi[0])).DistanceTo(ON_3dPoint(top.TopVertexPoint(E.m_topvi[1])));
            if (turn > 30) s.sharp += len;
            // Faces thinner than a fiftieth of a cell (at 128 cells) have no sure normal: left out.
            double thin = 1e300;
            for (int k = 0; k < 2; ++k) {
                const ON_MeshFace& F = m.m_F[E.m_topfi[k]];
                const ON_3dPoint p[3] = {m.Vertex(F.vi[0]), m.Vertex(F.vi[1]), m.Vertex(F.vi[2])};
                const double l = std::max({p[0].DistanceTo(p[1]), p[1].DistanceTo(p[2]), p[2].DistanceTo(p[0])});
                thin = std::min(thin, ON_CrossProduct(p[1] - p[0], p[2] - p[0]).Length() / std::max(l, 1e-300));
            }
            if (thin > 0.02 * m.BoundingBox().Diagonal().Length() / 220) s.folded = std::max(s.folded, turn);
        }
    }
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint c = (m.Vertex(F.vi[0]) + m.Vertex(F.vi[1]) + m.Vertex(F.vi[2]) + m.Vertex(F.vi[3])) * 0.25;
        s.off = std::max(s.off, std::abs(dn::sdfDistance(t, c)));
    }
    return s;
}

dn::SdfTree turnedBox(double turn, const ON_3dVector& axis)
{
    dn::SdfTree t;
    dn::SdfNode box = dn::sdfDefaultPart(dn::SdfShape::Box, 10);
    box.xform.Rotation(turn * ON_PI / 180, axis, ON_3dPoint::Origin);
    t.root.children.push_back(box);
    return t;
}

}  // namespace

// ---------------------------------------------------------------- 1. SDF boxes: one line at a sharp edge, the mesh closed

TEST(fixes_77l_sdf_sharp_edges)
{
    for (double turn : {0.0, 7.0, 30.0, 45.0, 61.0})
        for (int res : {40, 128}) {
            dn::SdfTree t = turnedBox(turn, ON_3dVector(0.3, 0.2, 1));
            const ON_3dVector size = t.root.children[0].size;
            const double edges = 4 * (size.x + size.y + size.z);
            dn::SdfMeshSettings ms;
            ms.resolution = res;
            const ON_Mesh m = dn::sdfMesh(t, ms);
            const MeshState s = stateOf(m, t);
            std::printf("  box turned %g, %d cells: %d faces, sharp sides %.2f of %.2f, %d open %d over-shared, off %.4f, sharpest %.0f\n", turn, res,
                        m.FaceCount(), s.sharp, edges, s.open, s.shared, s.off, s.folded);
            CHECK(m.IsValid());
            CHECK(s.open == 0 && s.shared == 0);
            CHECK(std::abs(s.sharp - edges) < 0.02 * edges);
            CHECK(s.folded < 100);
            if (res != 128) continue;
            t.resolution = res;
            const ON_Mesh r = dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation);
            const MeshState q = stateOf(r, t);
            std::printf("    reduced: %d faces, sharp sides %.2f, %d open %d over-shared, off %.4f, sharpest %.0f\n", r.FaceCount(), q.sharp, q.open, q.shared, q.off, q.folded);
            CHECK(q.open == 0 && q.shared == 0);
            CHECK(std::abs(q.sharp - edges) < 0.02 * edges);
            CHECK(q.folded < 100);
        }
}

// The same on parts joined, cut and met at odd angles (sharp seams where curved and flat sides cross, thin corners): the
// sharpened mesh is as closed as the plain one, and no further from the surface.
TEST(fixes_77l_sdf_sharp_stays_closed)
{
    unsigned seed = 7;
    auto rnd = [&seed](double a, double b) {
        seed = seed * 1664525u + 1013904223u;
        return a + (b - a) * double((seed >> 8) & 0xffff) / 65535.0;
    };
    const dn::SdfShape shapes[] = {dn::SdfShape::Box, dn::SdfShape::Cylinder, dn::SdfShape::Cone, dn::SdfShape::Sphere, dn::SdfShape::Box};
    const dn::SdfOp ops[] = {dn::SdfOp::Union, dn::SdfOp::Subtract, dn::SdfOp::Union, dn::SdfOp::Subtract};
    int worse = 0, plainOpen = 0, sharpOpen = 0;
    double plainOff = 0, sharpOff = 0, plainSecs = 0, sharpSecs = 0;
    for (int n = 0; n < 40; ++n) {
        dn::SdfTree t;
        const int parts = 2 + n % 3;
        for (int k = 0; k < parts; ++k) {
            dn::SdfNode p = dn::sdfDefaultPart(shapes[size_t(rnd(0, 4.99))], rnd(5, 10));
            ON_Xform turn;
            turn.Rotation(rnd(0, 3), ON_3dVector(rnd(-1, 1), rnd(-1, 1), rnd(0.1, 1)), ON_3dPoint::Origin);
            p.xform = ON_Xform::TranslationTransformation(k ? ON_3dVector(rnd(-6, 6), rnd(-6, 6), rnd(-6, 6)) : ON_3dVector(0, 0, 0)) * turn;
            if (k) p.op = ops[size_t(rnd(0, 3.99))];
            if (n % 4 == 3) p.blend = rnd(0, 2), p.blendStyle = dn::SdfBlendStyle::Chamfer;
            t.root.children.push_back(p);
        }
        dn::SdfMeshSettings ms;
        ms.resolution = 48;
        ms.sharpen = false;
        auto t0 = std::chrono::steady_clock::now();
        const ON_Mesh plain = dn::sdfMesh(t, ms);
        auto t1 = std::chrono::steady_clock::now();
        ms.sharpen = true;
        const ON_Mesh sharp = dn::sdfMesh(t, ms);
        auto t2 = std::chrono::steady_clock::now();
        plainSecs += std::chrono::duration<double>(t1 - t0).count(), sharpSecs += std::chrono::duration<double>(t2 - t1).count();
        if (plain.FaceCount() == 0) continue;
        CHECK(sharp.FaceCount() > 0 && sharp.IsValid());
        const MeshState a = stateOf(plain, t), b = stateOf(sharp, t);
        plainOpen += a.open + a.shared > 0, sharpOpen += b.open + b.shared > 0;
        plainOff += a.off, sharpOff += b.off;
        if (b.open + b.shared > a.open + a.shared) {
            ++worse;
            std::printf("  tree %d: plain %d open %d over-shared, sharp %d open %d over-shared\n", n, a.open, a.shared, b.open, b.shared);
        }
    }
    std::printf("  40 trees: not closed %d plain, %d sharpened; worst distance off the surface in all %.3f plain, %.3f sharpened; %.2f s, %.2f s\n", plainOpen, sharpOpen,
                plainOff, sharpOff, plainSecs, sharpSecs);
    CHECK(worse == 0);
    CHECK(sharpOpen == 0);
    CHECK(sharpOff <= plainOff);
}

// ---------------------------------------------------------------- 2. SDFToMesh's exact mesh: closed at any tolerance

// sdf_8 (a box and a ball, blend 1.5): card 58H's clean-up of faces without area closed up short sides without looking
// whether the mesh stays a surface: sides with four faces came out. And it turned flat faces back and forth (126 turns
// on a box with a blended ball), which changed the quads of the SubD made from it (sdfconv_1).
TEST(fixes_77l_sdf_exact_closed)
{
    for (double blend : {0.8, 1.5})
        for (double tol : {0.001, 0.01}) {
            dn::SdfTree t;
            dn::SdfNode box, ball;
            box.shape = dn::SdfShape::Box, box.size = ON_3dVector(4, 4, 4), box.xform = ON_Xform::TranslationTransformation(0, 0, 2);
            ball.shape = dn::SdfShape::Sphere, ball.size = ON_3dVector(1, 1, 1), ball.xform = ON_Xform::TranslationTransformation(2, 0, 4);
            ball.blend = blend;
            t.root.children = {box, ball};
            dn::SdfExactSettings es;
            es.tolerance = tol;
            const dn::SdfExactResult r = dn::sdfExactMesh(t, es);
            CHECK(r.ok());
            const MeshState s = stateOf(r.mesh, t);
            std::printf("  blend %g, tolerance %g: %d faces, %d open, %d over-shared, %d taken out\n", blend, tol, r.mesh.FaceCount(), s.open, s.shared,
                        r.zeroAreaDropped);
            CHECK(s.open == 0 && s.shared == 0);
        }
}

// ---------------------------------------------------------------- 3. a closed mesh whatever the size

// A twisted, tapered mass in metres meshed open at its top (three points of a straight side left without a face, the
// rest of the cap in a line), in millimetres closed; a building on it then came out different.
TEST(fixes_77l_closed_mesh_in_every_size)
{
    for (double size : {36000.0, 3600.0, 36.0, 0.036}) {
        // A box twisted and tapered: its top's four sides hold points of their own from the twisted walls.
        const ON_3dPoint k[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 0.5, 0), ON_3dPoint(0, 0.5, 0),
                                 ON_3dPoint(0, 0, 0.8), ON_3dPoint(1, 0, 0.8), ON_3dPoint(1, 0.5, 0.8), ON_3dPoint(0, 0.5, 0.8)};
        ON_Brep b;
        auto at = [&](int c, int lv) {
            ON_3dPoint p = k[c];
            const double t = lv / 3.0, a = 20 * ON_PI / 180 * t, s = 1 - 0.2 * t;
            const ON_2dVector d(p.x - 0.5, p.y - 0.25);
            return ON_3dPoint(size * (0.5 + s * (d.x * std::cos(a) - d.y * std::sin(a))), size * (0.25 + s * (d.x * std::sin(a) + d.y * std::cos(a))), size * 0.8 * t);
        };
        std::vector<std::unique_ptr<ON_Brep>> faces;
        for (int c = 0; c < 4; ++c) {
            auto* srf = new ON_NurbsSurface(3, false, 2, 4, 2, 4);
            srf->MakeClampedUniformKnotVector(0), srf->MakeClampedUniformKnotVector(1);
            for (int lv = 0; lv < 4; ++lv) srf->SetCV(0, lv, at(c, lv)), srf->SetCV(1, lv, at((c + 1) % 4, lv));
            auto f = std::make_unique<ON_Brep>();
            f->Create(srf);
            faces.push_back(std::move(f));
        }
        std::vector<const ON_Brep*> ptrs;
        for (const auto& f : faces) ptrs.push_back(f.get());
        dn::JoinBrepsResult j = dn::joinBreps(ptrs, 1e-7 * size);
        std::vector<const ON_Brep*> shells;
        for (const auto& s : j.breps) shells.push_back(s.get());
        CHECK(shells.size() == 1);
        dn::CapResult cap = dn::capPlanarHoles(shells[0] ? *shells[0] : ON_Brep(), 1e-7 * size);
        const ON_Brep* solid = cap.brep.get();
        CHECK(solid && solid->IsSolid());
        if (!solid) continue;
        dn::MeshSettings ms;
        ms.maxDeviation = size / 18000, ms.maxAngle = 4;
        int lost = 0;
        const ON_Mesh m = dn::closedMesh(*solid, ms, &lost);
        std::printf("  size %g: %d faces, %d lost, %s\n", size, m.FaceCount(), lost, m.IsClosed() ? "closed" : "open");
        CHECK(lost == 0 && m.FaceCount() > 100 && m.IsClosed());
    }
}

// ---------------------------------------------------------------- 4. thin strips cut by a cylinder

// A hinge's bore along a plate's edge, where only strips of it are left between notches: the curves across the strips
// were not found (a long straight trim looked at at its ends only), and in a small model in metres the arcs on the
// notches' ends came out as points.
TEST(fixes_77l_bore_through_strips)
{
    struct Case {
        double unit, tol;
    };
    for (const Case& c : {Case{1, 1e-3}, Case{1e-3, 1e-6}, Case{8e-3, 1e-4}}) {
        const double u = c.unit;
        auto box = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
            ON_3dPoint k[8] = {ON_3dPoint(x0, y0, z0) * u, ON_3dPoint(x1, y0, z0) * u, ON_3dPoint(x1, y1, z0) * u, ON_3dPoint(x0, y1, z0) * u,
                               ON_3dPoint(x0, y0, z1) * u, ON_3dPoint(x1, y0, z1) * u, ON_3dPoint(x1, y1, z1) * u, ON_3dPoint(x0, y1, z1) * u};
            return std::unique_ptr<ON_Brep>(ON_BrepBox(k));
        };
        auto rod = [&](double x0, double x1, double r) {
            ON_Cylinder cyl(ON_Circle(ON_Plane(ON_3dPoint(x0, 24.3, 18) * u, ON_3dVector::XAxis), r * u), (x1 - x0) * u);
            return std::unique_ptr<ON_Brep>(ON_BrepCylinder(cyl, true, true));
        };
        auto body = box(0, 0, 0, 72, 24, 18);
        for (double x : {14.85, 43.05}) {
            dn::BooleanResult r = dn::booleanSolids(*body, *rod(x - 14.1, x, 3.15), dn::BooleanOp::Difference, c.tol);
            CHECK(r.error.empty() && r.breps.size() == 1);
            if (r.breps.size() == 1) body = std::move(r.breps[0]);
        }
        const double before = std::abs(dn::brepVolume(*body).value);
        dn::BooleanResult r = dn::booleanSolids(*body, *rod(0.3, 71.4, 1.15), dn::BooleanOp::Difference, c.tol);
        if (!r.error.empty()) std::printf("  unit %g: %s\n", u, r.error.c_str());
        CHECK(r.error.empty() && r.breps.size() == 1);
        if (r.breps.size() != 1) continue;
        // The bore's part in the plate: a circle's quarter off its middle, along all but the notches.
        double cross = 0;
        for (int i = 0; i < 20000; ++i) {
            const double y = -1.15 + 0.85 * (i + 0.5) / 20000;
            cross += std::sqrt(1.15 * 1.15 - y * y) * 0.85 / 20000;
        }
        const double want = cross * (71.1 - 14.1 - 14.1 + 0.0) * u * u * u, got = before - std::abs(dn::brepVolume(*r.breps[0]).value);
        std::printf("  unit %g: bored %.4f, wanted %.4f\n", u, got / (u * u * u), want / (u * u * u));
        CHECK(std::abs(got - want) < 0.02 * want);
    }
}

// ---------------------------------------------------------------- crossing grooves, own kernel only (A4, FORMFIX)

namespace {
std::unique_ptr<ON_Brep> plainBox(const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_3dPoint k[8];
    for (int i = 0; i < 8; ++i) k[i] = ON_3dPoint((i & 3) == 1 || (i & 3) == 2 ? b.x : a.x, (i & 2) ? b.y : a.y, (i & 4) ? b.z : a.z);
    return std::unique_ptr<ON_Brep>(ON_BrepBox(k));
}
}  // namespace

// Two grooves of one depth crossing: the second cutter twisted where its path met the first groove's lip, its floor lay
// in the first's floor, and a floor only touching the other's was taken for lying on it. Volumes are known exactly.
TEST(fixes_77l_crossing_grooves)
{
    const double tol = 0.001;
    dn::GrooveOptions o;
    o.width = 2, o.depth = 1.5;
    for (double angle : {90.0, 60.0, 35.0}) {
        const double c = std::cos(angle * ON_PI / 180), s = std::sin(angle * ON_PI / 180);
        const double length = 40 / std::max(std::abs(c), std::abs(s));  // a band across the square keeps its middle line's length
        const double r = 0.5 * length + 2;
        const auto box = plainBox(ON_3dPoint(-20, -20, 0), ON_3dPoint(20, 20, 10));
        const ON_LineCurve l1(ON_3dPoint(-25, 0, 10), ON_3dPoint(25, 0, 10)), l2(ON_3dPoint(-r * c, -r * s, 10), ON_3dPoint(r * c, r * s, 10));
        auto one = dn::cutGroove(*box, l1, o, tol);
        CHECK(one.brep && one.brep->IsSolid());
        if (!one.brep) continue;
        auto two = dn::cutGroove(*one.brep, l2, o, tol);
        if (!two.brep) std::printf("  %g degrees: %s\n", angle, two.why.c_str());
        CHECK(two.brep && two.brep->IsValid() && two.brep->IsSolid());
        if (!two.brep) continue;
        const double want = 16000 - 1.5 * (2 * 40 + 2 * length - 4 / s);
        const double v = dn::brepVolume(*two.brep).value;
        std::printf("  box, %g degrees: volume %.4f, exactly %.4f, %d faces\n", angle, v, want, two.brep->m_F.Count());
        CHECK(std::abs(v - want) < 0.01);
    }
    // Along a bar and round it, in both orders: the same solid.
    const ON_Plane end(ON_3dPoint(0, -30, 0), ON_3dVector::YAxis), middle(ON_3dPoint(0, 0, 0), ON_3dVector::YAxis);
    const std::unique_ptr<ON_Brep> bar(ON_BrepCylinder(ON_Cylinder(ON_Circle(end, 10), 60), true, true));
    const ON_LineCurve along(ON_3dPoint(0, -25, 10), ON_3dPoint(0, 25, 10));
    const ON_ArcCurve ring(ON_Circle(middle, 10));
    double volume[2] = {0, 1};
    for (int order = 0; order < 2; ++order) {
        auto one = dn::cutGroove(*bar, order ? static_cast<const ON_Curve&>(ring) : along, o, tol);
        CHECK(one.brep);
        if (!one.brep) continue;
        auto two = dn::cutGroove(*one.brep, order ? static_cast<const ON_Curve&>(along) : ring, o, tol);
        if (!two.brep) std::printf("  bar, order %d: %s\n", order, two.why.c_str());
        CHECK(two.brep && two.brep->IsValid() && two.brep->IsSolid());
        if (two.brep) volume[order] = dn::brepVolume(*two.brep).value;
    }
    std::printf("  bar: %.4f and %.4f\n", volume[0], volume[1]);
    CHECK(std::abs(volume[0] - volume[1]) < 0.02);
}

// Solids with faces in one plane, turned against each other: cut along each other's edges, not moved a hair.
TEST(fixes_77l_boolean_faces_in_one_plane)
{
    const double tol = 0.001;
    for (double angle : {0.0, 20.0, 45.0}) {
        const auto a = plainBox(ON_3dPoint(-10, -10, 0), ON_3dPoint(10, 10, 10));
        auto b = plainBox(ON_3dPoint(-3, -3, 4), ON_3dPoint(3, 3, 10));  // its top in a's top
        b->Rotate(angle * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        const dn::BooleanResult d = dn::booleanSolids(*a, *b, dn::BooleanOp::Difference, tol);
        CHECK(d.error.empty() && d.breps.size() == 1);
        if (d.breps.size() == 1) CHECK(std::abs(dn::brepVolume(*d.breps[0]).value - (4000 - 216)) < 1e-3);
        const dn::BooleanResult i = dn::booleanSolids(*a, *b, dn::BooleanOp::Intersection, tol);
        CHECK(i.error.empty() && i.breps.size() == 1);
        if (i.breps.size() == 1) CHECK(std::abs(dn::brepVolume(*i.breps[0]).value - 216) < 1e-3);
        b->Translate(ON_3dVector(0, 0, 6));  // standing on a's top
        const dn::BooleanResult u = dn::booleanSolids(*a, *b, dn::BooleanOp::Union, tol);
        CHECK(u.error.empty() && u.breps.size() == 1);
        if (u.breps.size() == 1) CHECK(std::abs(dn::brepVolume(*u.breps[0]).value - 4216) < 1e-3);
        std::printf("  %g degrees: %zu %zu %zu %s%s%s\n", angle, d.breps.size(), i.breps.size(), u.breps.size(), d.error.c_str(), i.error.c_str(), u.error.c_str());
        std::printf("  notes: [%s] [%s] [%s]\n", d.note.c_str(), i.note.c_str(), u.note.c_str());
    }
}

// ---------------------------------------------------------------- a form language's steps in their time (batch77_plan 77E)

// What the fillet step asks, once for every size, agrees with the check asked size by size; areas for comparing are
// close to the exact ones; the nearest face is the nearest.
TEST(fixes_77l_rounding_limits_once)
{
    const double tol = 0.001;
    const std::unique_ptr<ON_Brep> bar(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane(ON_3dPoint(0, -30, 0), ON_3dVector::YAxis), 10), 60), true, true));
    dn::GrooveOptions o;
    o.width = 2, o.depth = 1.5;
    auto g = dn::cutGroove(*bar, ON_LineCurve(ON_3dPoint(0, -25, 10), ON_3dPoint(0, 25, 10)), o, tol);
    CHECK(g.brep);
    if (!g.brep) return;
    const ON_Brep& b = *g.brep;
    std::vector<int> edges;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_ti.Count() == 2 && b.m_T[b.m_E[i].m_ti[0]].m_li != b.m_T[b.m_E[i].m_ti[1]].m_li) edges.push_back(i);
    const auto limits = dn::edgeRoundingLimits(b, edges);
    int refused = 0, taken = 0;
    for (double size : {0.2, 0.7, 1.2, 1.9, 3.0, 8.0})
        for (bool chamfer : {false, true}) {
            const std::string once = dn::edgeRoundingRefusal(limits, size, chamfer), each = dn::checkEdgeRounding(b, edges, size, chamfer);
            CHECK(once == each);
            (once.empty() ? taken : refused)++;
        }
    std::printf("  %zu edges: %d sizes taken, %d refused\n", edges.size(), taken, refused);
    CHECK(refused > 0 && taken > 0);
    const double exact = dn::brepArea(b).value, quick = dn::brepAreaQuick(b);
    std::printf("  area %.6f, quick %.6f\n", exact, quick);
    CHECK(std::abs(exact - quick) < 1e-4 * exact);
    for (int i = 0; i < 40; ++i) {
        const ON_3dPoint p(12 * std::cos(i * 0.7), -33 + 1.7 * i, 12 * std::sin(i * 0.7));
        double best = 1e300;
        for (int f = 0; f < b.m_F.Count(); ++f) {
            std::unique_ptr<ON_Brep> one(b.DuplicateFace(f, false));
            best = std::min(best, dn::nearestOnBrep(*one, p, tol).distance);
        }
        CHECK(std::abs(dn::nearestOnBrep(b, p, tol).distance - best) < 10 * tol);
    }
}

// ---------------------------------------------------------------- cusps in the mouchettes (batch46 47C, C19)

// Cusped heads: for every count, hub and bar they are drawn for, the bars trim to clean openings, and each bladder has a
// trefoil whose lobes meet in three sharp cusps.
TEST(fixes_77l_mouchette_cusps)
{
    using namespace dn::tracery;
    auto openingsOf = [](const MotifSpec& s, bool& clean) {
        std::vector<ProductCurve> centre;
        const auto g = motifGraph(s, "M");
        clean = g.has_value();
        if (!g) return std::vector<BarLoop>{};
        const Evaluation e = evaluate(*g);
        clean = clean && e.ok();
        for (const ProductResult& p : e.products)
            if (!isConstruction(p.name)) centre.insert(centre.end(), p.curves.begin(), p.curves.end());
        const BarRegions r = trimBars(centre, s.bar, 1);
        clean = clean && r.ok() && r.openings.size() == 1;
        if (!clean) return std::vector<BarLoop>{};
        for (const BarLoop& l : r.openings[0]) clean = clean && !loopSelfCrosses(l);
        return r.openings[0];
    };
    int cusped = 0, bad = 0;
    for (int n = 2; n <= 12; ++n)
        for (double q : {0.0, 0.1, 0.2, 0.25, 0.3, 0.4, 0.5, 0.6, 0.75})
            for (double w : {0.5, 1.0, 2.0, 3.0, 4.0, 6.0, 7.5, 9.0, 11.0}) {
                MotifSpec s;
                s.motif = "mouchettes", s.count = n, s.hub = q, s.bar = w, s.cusps = true;
                if (structureKey(s).find("/cusped") == std::string::npos) continue;
                ++cusped;
                bool clean = false;
                openingsOf(s, clean);
                if (!clean && bad++ < 5) std::printf("  n %d hub %g bar %g: not clean\n", n, q, w);
            }
    std::printf("  %d cusped designs, %d not clean\n", cusped, bad);
    CHECK(cusped > 200 && bad == 0);
    for (const char* name : {"mouchettes2", "whirl3"}) {
        const auto s = motifExample(name);
        CHECK(s && s->cusps);
        if (!s) continue;
        bool clean = false;
        int trefoils = 0;
        for (const BarLoop& l : openingsOf(*s, clean)) {
            // Three arcs of one radius, each meeting the next where the way turns right back (a cusp).
            if (l.edges.size() != 3) continue;
            bool foil = true;
            for (size_t i = 0; i < 3; ++i) {
                const ProductCurve &a = l.edges[i], &b = l.edges[(i + 1) % 3];
                foil = foil && a.isArc && b.isArc && std::abs(a.r - b.r) < 1e-9 * s->size && std::abs(std::hypot(a.c.x - b.c.x, a.c.y - b.c.y) - 2 * a.r) < 1e-6 * s->size;
            }
            trefoils += foil;
        }
        std::printf("  %s: %d trefoils in %d bladders\n", name, trefoils, s->count);
        CHECK(clean && trefoils == s->count);
    }
}

// ---------------------------------------------------------------- rounding where curved bodies met (batch58 scores, A2)

namespace {
struct CurvedPair {
    const char* name;
    std::unique_ptr<ON_Brep> a, b;
    dn::BooleanOp op;
};
std::vector<CurvedPair> curvedPairs()
{
    auto cyl = [](ON_3dPoint o, ON_3dVector d, double r, double h) {
        return std::unique_ptr<ON_Brep>(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane(o, d), r), h), true, true));
    };
    auto ball = [](ON_3dPoint o, double r) { return std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(o, r))); };
    std::vector<CurvedPair> c;
    c.push_back({"ball, bored", ball(ON_3dPoint(0, 0, 0), 20), cyl(ON_3dPoint(0, 0, -30), ON_3dVector::ZAxis, 6, 60), dn::BooleanOp::Difference});
    c.push_back({"cylinder, cross-bored", cyl(ON_3dPoint(0, 0, 0), ON_3dVector::ZAxis, 15, 50), cyl(ON_3dPoint(-30, 0, 25), ON_3dVector::XAxis, 6, 60), dn::BooleanOp::Difference});
    c.push_back({"cylinder and branch", cyl(ON_3dPoint(0, 0, 0), ON_3dVector::ZAxis, 15, 50), cyl(ON_3dPoint(0, 0, 25), ON_3dVector::XAxis, 6, 30), dn::BooleanOp::Union});
    c.push_back({"two balls", ball(ON_3dPoint(0, 0, 0), 20), ball(ON_3dPoint(18, 4, 2), 12), dn::BooleanOp::Union});  // rims crossing both seams
    c.push_back({"ball less a ball", ball(ON_3dPoint(0, 0, 0), 20), ball(ON_3dPoint(18, 4, 2), 12), dn::BooleanOp::Difference});
    // The fitted rim's two halves meet half a degree off at the seams.
    c.push_back({"cylinder less a ball", cyl(ON_3dPoint(0, 0, 0), ON_3dVector::ZAxis, 15, 50), ball(ON_3dPoint(15, 0, 25), 8), dn::BooleanOp::Difference});
    return c;
}
}  // namespace

TEST(fixes_77l_fillet_where_curved_bodies_met)
{
    const double tol = 0.001;
    for (const CurvedPair& c : curvedPairs()) {
        const auto r = dn::booleanSolids(*c.a, *c.b, c.op, tol);
        CHECK(r.breps.size() == 1);
        if (r.breps.size() != 1) continue;
        const ON_Brep& b = *r.breps[0];
        const auto rim = dn::edgesWhereMet(b, {c.a.get(), c.b.get()}, tol);
        CHECK(!rim.empty());
        const double before = dn::brepVolume(b).value;
        for (double radius : {1.0, 2.5}) {
            const auto f = dn::finishEdges(b, rim, dn::EdgeFinish::Fillet, radius, tol);
            CHECK(f.brep && f.brep->IsValid() && f.brep->IsSolid());
            if (!f.brep) {
                std::printf("  %s, R%g: %s\n", c.name, radius, f.why.empty() ? "" : f.why[0].c_str());
                continue;
            }
            // No slivers: every face is a fair size; material goes where an outer edge is rounded, comes at an inner one.
            double smallest = 1e300;
            for (int i = 0; i < f.brep->m_F.Count(); ++i) {
                const std::unique_ptr<ON_Brep> one(f.brep->DuplicateFace(i, false));
                smallest = std::min(smallest, dn::brepArea(*one).value);
            }
            const double change = dn::brepVolume(*f.brep).value - before;
            std::printf("  %s, R%g: %d faces, the smallest %.3g, volume %+.3f\n", c.name, radius, f.brep->m_F.Count(), smallest, change);
            CHECK(smallest > 5);
            CHECK(c.op == dn::BooleanOp::Union ? change > 0 : change < 0);
            CHECK(std::abs(change) < 0.015 * before);
        }
    }
}

// The same asked for with intent op=fillet edges="all": the size check took the curved face's own bend for its far side (0.23
// "across" on a ball of 40), and the seams were picked with the edges.
TEST(fixes_77l_intent_fillet_all_on_curved)
{
    const auto pairs = curvedPairs();
    for (size_t i : {size_t(0), size_t(1), size_t(5)}) {
        auto r = dn::booleanSolids(*pairs[i].a, *pairs[i].b, pairs[i].op, 0.001);
        CHECK(r.breps.size() == 1);
        if (r.breps.size() != 1) continue;
        const ON_Brep& b = *r.breps[0];
        std::vector<int> corners;
        int seams = 0;
        for (int e = 0; e < b.m_E.Count(); ++e)
            if (b.m_E[e].m_ti.Count() == 2 && b.m_T[b.m_E[e].m_ti[0]].m_li != b.m_T[b.m_E[e].m_ti[1]].m_li) corners.push_back(e);
            else ++seams;
        const std::string why = dn::checkEdgeRounding(b, corners, 1.0, false);
        std::printf("  %s: %zu edges, %d seams; %s\n", pairs[i].name, corners.size(), seams, why.empty() ? "R1 taken" : why.c_str());
        CHECK(why.empty());
        dn::Document doc;
        const auto id = doc.add(b);
        dn::json::Value args = dn::json::Value::object();
        args.set("op", dn::json::Value::string("fillet"));
        args.set("id", dn::json::Value::number(double(id)));
        args.set("edges", dn::json::Value::string("all"));
        args.set("radius", dn::json::Value::number(1));
        const auto e = dn::expandIntent(doc, args, ON_Plane::World_xy, 0, {});
        CHECK(e.why.empty());
        CHECK(!e.steps.empty());
        if (!e.steps.empty()) {
            const dn::json::Value* picked = e.steps[0].args.get("edges");
            CHECK(picked && picked->items.size() == corners.size());
        }
    }
}
