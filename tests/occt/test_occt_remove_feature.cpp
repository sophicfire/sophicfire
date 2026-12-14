// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RemoveFeature through OCCT's defeaturing (batch 25 card C, docs/commands/remove_feature.md 第 6 节). Built only with
// OCCT (dnurbs_occt_tests): OCCT's feature removal installed as the app does.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/Boolean.h"
#include "core/DirectEdit.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FaceEdit.h"
#include "core/Measure.h"
#include "core/OcctOnly.h"
#include "core/RemoveFeature.h"
#include "core/commands/RemoveFeatureCommand.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

void install()
{
    dn::occt::installEdgeRounding();
    dn::occt::installFeatureRemoval();
}

bool flat(const ON_Brep& b, int f) { return b.m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-7); }

// Faces whose bounding box lies inside the box [lo, hi] (padded a little).
std::vector<int> facesInside(const ON_Brep& b, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    std::vector<int> out;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BoundingBox bb = b.m_F[i].BoundingBox();
        const double e = 1e-4;
        if (bb.m_min.x >= lo.x - e && bb.m_min.y >= lo.y - e && bb.m_min.z >= lo.z - e && bb.m_max.x <= hi.x + e &&
            bb.m_max.y <= hi.y + e && bb.m_max.z <= hi.z + e)
            out.push_back(i);
    }
    return out;
}

std::vector<int> curvedFaces(const ON_Brep& b)
{
    std::vector<int> out;
    for (int i = 0; i < b.m_F.Count(); ++i)
        if (!flat(b, i)) out.push_back(i);
    return out;
}

// A 10 box with all 12 edges rounded 1.
std::unique_ptr<ON_Brep> roundedBox()
{
    auto b = box(0, 0, 0, 10, 10, 10);
    std::vector<int> all;
    for (int i = 0; i < b->m_E.Count(); ++i) all.push_back(i);
    return std::move(dn::occt::roundEdges(*b, all, 1, false, kTol).brep);
}

std::unique_ptr<ON_Brep> solidOp(std::unique_ptr<ON_Brep> a, std::unique_ptr<ON_Brep> b, dn::BooleanOp op)
{
    if (!a || !b) return nullptr;
    dn::BooleanResult r = dn::booleanSolids(*a, *b, op, kTol);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}

double ms(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

// 1 (overall card 6): a rounded box, one fillet face picked: the whole tangent chain goes, back to a sharp box.
TEST(remove_feature_rounded_box_chain)
{
    install();
    auto rb = roundedBox();
    CHECK(rb && rb->IsSolid() && rb->m_F.Count() == 26);
    if (!rb) return;
    const std::vector<int> curved = curvedFaces(*rb);
    CHECK(curved.size() == 20);
    if (curved.empty()) return;
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<int> chain = dn::filletChain(*rb, curved[0], kTol);
    std::printf("  rounded box: chain of %zu faces in %.0f ms\n", chain.size(), ms(t0));
    CHECK(chain == curved);
    // A flat face is no fillet: itself alone.
    int flatFace = -1;
    for (int i = 0; i < rb->m_F.Count() && flatFace < 0; ++i)
        if (flat(*rb, i)) flatFace = i;
    CHECK(dn::filletChain(*rb, flatFace, kTol) == std::vector<int>{flatFace});
    const auto t1 = std::chrono::steady_clock::now();
    dn::RemoveFeatureResult r = dn::removeFeatures(*rb, chain, kTol);
    std::printf("  rounded box: fillets removed in %.0f ms\n", ms(t1));
    CHECK(r.brep != nullptr);
    if (!r.brep) {
        std::printf("  why: %s\n", r.why.c_str());
        return;
    }
    CHECK(r.brep->IsValid() && r.brep->IsSolid());
    CHECK(r.brep->m_F.Count() == 6);
    CHECK(near(vol(*r.brep), 1000, 1e-6));
}

// 2 (overall card 7): a plate with a hole, the hole's wall picked: the plate is solid.
TEST(remove_feature_hole_filled)
{
    install();
    auto plate = plateWithHole();
    CHECK(plate != nullptr);
    if (!plate) return;
    const std::vector<int> wall = curvedFaces(*plate);
    CHECK(!wall.empty());
    dn::RemoveFeatureResult r = dn::removeFeatures(*plate, wall, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) {
        std::printf("  why: %s\n", r.why.c_str());
        return;
    }
    CHECK(r.brep->IsValid() && r.brep->IsSolid());
    CHECK(r.brep->m_F.Count() == 6);
    CHECK(near(vol(*r.brep), 400, 1e-6));
}

// 3: a boss on a plate removed.
TEST(remove_feature_boss)
{
    install();
    auto b = solidOp(box(0, 0, 0, 20, 10, 2), box(8, 3, 2, 12, 7, 5), dn::BooleanOp::Union);
    CHECK(b != nullptr);
    if (!b) return;
    CHECK(near(vol(*b), 400 + 48, 1e-6));
    const std::vector<int> boss = facesInside(*b, P(8, 3, 2), P(12, 7, 5));
    CHECK(boss.size() == 5);
    dn::RemoveFeatureResult r = dn::removeFeatures(*b, boss, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) {
        std::printf("  why: %s\n", r.why.c_str());
        return;
    }
    CHECK(r.brep->IsSolid() && r.brep->m_F.Count() == 6);
    CHECK(near(vol(*r.brep), 400, 1e-6));
}

// 4: a pocket filled.
TEST(remove_feature_pocket)
{
    install();
    auto b = solidOp(box(0, 0, 0, 20, 10, 4), box(8, 3, 3, 12, 7, 5), dn::BooleanOp::Difference);
    CHECK(b != nullptr);
    if (!b) return;
    CHECK(near(vol(*b), 800 - 16, 1e-6));
    // (Boolean's walls keep a little of their surface above the top: a face's box reaches z = 4.1.)
    const std::vector<int> pocket = facesInside(*b, P(8, 3, 3), P(12, 7, 4.5));
    CHECK(pocket.size() == 5);
    dn::RemoveFeatureResult r = dn::removeFeatures(*b, pocket, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) {
        std::printf("  why: %s\n", r.why.c_str());
        return;
    }
    CHECK(r.brep->IsSolid() && r.brep->m_F.Count() == 6);
    CHECK(near(vol(*r.brep), 800, 1e-6));
}

// 5: a fillet on a curved solid (a cylinder's top edge): the chain is the fillet alone, not the cylinder's side.
TEST(remove_feature_cylinder_fillet)
{
    install();
    auto c = cylinder(ON_xy_plane, 5, 10);
    const std::vector<int> top = edgesWhere(*c, [](const ON_3dPoint& p) { return std::abs(p.z - 10) < 1e-6; });
    CHECK(!top.empty());
    auto f = dn::occt::roundEdges(*c, top, 1, false, kTol).brep;
    CHECK(f && f->IsSolid());
    if (!f) return;
    // The fillet: the curved face that reaches neither the bottom nor below z = 8.5.
    int fillet = -1;
    for (int i = 0; i < f->m_F.Count(); ++i)
        if (!flat(*f, i) && f->m_F[i].BoundingBox().m_min.z > 8.5) fillet = i;
    CHECK(fillet >= 0);
    if (fillet < 0) return;
    const std::vector<int> chain = dn::filletChain(*f, fillet, kTol);
    CHECK(chain == std::vector<int>{fillet});
    dn::RemoveFeatureResult r = dn::removeFeatures(*f, chain, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) {
        std::printf("  why: %s\n", r.why.c_str());
        return;
    }
    CHECK(r.brep->IsSolid());
    CHECK(near(vol(*r.brep), ON_PI * 25 * 10, 1e-4));
}

// 7: a case that must fail cleanly: five faces of a box. Nothing changes, and the faces are named.
TEST(remove_feature_fails_cleanly)
{
    install();
    auto b = box(0, 0, 0, 10, 10, 10);
    dn::RemoveFeatureResult r = dn::removeFeatures(*b, {0, 1, 2, 3, 4}, kTol);
    CHECK(r.brep == nullptr);
    CHECK(!r.why.empty());
    CHECK(!r.failed.empty());
    std::printf("  five faces of a box: %s (%zu faces in red)\n", r.why.c_str(), r.failed.size());
    // Every face: refused before OCCT.
    r = dn::removeFeatures(*b, {0, 1, 2, 3, 4, 5}, kTol);
    CHECK(r.brep == nullptr && !r.why.empty());
    // 8: an open polysurface.
    dn::FaceEditResult open = dn::deleteFaces(*b, {0});
    CHECK(open.breps.size() == 1);
    if (open.breps.size() == 1) {
        r = dn::removeFeatures(*open.breps[0], {1}, kTol);
        CHECK(r.brep == nullptr && r.why.find("closed solids") != std::string::npos);
    }
}

// The command: Chain picks the whole chain, Chain=No one face; Enter removes it; one undo; a failure leaves the solid.
TEST(remove_feature_command)
{
    install();
    CHECK(dn::occtMissing("RemoveFeature").empty());
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    auto rb = roundedBox();
    if (!rb) return;
    const std::vector<int> curved = curvedFaces(*rb);
    const dn::ObjectId id = doc.add(*rb);
    auto cur = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    // Chain=No: one face picked (shown as one face's outline in the preview).
    run.typed("RemoveFeature");
    CHECK(run.active());
    run.typed("Chain=No");
    CHECK(!dn::RemoveFeatureCommand::chain());
    run.input(dn::Input::pickedFace(id, curved[0], ON_3dPoint::UnsetPoint));
    const size_t oneFace = run.preview(ON_3dPoint::UnsetPoint).shapes.size();
    run.typed("Chain=Yes");
    run.input(dn::Input::pickedFace(id, curved[0], ON_3dPoint::UnsetPoint));  // again: taken out
    CHECK(run.preview(ON_3dPoint::UnsetPoint).shapes.empty());
    run.input(dn::Input::pickedFace(id, curved[0], ON_3dPoint::UnsetPoint));  // the whole chain
    CHECK(run.preview(ON_3dPoint::UnsetPoint).shapes.size() > oneFace);
    CHECK(said.find("Tangent fillet chain: 20 faces") != std::string::npos);
    run.typed("");
    CHECK(!run.active());
    CHECK(cur()->m_F.Count() == 6 && cur()->IsSolid());
    CHECK(near(vol(*cur()), 1000, 1e-6));
    // 9: one undo.
    run.typed("Undo");
    CHECK(cur()->m_F.Count() == 26);
    // A failure: the solid stays, the faces show in red, the command goes on.
    doc.replace(id, *box(0, 0, 0, 10, 10, 10));
    run.typed("RemoveFeature");
    run.input(dn::Input::pickedFaces({{id, 0}, {id, 1}, {id, 2}, {id, 3}, {id, 4}}));
    run.typed("");
    CHECK(run.active());
    CHECK(cur()->m_F.Count() == 6 && near(vol(*cur()), 1000, 1e-9));
    const auto pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(!pv.marks.empty() && !pv.marks[0].curves.empty());
    CHECK(said.find("Not removed:") != std::string::npos);
    run.input(dn::Input::escape());
    CHECK(!run.active());
}

// 6: two rounded edges meeting at a corner (the top front edge and the front left upright). OCCT rounds them so they
// meet in a crease, not tangent: they are two chains, and removing one leaves the other. (Chain=No on a tangent chain:
// remove_feature_command.)
TEST(remove_feature_chain_no_one_fillet)
{
    install();
    auto b = box(0, 0, 0, 10, 10, 10);
    std::vector<int> two;
    for (int e : edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.y) < 1e-6 && std::abs(p.z - 10) < 1e-6; })) two.push_back(e);
    for (int e : edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.y) < 1e-6 && std::abs(p.x) < 1e-6; })) two.push_back(e);
    CHECK(two.size() == 2);
    auto f = dn::occt::roundEdges(*b, two, 1, false, kTol).brep;
    CHECK(f && f->IsSolid());
    if (!f) return;
    const std::vector<int> curved = curvedFaces(*f);
    std::printf("  two fillets: %d faces, %zu curved\n", f->m_F.Count(), curved.size());
    // The upright's fillet: the curved face reaching down to z = 0.
    int upright = -1;
    for (int i : curved)
        if (f->m_F[i].BoundingBox().m_min.z < 0.5) upright = i;
    CHECK(upright >= 0);
    if (upright < 0) return;
    CHECK(curved.size() == 2);
    CHECK(dn::filletChain(*f, upright, kTol) == std::vector<int>{upright});
    dn::RemoveFeatureResult r = dn::removeFeatures(*f, {upright}, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) {
        std::printf("  why: %s\n", r.why.c_str());
        return;
    }
    CHECK(r.brep->IsSolid());
    std::printf("  one fillet removed: %d faces, %zu curved, volume %.4f\n", r.brep->m_F.Count(), curvedFaces(*r.brep).size(), vol(*r.brep));
    CHECK(curvedFaces(*r.brep).size() >= 1);  // the top front fillet stays
    CHECK(vol(*r.brep) > vol(*f) && vol(*r.brep) < 1000);
}

// 修正 2026-11-19: the faces of a box with one rounded edge, plain and with its top pushed up, each picked in turn:
// the fillet comes off (none refused any more for the curves on a face ending 1e-4 apart, which OCCT allows); a flat face,
// no feature, comes back as the same solid and is refused, said so and shown in red.
TEST(remove_feature_each_face_of_a_filleted_box)
{
    install();
    dn::occt::installFaceOffsetting();
    dn::occt::installDirectEdit();
    auto b = box(0, 0, 0, 10, 10, 10);
    const std::vector<int> edge =
        edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.y) < 1e-6 && std::abs(p.z - 10) < 1e-6; });
    int fillets = 0, flats = 0;
    for (double radius : {0.3, 1.0, 2.0, 2.9}) {
        auto f = dn::occt::roundEdges(*b, edge, radius, false, kTol).brep;
        CHECK(f != nullptr);
        if (!f) continue;
        int top = -1;
        for (int i = 0; i < f->m_F.Count(); ++i)
            if (flat(*f, i) && dn::outwardNormal(*f, i).z > 0.99) top = i;
        for (double dist : {0.0, 2.3, 5.31}) {
            std::unique_ptr<ON_Brep> owned;
            const ON_Brep* s = f.get();
            if (dist > 0) {
                dn::FaceDrag d;
                d.distance = dist;
                owned = std::move(dn::dragFaces(*f, {top}, d, kTol).brep);
                CHECK(owned != nullptr);
                if (!owned) continue;
                s = owned.get();
            }
            const double full = 100 * (10 + dist);
            for (int fi = 0; fi < s->m_F.Count(); ++fi) {
                dn::RemoveFeatureResult r = dn::removeFeatures(*s, dn::filletChain(*s, fi, kTol), kTol);
                CHECK(r.why.find("not valid") == std::string::npos);
                if (!flat(*s, fi)) {
                    ++fillets;
                    CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid() && near(vol(*r.brep), full, 1e-6));
                } else if (r.brep) {
                    // A flat face taken off for real: the solid changed.
                    CHECK(std::abs(vol(*r.brep) - vol(*s)) > 1e-3);
                } else {
                    ++flats;
                    CHECK(!r.failed.empty());
                }
            }
        }
    }
    std::printf("  %d fillets removed, %d flat faces refused\n", fillets, flats);
    CHECK(fillets == 12);
}

// 修正 2026-11-19: small holes (radius 0.05 to 0.5 in a 20 x 10 x 2 plate) still come off: the check for "nothing changed"
// goes by the tolerance times the faces' area, far below what a hole takes away.
TEST(remove_feature_small_hole)
{
    install();
    int made = 0;
    for (double radius : {0.05, 0.1, 0.2, 0.5}) {
        auto plate = box(0, 0, 0, 20, 10, 2);
        auto hole = cylinder(ON_Plane(ON_3dPoint(10, 5, -1), ON_3dVector::ZAxis), radius, 4);
        auto holed = solidOp(std::move(plate), std::move(hole), dn::BooleanOp::Difference);
        if (!holed) {
            std::printf("  radius %.2f: the plate's hole could not be cut (Boolean), skipped\n", radius);
            continue;
        }
        ++made;
        const std::vector<int> wall = curvedFaces(*holed);
        CHECK(!wall.empty());
        dn::RemoveFeatureResult r = dn::removeFeatures(*holed, wall, kTol);
        if (!r.brep) std::printf("  radius %.2f why: %s\n", radius, r.why.c_str());
        CHECK(r.brep && r.brep->IsValid() && r.brep->IsSolid());
        if (r.brep) CHECK(near(vol(*r.brep), 400, 1e-6));
    }
    CHECK(made >= 2);
}
