// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Direct editing with OCCT (batch 25, docs/commands/direct_pick_drag.md): a pushed flat face of a filleted solid stretches
// it (the fillets go along), curved faces offset, a push into another solid joins it or carves it. Built only with OCCT
// (dnurbs_occt_tests): installed as the app does.
#include <chrono>
#include <cmath>
#include <memory>

#include "core/DirectEdit.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/MoveFace.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctStretch.h"
#include "occt/occt_shapes.h"
#include "testing.h"
#include "timing.h"

using namespace occt_shapes;

namespace {
double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
void install()
{
    dn::occt::installFaceOffsetting();
    dn::occt::installDirectEdit();
}
int faceFacing(const ON_Brep& b, const ON_3dVector& dir)
{
    int best = -1;
    double most = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const double d = dn::outwardNormal(b, i) * dir;
        if (d > most) most = d, best = i;
    }
    return best;
}
// A 10 x 10 x 10 box with all twelve edges rounded (radius 1) by OCCT.
std::unique_ptr<ON_Brep> filletedBox()
{
    auto b = box(0, 0, 0, 10, 10, 10);
    std::vector<int> all;
    for (int i = 0; i < b->m_E.Count(); ++i) all.push_back(i);
    dn::OcctEdgeResult r = dn::occt::roundEdges(*b, all, 1.0, false, kTol);
    return std::move(r.brep);
}
double zSize(const ON_Brep& b)
{
    const ON_BoundingBox bb = b.BoundingBox();
    return bb.m_max.z - bb.m_min.z;
}
}  // namespace

TEST(direct_filleted_box_top_pushed_up_stretches)
{
    install();
    auto b = filletedBox();
    CHECK(b != nullptr);
    if (!b) return;
    const int top = faceFacing(*b, ON_3dVector::ZAxis);
    std::string why;
    auto cut = dn::stretchCut(*b, {top}, kTol, why);
    CHECK(cut.has_value());
    const double v0 = vol(*b);
    dn::FaceDrag d;
    d.distance = 5;
    const auto t0 = std::chrono::steady_clock::now();
    dn::FaceDragResult r = dn::dragFaces(*b, {top}, d, kTol);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    CHECK(r.how == "stretch");
    CHECK(r.brep->IsValid());
    CHECK(r.brep->IsSolid());
    CHECK(near(zSize(*r.brep), 15, 1e-6));
    // The box's section (10 x 10 less the four corner rounds) times 5.
    const double section = 100 - (4 - ON_PI);
    CHECK(near(vol(*r.brep), v0 + 5 * section, 1e-4));
    // As many faces as before (the fillets stretched, not cut into pieces).
    // The stretched fillets come back in a few pieces each (straight piece, swept piece): valid, not merged.
    CHECK(r.brep->m_F.Count() <= b->m_F.Count() + 12);
    CHECK(r.faces.size() == 1 && r.faces[0] >= 0);
    std::printf("  filleted box push +5: %.1f ms\n", ms);
    CHECK(ms < testing::loadScaled(0.5) * 1000);  // card 56A
}

TEST(direct_filleted_box_top_pushed_down)
{
    install();
    auto b = filletedBox();
    if (!b) return;
    const int top = faceFacing(*b, ON_3dVector::ZAxis);
    dn::FaceDrag d;
    d.distance = -3;
    dn::FaceDragResult r = dn::dragFaces(*b, {top}, d, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(r.brep->IsSolid());
        CHECK(near(zSize(*r.brep), 7, 1e-6));
    }
    // Further than the straight part: refused, with the reason.
    d.distance = -8.5;  // the cut is at 8.9, the bottom fillets reach 1
    dn::FaceDragResult far = dn::dragFaces(*b, {top}, d, kTol);
    CHECK(far.brep == nullptr);
    CHECK(!far.why.empty());
}

TEST(direct_cylinder_side_offset)
{
    install();
    auto c = cylinder(ON_xy_plane, 5, 10);
    int side = -1;
    for (int i = 0; i < c->m_F.Count(); ++i) {
        ON_Plane pl;
        if (!c->m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-6)) side = i;
    }
    dn::FaceDrag d;
    d.distance = 2;
    dn::FaceDragResult r = dn::dragFaces(*c, {side}, d, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(r.how == "offset");
        CHECK(near(vol(*r.brep), ON_PI * 49 * 10, 1e-4));
    }
    // Moving a curved solid's face sideways is refused.
    dn::FaceDrag m;
    m.kind = dn::FaceDrag::Kind::Move;
    m.move = ON_3dVector(1, 0, 0);
    const int top = faceFacing(*c, ON_3dVector::ZAxis);
    dn::FaceDragResult side2 = dn::dragFaces(*c, {top}, m, kTol);
    CHECK(side2.brep == nullptr);
    // Straight up along its normal it is a push.
    m.move = ON_3dVector(0, 0, 2);
    dn::FaceDragResult up = dn::dragFaces(*c, {top}, m, kTol);
    CHECK(up.brep != nullptr);
    if (up.brep) CHECK(near(zSize(*up.brep), 12, 1e-6));
}

TEST(direct_push_into_another_box_joins_and_carves)
{
    install();
    dn::setPushBoolean(dn::PushBoolean::Auto);
    // Acceptance 3 (overall card 10): a box's top pushed up into a box above it: one solid.
    dn::Document doc;
    const dn::ObjectId a = doc.add(*box(0, 0, 0, 10, 10, 10));
    const dn::ObjectId b = doc.add(*box(2, 2, 12, 8, 8, 16));
    const ON_Brep* ab = ON_Brep::Cast(doc.find(a)->geometry.get());
    doc.setFaceParts({{a, faceFacing(*ab, ON_3dVector::ZAxis)}});
    dn::FaceDrag d;
    d.distance = 4;
    dn::FaceDragApplied ap = dn::applyFaceDrag(doc, d);
    CHECK(ap.changed == 1);
    CHECK(ap.joined == 1);
    CHECK(doc.find(b) == nullptr);
    const ON_Brep* joined = ON_Brep::Cast(doc.find(a)->geometry.get());
    CHECK(joined && joined->IsSolid());
    if (joined) CHECK(near(vol(*joined), 1400 + 6 * 6 * 2, 1e-6));
    // One undo step puts both back.
    doc.undo();
    CHECK(doc.find(b) != nullptr);
    CHECK(near(vol(*ON_Brep::Cast(doc.find(a)->geometry.get())), 1000, 1e-9));

    // Pushed in: a bar passing through the box near its top is carved where the top face swept.
    dn::Document doc2;
    const dn::ObjectId c = doc2.add(*box(0, 0, 0, 10, 10, 10));
    const dn::ObjectId bar = doc2.add(*box(-5, 4, 7, 15, 6, 9));
    const ON_Brep* cb = ON_Brep::Cast(doc2.find(c)->geometry.get());
    doc2.setFaceParts({{c, faceFacing(*cb, ON_3dVector::ZAxis)}});
    d.distance = -4;  // the top goes from 10 to 6, sweeping z 6..10
    ap = dn::applyFaceDrag(doc2, d);
    CHECK(ap.carved == 1);
    double barVol = 0;
    for (const dn::Object& o : doc2.objects())
        if (o.id != c) barVol += vol(*ON_Brep::Cast(o.geometry.get()));
    CHECK(near(barVol, 20 * 2 * 2 - 10 * 2 * 2, 1e-6));  // the 10-long middle of the bar is gone
    (void)bar;

    // Boolean=None: only the face moves.
    dn::setPushBoolean(dn::PushBoolean::None);
    dn::Document doc3;
    const dn::ObjectId e = doc3.add(*box(0, 0, 0, 10, 10, 10));
    const dn::ObjectId f = doc3.add(*box(2, 2, 12, 8, 8, 16));
    doc3.setFaceParts({{e, faceFacing(*ON_Brep::Cast(doc3.find(e)->geometry.get()), ON_3dVector::ZAxis)}});
    d.distance = 4;
    ap = dn::applyFaceDrag(doc3, d);
    CHECK(ap.joined == 0);
    CHECK(doc3.find(f) != nullptr);
    CHECK(near(vol(*ON_Brep::Cast(doc3.find(e)->geometry.get())), 1400, 1e-9));
    dn::setPushBoolean(dn::PushBoolean::Auto);
}

TEST(direct_preview_frames_fast_on_curved_solids)
{
    // Acceptance 11: a drag frame on a filleted box (stretch) and on a cylinder's side (offset) is drawn in well under
    // 50 ms: the lines are moved, the solid itself is made on release.
    install();
    dn::Document doc;
    const dn::ObjectId a = doc.add(*filletedBox());
    const dn::ObjectId c = doc.add(*cylinder(ON_Plane(P(30, 0, 0), ON_3dVector::ZAxis), 5, 10));
    int side = -1;
    const ON_Brep* cb = ON_Brep::Cast(doc.find(c)->geometry.get());
    for (int i = 0; i < cb->m_F.Count(); ++i) {
        ON_Plane pl;
        if (!cb->m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-6)) side = i;
    }
    for (int round = 0; round < 2; ++round) {
        if (round == 0) doc.setFaceParts({{a, faceFacing(*ON_Brep::Cast(doc.find(a)->geometry.get()), ON_3dVector::ZAxis)}});
        else doc.setFaceParts({{c, side}});
        double worst = 0;
        for (int k = 1; k <= 10; ++k) {
            dn::FaceDrag d;
            d.distance = 0.5 * k;
            const auto t0 = std::chrono::steady_clock::now();
            const dn::Preview pv = dn::faceDragPreview(doc, d);
            worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            CHECK(!pv.shapes.empty());
            CHECK(pv.readout.find(round == 0 ? "stretch" : "offset") != std::string::npos);
        }
        std::printf("  %s preview, worst frame: %.2f ms\n", round == 0 ? "filleted box" : "cylinder side", worst);
        CHECK(worst < 50);
    }
}

TEST(direct_two_sides_of_a_filleted_box_stretched_in_turn)
{
    // Two side faces facing different ways, each next to a fillet: stretched one after the other (offsetting a face
    // tangent to a fillet cannot be done).
    install();
    auto b = filletedBox();
    if (!b) return;
    const int px = faceFacing(*b, ON_3dVector::XAxis), ny = faceFacing(*b, -ON_3dVector::YAxis);
    dn::FaceDrag d;
    d.distance = 2;
    dn::FaceDragResult r = dn::dragFaces(*b, {px, ny}, d, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    CHECK(r.how == "stretch" && r.brep->IsSolid() && r.brep->IsValid());
    const ON_BoundingBox bb = r.brep->BoundingBox();
    CHECK(near(bb.m_max.x, 12, 1e-6) && near(bb.m_min.y, -2, 1e-6) && near(bb.m_max.z, 10, 1e-6));
    CHECK(r.faces.size() == 2 && r.faces[0] >= 0 && r.faces[1] >= 0);
}
