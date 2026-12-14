// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetFace, DraftFace and Thicken through OCCT (batch 25B, docs/commands/offset_draft_thicken.md, 第 5 节). Built only
// with OCCT (dnurbs_occt_tests): the face operations installed as the app does.
#include <chrono>
#include <cmath>
#include <memory>

#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FaceOps.h"
#include "core/Measure.h"
#include "core/commands/FaceOpsCommands.h"
#include "occt/OcctFaceOps.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

int faceFacing(const ON_Brep& b, const ON_3dVector& dir)
{
    int best = -1;
    double most = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const double d = dn::faceMiddleNormal(b, i).normal * dir;
        if (d > most) most = d, best = i;
    }
    return best;
}

int curvedFace(const ON_Brep& b)
{
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_Plane pl;
        if (!b.m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-6)) return i;
    }
    return -1;
}

bool goodSolid(const ON_Brep& b) { return b.IsValid() && b.IsSolid() && vol(b) > 0; }

// A 10 x 10 plane at z = 0 (normal up).
std::unique_ptr<ON_Brep> plane10()
{
    ON_PlaneSurface ps(ON_xy_plane);
    ps.SetExtents(0, ON_Interval(0, 10), true);
    ps.SetExtents(1, ON_Interval(0, 10), true);
    auto b = std::make_unique<ON_Brep>();
    b->NewFace(ps);
    return b;
}

// A gently bumped 10 x 10 surface (cubic, 4 x 4 control points).
std::unique_ptr<ON_Brep> bumpy()
{
    ON_NurbsSurface ns(3, false, 4, 4, 4, 4);
    for (int k = 0; k < 6; ++k) {
        const double t = k < 3 ? 0 : 1;
        ns.SetKnot(0, k, t * 10);
        ns.SetKnot(1, k, t * 10);
    }
    const double z[4][4] = {{0, 0.5, 0.5, 0}, {0.5, 2, 1.5, 0.5}, {0.5, 1.5, 2.5, 0.5}, {0, 0.5, 0.5, 0}};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) ns.SetCV(i, j, ON_3dPoint(i * 10.0 / 3, j * 10.0 / 3, z[i][j]));
    auto b = std::make_unique<ON_Brep>();
    b->NewFace(ns);
    return b;
}

// A 10 x 10 x 10 box with its top taken away (five faces, open).
std::unique_ptr<ON_Brep> openBox()
{
    auto b = box(0, 0, 0, 10, 10, 10);
    const int top = topFace(*b);
    b->DeleteFace(b->m_F[top], true);
    b->Compact();
    return b;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::occt::installFaceOps();
        dn::FaceOpCommand::setBackground(false);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    void face(dn::ObjectId id, int f) { run.input(dn::Input::pickedFace(id, f, ON_3dPoint::UnsetPoint)); }
    dn::Preview preview() const { return run.preview(ON_3dPoint::UnsetPoint); }
    // The arrow dragged so that the mouse ray crosses its line at `to` from its base.
    void drag(double to)
    {
        const auto h = run.prompt().dragHandle;
        if (!h) return;
        ON_3dVector dir = h->dir;
        dir.Unitize();
        ON_3dVector across = ON_CrossProduct(dir, ON_3dVector::ZAxis);
        if (!across.Unitize()) across = ON_3dVector::XAxis;
        auto send = [&](int part, double t) {
            const ON_3dPoint q = h->base + t * dir;
            run.setCursorRay(ON_Line(q - 50 * across, q + 50 * across), {});
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = part;
            run.input(in);
        };
        const double from = (h->tip - h->base) * dir;
        send(0, from);
        send(1, (from + to) / 2);
        send(1, to);
        send(2, to);
    }
};

}  // namespace

// ---------------------------------------------------------------- OffsetFace

// Row 1 (overall card row 3): a cylinder's side offset 2: radius 7, the caps follow.
TEST(offset_face_1_cylinder_side_out)
{
    dn::occt::installFaceOps();
    auto c = cylinder(ON_xy_plane, 5, 10);
    const int side = curvedFace(*c);
    CHECK(side >= 0);
    dn::MoveFacesResult r = dn::offsetFacesBy(*c, {side}, 2, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(goodSolid(*r.brep));
        CHECK(near(vol(*r.brep), ON_PI * 49 * 10, 1e-4));
        // Every corner of the result 7 from the axis, at z 0 or 10.
        for (int i = 0; i < r.brep->m_V.Count(); ++i) {
            const ON_3dPoint p = r.brep->m_V[i].point;
            CHECK(std::abs(std::hypot(p.x, p.y) - 7) < 1e-3 && (std::abs(p.z) < 1e-6 || std::abs(p.z - 10) < 1e-6));
        }
        CHECK(dn::checkGeometry(*r.brep, kTol).valid);
    }
}

// Row 2: inwards 1: radius 4.
TEST(offset_face_2_cylinder_side_in)
{
    dn::occt::installFaceOps();
    auto c = cylinder(ON_xy_plane, 5, 10);
    dn::MoveFacesResult r = dn::offsetFacesBy(*c, {curvedFace(*c)}, -1, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) CHECK(near(vol(*r.brep), ON_PI * 16 * 10, 1e-4));
}

// Row 3: a box's top and one side together, each 2 out along its own normal.
TEST(offset_face_3_box_two_faces)
{
    dn::occt::installFaceOps();
    auto b = box(0, 0, 0, 10, 10, 10);
    const int top = faceFacing(*b, ON_3dVector::ZAxis), right = faceFacing(*b, ON_3dVector::XAxis);
    dn::MoveFacesResult r = dn::offsetFacesBy(*b, {top, right}, 2, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(goodSolid(*r.brep));
        CHECK(near(vol(*r.brep), 12 * 10 * 12, 1e-6));
    }
}

// Row 4: inwards further than the radius: refused with the reason.
TEST(offset_face_4_too_far_refused)
{
    dn::occt::installFaceOps();
    auto c = cylinder(ON_xy_plane, 5, 10);
    dn::MoveFacesResult r = dn::offsetFacesBy(*c, {curvedFace(*c)}, -6, kTol);
    CHECK(!r.brep);
    CHECK(!r.why.empty());
}

// The command: faces clicked, the arrow and preview at once; dragged; typed; Enter; one Undo back.
TEST(offset_face_command_drag_type_undo)
{
    Session s;
    auto c = cylinder(ON_xy_plane, 5, 10);
    const int side = curvedFace(*c);
    const dn::ObjectId id = s.doc.add(*c);
    s.type({"OffsetFace", "Distance", "1"});
    CHECK(s.run.active() && !s.run.prompt().dragHandle);
    s.face(id, side);
    CHECK(s.run.prompt().dragHandle.has_value());
    auto pv = s.preview();
    CHECK(pv.handle && !pv.handle->bad && pv.handle->text == "D 1.00");
    CHECK(!pv.shapes.empty());
    s.drag(3.04);  // steps of 0.1
    pv = s.preview();
    CHECK(pv.handle && pv.handle->text == "D 3.00");
    s.type({"2"});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(near(vol(*s.brep(id)), ON_PI * 49 * 10, 1e-4));
    CHECK(s.said.find("1 face offset by 2.00") != std::string::npos);
    s.type({"Undo"});
    CHECK(near(vol(*s.brep(id)), ON_PI * 25 * 10, 1e-6));
}

// Row 4 in the command: a distance that cannot be made: red, Enter does nothing.
TEST(offset_face_command_bad_value_keeps)
{
    Session s;
    auto c = cylinder(ON_xy_plane, 5, 10);
    const int side = curvedFace(*c);
    const dn::ObjectId id = s.doc.add(*c);
    s.type({"OffsetFace", "1"});
    s.face(id, side);
    s.type({"-6"});
    const auto pv = s.preview();
    CHECK(pv.handle && pv.handle->bad);
    CHECK(!pv.shapes.empty());  // the last that could be made stays
    s.run.input(dn::Input::enter());
    CHECK(s.run.active());
    CHECK(s.said.find("Cannot offset") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(near(vol(*s.brep(id)), ON_PI * 25 * 10, 1e-6));
}

// ---------------------------------------------------------------- DraftFace

namespace {
// The four sides of a box.
std::vector<int> sides(const ON_Brep& b)
{
    return {faceFacing(b, ON_3dVector::XAxis), faceFacing(b, -ON_3dVector::XAxis), faceFacing(b, ON_3dVector::YAxis),
            faceFacing(b, -ON_3dVector::YAxis)};
}
// Width in x of the brep's vertices at height z.
double widthAt(const ON_Brep& b, double z)
{
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i < b.m_V.Count(); ++i)
        if (std::abs(b.m_V[i].point.z - z) < 1e-6) lo = std::min(lo, b.m_V[i].point.x), hi = std::max(hi, b.m_V[i].point.x);
    return hi - lo;
}
}  // namespace

// Row 5 (overall card row 4): the four sides of a block drafted 5° from its bottom: smaller at the top, the bottom kept.
TEST(draft_face_5_block_sides_from_bottom)
{
    dn::occt::installFaceOps();
    auto b = box(0, 0, 0, 10, 10, 10);
    ON_Plane bottom(ON_3dPoint(0, 0, 0), -ON_3dVector::ZAxis);
    dn::MoveFacesResult r = dn::draftFaces(*b, sides(*b), ON_3dVector::ZAxis, bottom, 5 * ON_PI / 180, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(goodSolid(*r.brep));
        CHECK(r.brep->m_F.Count() == 6);
        const double in = 10 * std::tan(5 * ON_PI / 180);
        CHECK(std::abs(widthAt(*r.brep, 0) - 10) < 1e-4);
        CHECK(std::abs(widthAt(*r.brep, 10) - (10 - 2 * in)) < 1e-4);
        const double a1 = 100, a2 = (10 - 2 * in) * (10 - 2 * in);
        CHECK(near(vol(*r.brep), 10.0 / 3 * (a1 + a2 + std::sqrt(a1 * a2)), 1e-5));
        CHECK(dn::checkGeometry(*r.brep, kTol).valid);
    }
}

// Row 6: −5°: larger at the top.
TEST(draft_face_6_negative_angle)
{
    dn::occt::installFaceOps();
    auto b = box(0, 0, 0, 10, 10, 10);
    ON_Plane bottom(ON_3dPoint(0, 0, 0), -ON_3dVector::ZAxis);
    dn::MoveFacesResult r = dn::draftFaces(*b, sides(*b), ON_3dVector::ZAxis, bottom, -5 * ON_PI / 180, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) CHECK(std::abs(widthAt(*r.brep, 10) - (10 + 2 * 10 * std::tan(5 * ON_PI / 180))) < 1e-4);
}

// A cylinder's side drafted (B-spline faces that are really a cylinder are made one first): a cone frustum.
TEST(draft_face_cylinder_side)
{
    dn::occt::installFaceOps();
    auto c = cylinder(ON_xy_plane, 5, 10);
    dn::MoveFacesResult r = dn::draftFaces(*c, {curvedFace(*c)}, ON_3dVector::ZAxis, ON_xy_plane, 10 * ON_PI / 180, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(goodSolid(*r.brep));
        const double r2 = 5 - 10 * std::tan(10 * ON_PI / 180);
        CHECK(near(vol(*r.brep), ON_PI * 10 / 3 * (25 + r2 * r2 + 5 * r2), 1e-3));
    }
}

// The command, rows 5 and 7: faces, the bottom as neutral face (or Enter for the construction plane), an angle, Enter.
TEST(draft_face_command_neutral_face_and_cplane)
{
    for (int useCPlane = 0; useCPlane < 2; ++useCPlane) {
        Session s;
        const dn::ObjectId id = s.doc.add(*box(0, 0, 0, 10, 10, 10));
        const ON_Brep* b = s.brep(id);
        s.type({"DraftFace"});
        for (int f : sides(*b)) s.face(id, f);
        s.run.input(dn::Input::enter());
        if (useCPlane) s.run.input(dn::Input::enter());
        else s.face(id, faceFacing(*b, -ON_3dVector::ZAxis));
        CHECK(s.run.prompt().dragHandle.has_value());
        s.type({"5"});
        auto pv = s.preview();
        CHECK(pv.handle && !pv.handle->bad && pv.handle->text == "5.0°");
        s.run.input(dn::Input::enter());
        CHECK(!s.run.active());
        CHECK(std::abs(widthAt(*s.brep(id), 10) - (10 - 20 * std::tan(5 * ON_PI / 180))) < 1e-4);
        CHECK(std::abs(widthAt(*s.brep(id), 0) - 10) < 1e-4);
        s.type({"Undo"});
        CHECK(near(vol(*s.brep(id)), 1000, 1e-9));
    }
}

// The angle arrow dragged: the angle follows in steps of 0.5°.
TEST(draft_face_command_drag)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*box(0, 0, 0, 10, 10, 10));
    const ON_Brep* b = s.brep(id);
    s.type({"DraftFace", "Angle", "5"});
    s.face(id, faceFacing(*b, ON_3dVector::XAxis));
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    // The middle of the face is 5 over the neutral plane, the stem 5/3 (at least 1): 10° is at 5/3 + 5·tan 10°.
    s.drag(5.0 / 3 + 5 * std::tan(10.1 * ON_PI / 180));
    const auto pv = s.preview();
    CHECK(pv.handle && pv.handle->text == "10.0°");
}

// ---------------------------------------------------------------- Thicken

// Row 9: a 10 x 10 plane thickened 2: out, in, both.
TEST(thicken_9_plane_sides)
{
    dn::occt::installFaceOps();
    auto p = plane10();
    const double want[3][2] = {{-2, 0}, {-1, 1}, {0, 2}};  // side -1, 0, 1
    for (int side = -1; side <= 1; ++side) {
        dn::MoveFacesResult r = dn::thickenBrep(*p, 2, side, kTol);
        CHECK(r.brep != nullptr);
        if (!r.brep) continue;
        CHECK(goodSolid(*r.brep));
        CHECK(near(vol(*r.brep), 200, 1e-6));
        double lo = 1e300, hi = -1e300;
        for (int i = 0; i < r.brep->m_V.Count(); ++i) lo = std::min(lo, r.brep->m_V[i].point.z), hi = std::max(hi, r.brep->m_V[i].point.z);
        CHECK(std::abs(lo - want[side + 1][0]) < 1e-6 && std::abs(hi - want[side + 1][1]) < 1e-6);
    }
}

// Row 8 (overall card row 5): a curved surface thickened 1: a closed solid, its new face 1 from the surface everywhere.
TEST(thicken_8_curved_surface)
{
    dn::occt::installFaceOps();
    auto s = bumpy();
    dn::MoveFacesResult r = dn::thickenBrep(*s, 1, 1, kTol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    CHECK(goodSolid(*r.brep));
    CHECK(dn::checkGeometry(*r.brep, kTol).valid);
    const ON_Surface* src = s->m_F[0].SurfaceOf();
    // The surface sampled densely (0.05 apart): the nearest sample is within 0.001 of the nearest point at distance 1.
    std::vector<ON_3dPoint> grid;
    for (int i = 0; i <= 200; ++i)
        for (int j = 0; j <= 200; ++j)
            grid.push_back(src->PointAt(src->Domain(0).ParameterAt(i / 200.0), src->Domain(1).ParameterAt(j / 200.0)));
    double far = 0;
    bool foundOffset = false;
    for (int fi = 0; fi < r.brep->m_F.Count(); ++fi) {
        const ON_BrepFace& f = r.brep->m_F[fi];
        double lo = 1e300, hi = 0;
        for (int i = 0; i <= 6; ++i)
            for (int j = 0; j <= 6; ++j) {
                const ON_3dPoint q = f.PointAt(f.Domain(0).ParameterAt(i / 6.0), f.Domain(1).ParameterAt(j / 6.0));
                double d = 1e300;
                for (const ON_3dPoint& g : grid) d = std::min(d, q.DistanceTo(g));
                lo = std::min(lo, d), hi = std::max(hi, d);
            }
        far = std::max(far, hi);
        if (lo > 1 - 0.01 && hi < 1 + 0.01) foundOffset = true;
    }
    CHECK(foundOffset);
    CHECK(far < 1 + 0.01);
    // Light enough to work with (docs: check surface weight): the control points of every face.
    int most = 0;
    for (int fi = 0; fi < r.brep->m_S.Count(); ++fi) {
        ON_NurbsSurface ns;
        if (r.brep->m_S[fi]->GetNurbForm(ns)) most = std::max(most, ns.CVCount(0) * ns.CVCount(1));
    }
    std::printf("thicken_8: %d faces, at most %d control points on a face\n", r.brep->m_F.Count(), most);
    CHECK(most <= 400);
}

// Row 10: an open box (no top) thickened 1 outwards: a closed solid, walls 1 thick.
TEST(thicken_10_open_box)
{
    dn::occt::installFaceOps();
    auto b = openBox();
    CHECK(!b->IsSolid() && b->m_F.Count() == 5);
    dn::MoveFacesResult r = dn::thickenBrep(*b, 1, 1, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(goodSolid(*r.brep));
        CHECK(near(vol(*r.brep), 12 * 12 * 11 - 1000, 1e-4));
    }
}

TEST(thicken_refuses_solid)
{
    dn::occt::installFaceOps();
    dn::MoveFacesResult r = dn::thickenBrep(*box(0, 0, 0, 1, 1, 1), 1, 1, kTol);
    CHECK(!r.brep && r.why.find("Shell") != std::string::npos);
}

// The command: the surface selected first, the arrow at once; Side by Tab; Enter replaces it; one Undo back.
TEST(thicken_command_preselected_side_undo)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*plane10());
    s.doc.setSelection({id});
    s.type({"Thicken", "Thickness", "2"});
    CHECK(s.run.active() && s.run.prompt().dragHandle.has_value());
    auto pv = s.preview();
    CHECK(pv.handle && pv.handle->text == "T 2.00 Out");
    s.type({"Side"});  // Out -> In
    pv = s.preview();
    CHECK(pv.handle && pv.handle->text == "T 2.00 In");
    s.drag(3.04);
    pv = s.preview();
    CHECK(pv.handle && pv.handle->text == "T 3.00 In");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(goodSolid(*b) && near(vol(*b), 300, 1e-6));
    double lo = 1e300;
    for (int i = 0; i < b->m_V.Count(); ++i) lo = std::min(lo, b->m_V[i].point.z);
    CHECK(std::abs(lo + 3) < 1e-6);
    s.type({"Undo"});
    CHECK(!s.brep(id)->IsSolid() && s.brep(id)->m_F.Count() == 1);
    s.type({"Thicken", "Side", "Side", "Thickness", "1", ""});  // back to Out for the next tests
    s.run.input(dn::Input::escape());
}

// ---------------------------------------------------------------- shared

// Row 12: a preview frame (one computation) on a medium part: a box with filleted edges, its top offset.
TEST(face_ops_12_preview_time)
{
    dn::occt::installFaceOps();
    auto part = roundedSlab();
    CHECK(part != nullptr);
    if (!part) return;
    const int top = topFace(*part);
    // The best of five frames after a first that warms OCCT up: the work itself, not how busy the machine is (other
    // builds running at the same time made single frames two or three times slower).
    double best = 1e300;
    for (int k = 0; k < 6; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        dn::MoveFacesResult r = dn::offsetFacesBy(*part, {top}, 1 + 0.1 * k, kTol);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.brep != nullptr);
        if (k > 0) best = std::min(best, ms);
    }
    std::printf("face_ops_12_preview_time: %.1f ms per offset frame\n", best);
    CHECK(best < 50);
}

// Row 13: without OCCT's operations installed the commands do not start, and say why.
TEST(face_ops_13_without_occt)
{
    dn::setFaceOps({}, {}, {});
    CHECK(!dn::faceOpsAvailable());
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m; });
    for (const char* c : {"OffsetFace", "DraftFace", "Thicken"}) {
        said.clear();
        run.typed(c);
        CHECK(!run.active());
        CHECK(said.find("needs Sophicfire built with OCCT") != std::string::npos);
    }
    dn::occt::installFaceOps();
    CHECK(dn::faceOpsAvailable());
}

