// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Direct editing (batch 25, docs/commands/direct_pick_drag.md, section 6): faces picked on their own pushed, pulled, moved
// and turned with DNURBS's own planar way; faces picked and kept; one undo step; pushes into other solids joined or
// carved (DNURBS's own Boolean here; the OCCT side is tests/occt/test_occt_direct_edit.cpp).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/DirectEdit.h"
#include "core/Document.h"
#include "core/MoveFace.h"
#include "core/SurfaceTools.h"
#include "testing.h"
#include "timing.h"

namespace {
constexpr double kTol = 0.001;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0),
                       P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// An L standing on the XY plane: 10 x 4 foot, 4 x 10 leg, 5 high.
std::unique_ptr<ON_Brep> lShape()
{
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10), P(0, 0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 5), true, kTol, why);
}
int faceTowards(const ON_Brep& b, const ON_3dVector& n)
{
    int best = -1;
    double most = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const double d = dn::outwardNormal(b, i) * n;
        if (d > most) most = d, best = i;
    }
    return best;
}
double volume(const ON_Brep& b) { return std::abs(dn::meshVolume(b)); }
bool near(double a, double b, double eps = 1e-6) { return std::abs(a - b) <= eps; }
}  // namespace

TEST(direct_box_top_pushed_up_and_down)
{
    // Acceptance 1 (overall card 1): a box, its top pushed +5.
    auto b = box(0, 0, 0, 10, 10, 10);
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    dn::FaceDrag d;
    d.distance = 5;
    dn::FaceDragResult r = dn::dragFaces(*b, {top}, d, kTol);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == 6);
    if (r.brep) {
        CHECK(near(r.brep->BoundingBox().m_max.z, 15));
        CHECK(near(volume(*r.brep), 1500, 1e-4));
        CHECK(r.how == "planar");
        // The pushed face found again: the top of the new box.
        CHECK(r.faces.size() == 1 && r.faces[0] == faceTowards(*r.brep, ON_3dVector::ZAxis));
    }
    // Acceptance 8: in further than the box is thick: refused, with the reason.
    d.distance = -12;
    dn::FaceDragResult far = dn::dragFaces(*b, {top}, d, kTol);
    CHECK(!far.brep && !far.why.empty());
}

TEST(direct_l_shape_two_tops_together)
{
    // Acceptance 5: both tops of an L pushed +4 (the L's top is one face; its two side ends each along their own normal).
    auto l = lShape();
    CHECK(l && l->IsSolid());
    if (!l) return;
    const int top = faceTowards(*l, ON_3dVector::ZAxis);
    dn::FaceDrag d;
    d.distance = 4;
    dn::FaceDragResult r = dn::dragFaces(*l, {top}, d, kTol);
    CHECK(r.brep && near(r.brep->BoundingBox().m_max.z, 9));
    // Two opposite faces each out by 1 along their own normals: 2 wider.
    const int px = faceTowards(*l, ON_3dVector::XAxis), nx = faceTowards(*l, -ON_3dVector::XAxis);
    d.distance = 1;
    dn::FaceDragResult w = dn::dragFaces(*l, {px, nx}, d, kTol);
    CHECK(w.brep && w.brep->IsSolid());
    if (w.brep) {
        const ON_BoundingBox bb = w.brep->BoundingBox();
        CHECK(near(bb.m_min.x, -1) && near(bb.m_max.x, 11));
        CHECK(w.faces.size() == 2 && w.faces[0] >= 0 && w.faces[1] >= 0);
    }
}

TEST(direct_side_moved_and_turned)
{
    // Acceptance 6: a box's side moved in its own plane, and turned 10 degrees about a line in it.
    auto b = box(0, 0, 0, 10, 10, 10);
    const int side = faceTowards(*b, ON_3dVector::XAxis);
    dn::FaceDrag m;
    m.kind = dn::FaceDrag::Kind::Move;
    m.move = ON_3dVector(2, 0, 0);
    dn::FaceDragResult r = dn::dragFaces(*b, {side}, m, kTol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 1200, 1e-4));

    dn::FaceDrag t;
    t.kind = dn::FaceDrag::Kind::Rotate;
    // About the side's bottom edge's line (x = 10, z = 0, along y): the top of the side leans out.
    t.rotation.Rotation(10 * ON_PI / 180, ON_3dVector::YAxis, P(10, 0, 0));
    r = dn::dragFaces(*b, {side}, t, kTol);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == 6);
    if (r.brep) {
        const double grow = 10 * std::tan(10 * ON_PI / 180);
        CHECK(near(r.brep->BoundingBox().m_max.x, 10 + grow, 1e-6));
        CHECK(near(volume(*r.brep), 1000 + 0.5 * 10 * grow * 10, 1e-3));
    }
}

TEST(direct_curved_without_occt_says_so)
{
    // No OCCT installed in the core tests: a cylinder's face is refused with the reason, nothing made.
    std::string why;
    auto c = dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_xy_plane, 5)), ON_3dVector(0, 0, 10), true, kTol, why);
    CHECK(c != nullptr);
    if (!c || dn::faceOffsettingAvailable() || dn::faceStretchingAvailable()) return;
    dn::FaceDrag d;
    d.distance = 2;
    dn::FaceDragResult r = dn::dragFaces(*c, {faceTowards(*c, ON_3dVector::ZAxis)}, d, kTol);
    CHECK(!r.brep && r.why.find("OCCT") != std::string::npos);
    // The stretch's cut is still found (a flat top over straight sides).
    CHECK(dn::stretchCut(*c, {faceTowards(*c, ON_3dVector::ZAxis)}, kTol, why).has_value());
}

TEST(direct_stretch_cut_refuses_where_it_cannot)
{
    // Two faces not facing one way: no stretch.
    auto b = box(0, 0, 0, 10, 10, 10);
    std::string why;
    CHECK(!dn::stretchCut(*b, {faceTowards(*b, ON_3dVector::ZAxis), faceTowards(*b, ON_3dVector::XAxis)}, kTol, why));
    CHECK(!why.empty());
    // The L's foot end (+x face, at x = 10) has the leg's free end face standing apart, not joined: all right
    // (it is a wall); the box's top: a cut just below.
    auto cut = dn::stretchCut(*b, {faceTowards(*b, ON_3dVector::ZAxis)}, kTol, why);
    CHECK(cut.has_value());
    if (cut) CHECK(cut->origin.z < 10 && cut->origin.z > 9.8 && near(cut->zaxis.z, 1));
}

TEST(direct_document_faces_picked_applied_one_undo)
{
    dn::setPushBoolean(dn::PushBoolean::Auto);
    dn::Document doc;
    const dn::ObjectId a = doc.add(*box(0, 0, 0, 10, 10, 10));
    const ON_Brep* ab = ON_Brep::Cast(doc.find(a)->geometry.get());
    const int top = faceTowards(*ab, ON_3dVector::ZAxis);
    doc.setFaceParts({{a, top}});
    CHECK(doc.faceParts().size() == 1);
    // The plane the gumball sits on: the top's middle, z up.
    const ON_Plane frame = dn::facePartsFrame(doc);
    CHECK(frame.origin.DistanceTo(P(5, 5, 10)) < 1e-6 && near(frame.zaxis.z, 1));
    // The preview: the result's edges, the object quiet.
    dn::FaceDrag d;
    d.distance = 5;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::Preview pv = dn::faceDragPreview(doc, d);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(!pv.shapes.empty() && pv.quiet.size() == 1);
    std::printf("  box push preview: %.2f ms\n", ms);
    CHECK(ms < testing::loadScaled(50));
    const size_t undoBefore = doc.undoCount();
    dn::FaceDragApplied ap = dn::applyFaceDrag(doc, d);
    CHECK(ap.changed == 1 && ap.joined == 0);
    CHECK(doc.undoCount() == undoBefore + 1);
    CHECK(near(ON_Brep::Cast(doc.find(a)->geometry.get())->BoundingBox().m_max.z, 15));
    // The top is still picked, on the new box: pushed again it goes on up.
    CHECK(doc.faceParts().size() == 1);
    dn::applyFaceDrag(doc, d);
    CHECK(near(ON_Brep::Cast(doc.find(a)->geometry.get())->BoundingBox().m_max.z, 20));
    doc.undo();
    doc.undo();
    CHECK(near(ON_Brep::Cast(doc.find(a)->geometry.get())->BoundingBox().m_max.z, 10));
    // The picked faces go when the object changes otherwise, and with the selection.
    doc.setFaceParts({{a, 0}});
    doc.clearSelection();
    CHECK(doc.faceParts().empty());
    // A refused drag changes nothing.
    doc.setFaceParts({{a, top}});
    d.distance = -20;
    ap = dn::applyFaceDrag(doc, d);
    CHECK(ap.changed == 0 && !ap.why.empty());
    CHECK(doc.undoCount() == undoBefore);
}

TEST(direct_push_into_another_box_dnurbs_boolean)
{
    // Acceptance 3 with DNURBS's own Boolean (no OCCT in the core tests): pushed up into a box above, one solid.
    dn::setPushBoolean(dn::PushBoolean::Auto);
    dn::Document doc;
    const dn::ObjectId a = doc.add(*box(0, 0, 0, 10, 10, 10));
    const dn::ObjectId b = doc.add(*box(2, 2, 12, 8, 8, 16));
    // A box beside that the push does not reach stays as it is.
    const dn::ObjectId far = doc.add(*box(30, 0, 0, 40, 10, 10));
    doc.setFaceParts({{a, faceTowards(*ON_Brep::Cast(doc.find(a)->geometry.get()), ON_3dVector::ZAxis)}});
    dn::FaceDrag d;
    d.distance = 4;
    dn::FaceDragApplied ap = dn::applyFaceDrag(doc, d);
    CHECK(ap.changed == 1 && ap.joined == 1);
    CHECK(doc.find(b) == nullptr && doc.find(far) != nullptr);
    const ON_Brep* j = ON_Brep::Cast(doc.find(a)->geometry.get());
    CHECK(j && j->IsSolid() && near(volume(*j), 1400 + 36 * 2, 1e-3));
    doc.undo();
    CHECK(doc.find(b) != nullptr);
    // Boolean=None: only the face moves.
    dn::setPushBoolean(dn::PushBoolean::None);
    doc.setFaceParts({{a, faceTowards(*ON_Brep::Cast(doc.find(a)->geometry.get()), ON_3dVector::ZAxis)}});
    ap = dn::applyFaceDrag(doc, d);
    CHECK(ap.joined == 0 && doc.find(b) != nullptr);
    dn::setPushBoolean(dn::PushBoolean::Auto);
}
