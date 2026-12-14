// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Soft transforms, DragStrength, Slide (docs/commands/soft_transform.md) and Lasso, SelBrush, SelBrushPoints, SelBox,
// SelConnected (docs/commands/select_lasso_brush.md): section 5 of both cards.
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Gumball.h"
#include "core/SoftTransform.h"
#include "core/StrokeSelect.h"
#include "core/SubD.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDPicking.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) < tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::setSoftTransform({});
        dn::setDragStrength(1);
        dn::setMirrorEdit({});
    }
    ~Session()
    {
        dn::setSoftTransform({});
        dn::setDragStrength(1);
        dn::setMirrorEdit({});
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    std::vector<ON_3dPoint> pts(dn::ObjectId id) const { return dn::controlPoints(*doc.find(id)->geometry); }
};

// A flat surface with n x n control points one apart, from (0, 0).
ON_Brep gridSurface(int n)
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, n, n);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) s->SetCV(i, j, P(i, j));
    ON_Brep b;
    b.Create(s);
    return b;
}

// The control point of a grid surface at (x, y).
int pointAt(const std::vector<ON_3dPoint>& pts, double x, double y)
{
    for (size_t i = 0; i < pts.size(); ++i)
        if (near(pts[i].x, x) && near(pts[i].y, y)) return int(i);
    return -1;
}

// The Top view, 10 pixels a unit; farther from the viewer is lower.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(p.x * 10, -p.y * 10); };
ON_2dPoint at(double x, double y) { return top(P(x, y)); }

}  // namespace

// ---------------------------------------------------------------- soft transform

// 1: a 10 x 10 flat surface, Soft on, the middle point dragged up with the gumball: the points round it rise less and less.
TEST(soft_transform_1_gumball_bump)
{
    Session s;
    const auto id = s.doc.add(gridSurface(10));
    s.doc.setPointsOn(id, true);
    const auto before = s.pts(id);
    const int mid = pointAt(before, 4, 4);
    CHECK(mid >= 0);
    s.doc.selectPoint(id, mid);
    dn::setSoftTransform({true, 3.0, dn::SoftFalloff::Smooth, false});
    // The preview the gumball draws while dragging shows the bump too.
    const ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 2);
    CHECK(!dn::gumballPreview(s.doc, up, false).shapes.empty());
    CHECK(dn::applyGumball(s.doc, up, false) == 1);
    const auto after = s.pts(id);
    CHECK(near(after[size_t(mid)].z, 2));
    const double z1 = after[size_t(pointAt(before, 5, 4))].z, z2 = after[size_t(pointAt(before, 6, 4))].z;
    const double z3 = after[size_t(pointAt(before, 7, 4))].z, zd = after[size_t(pointAt(before, 5, 5))].z;
    CHECK(z1 > z2 && z2 > 0 && near(z3, 0));                   // falling with the distance, nothing at the radius
    CHECK(near(z1, 2 * dn::softFalloffWeight(1, 3, dn::SoftFalloff::Smooth)));
    CHECK(zd < z1 && zd > z2);                                 // the diagonal neighbour (1.41 away) in between
    CHECK(near(after[size_t(pointAt(before, 9, 9))].z, 0));    // far points stay
    CHECK(near(after[size_t(pointAt(before, 5, 4))].x, 5));    // only up: they do not slide sideways
    // Falloffs: Linear and Sharp share less at the same distance than Smooth; Sharp least.
    CHECK(dn::softFalloffWeight(1.5, 3, dn::SoftFalloff::Smooth) > dn::softFalloffWeight(1.5, 3, dn::SoftFalloff::Linear));
    CHECK(dn::softFalloffWeight(1.5, 3, dn::SoftFalloff::Linear) > dn::softFalloffWeight(1.5, 3, dn::SoftFalloff::Sharp));
    // Soft off: only the picked point moves.
    CHECK(s.doc.undo());
    dn::setSoftTransform({});
    CHECK(dn::applyGumball(s.doc, up, false) == 1);
    CHECK(near(s.pts(id)[size_t(pointAt(before, 5, 4))].z, 0) && near(s.pts(id)[size_t(mid)].z, 2));
}

// 2: the same with Rotate: round an axis away from the points, the neighbours turn less the farther they are.
TEST(soft_transform_2_rotate)
{
    Session s;
    const auto id = s.doc.add(gridSurface(10));
    s.doc.setPointsOn(id, true);
    const auto before = s.pts(id);
    s.doc.selectPoint(id, pointAt(before, 4, 4));
    dn::setSoftTransform({true, 3.0, dn::SoftFalloff::Smooth, false});
    // 30 degrees round the y axis through the origin (a gumball arc's turn).
    ON_Xform turn;
    turn.Rotation(ON_PI / 6, ON_3dVector::YAxis, ON_3dPoint::Origin);
    CHECK(dn::applyGumball(s.doc, turn, false) == 1);
    const auto after = s.pts(id);
    auto angle = [&](double x, double y) {
        const ON_3dPoint p = after[size_t(pointAt(before, x, y))];
        return std::atan2(-p.z, p.x) * 180 / ON_PI;  // how far it turned round y, seen from the side
    };
    CHECK(near(angle(4, 4), 30, 1e-6));
    CHECK(angle(5, 4) < 30 && angle(5, 4) > angle(6, 4) && angle(6, 4) > 0.1);
    CHECK(angle(3, 4) < 30 && angle(3, 4) > angle(2, 4));
    CHECK(near(angle(8, 4), 0, 1e-9));
}

// 3: the reach grows and shrinks (Ctrl+wheel sets the radius): the points following and the preview change with it.
TEST(soft_transform_3_radius_changes_reach)
{
    Session s;
    const auto id = s.doc.add(gridSurface(10));
    s.doc.setPointsOn(id, true);
    const auto before = s.pts(id);
    s.doc.selectPoint(id, pointAt(before, 4, 4));
    dn::setSoftTransform({true, 2.0, dn::SoftFalloff::Smooth, false});
    const auto small = dn::softInfluence(s.doc);
    CHECK(near(small.radius, 2) && small.centres.size() == 1);
    // As the wheel hook does: a tenth more a notch, three notches.
    dn::SoftTransformState st = dn::softTransform();
    st.radius = dn::softRadius(s.doc, st) * std::pow(1.1, 3);
    dn::setSoftTransform(st);
    const auto big = dn::softInfluence(s.doc);
    CHECK(near(big.radius, 2 * 1.331) && big.weighted.size() > small.weighted.size());
    const ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 1);
    auto g = dn::transformedTarget(s.doc, id, up);
    CHECK(g && dn::controlPoints(*g)[size_t(pointAt(before, 6, 4))].z > 0);  // 2 away: inside the new reach only
    st.radius = 2;
    dn::setSoftTransform(st);
    g = dn::transformedTarget(s.doc, id, up);
    CHECK(g && near(dn::controlPoints(*g)[size_t(pointAt(before, 6, 4))].z, 0));
    // Radius 0: estimated from the object's size (a quarter of its box's diagonal).
    st.radius = 0;
    dn::setSoftTransform(st);
    CHECK(near(dn::softRadius(s.doc, st), 0.25 * std::sqrt(81.0 + 81.0)));
    // Distance=Surface measures along the net's lines: the diagonal neighbour is 2 away, not 1.41.
    const auto w = dn::softWeights(*s.doc.find(id)->geometry, {pointAt(before, 4, 4)}, 3, dn::SoftFalloff::Linear, true);
    CHECK(near(w[size_t(pointAt(before, 5, 5))], 1 - 2.0 / 3));
}

// 4: DragStrength 10%: a drag of 10 moves 1 (gumball arrow; a rotation turns a tenth; a scale goes a tenth of the way).
TEST(soft_transform_4_drag_strength)
{
    Session s;
    s.type({"DragStrength", "10"});
    CHECK(near(dn::dragStrength(), 0.1));
    CHECK(s.said.find("Drag strength 10%") != std::string::npos);
    dn::GumballShape g;
    g.frame = ON_Plane::World_xy;
    dn::GumballDrag d;
    d.ok = true;
    d.move = ON_3dVector(10, 0, 0);
    d.xf = ON_Xform::TranslationTransformation(d.move);
    d.value = 10;
    const dn::GumballDrag m = dn::strengthenedDrag(g, dn::GumballPart::MoveX, d, dn::dragStrength());
    CHECK(near(m.value, 1) && near((m.xf * P(0, 0)).x, 1));
    // A control point dragged 10 (as the window drags them): it goes 1.
    const auto id = s.doc.add(gridSurface(4));
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 5);
    const ON_3dPoint p0 = s.pts(id)[5];
    auto moved = dn::pointsTransformed(s.doc, *s.doc.find(id)->geometry, {5}, ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 10) * dn::dragStrength()));
    CHECK(moved && near(dn::controlPoints(*moved)[5].z - p0.z, 1));
    d.value = 90;
    const dn::GumballDrag r = dn::strengthenedDrag(g, dn::GumballPart::RotateZ, d, 0.1);
    CHECK(near(r.value, 9));
    d.value = 3;
    const dn::GumballDrag sc = dn::strengthenedDrag(g, dn::GumballPart::ScaleX, d, 0.1);
    CHECK(near(sc.value, 1.2) && near((sc.xf * P(1, 0)).x, 1.2));
    s.type({"DragStrength", "150"});
    CHECK(near(dn::dragStrength(), 0.1));  // refused: out of range
    s.run.input(dn::Input::escape());
}

// 5: Slide a surface's middle point: it stays on the control net (the shape does not bulge out), sliding along it.
TEST(soft_transform_5_slide)
{
    Session s;
    // A surface bent up into a ridge along x = 3: rows of points at z = 0, 1, 2, 3, 2, 1, 0.
    auto* ns = new ON_NurbsSurface(3, false, 4, 4, 7, 4);
    ns->MakeClampedUniformKnotVector(0, 1.0);
    ns->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 7; ++i)
        for (int j = 0; j < 4; ++j) ns->SetCV(i, j, P(i, j, 3 - std::abs(i - 3)));
    ON_Brep b;
    b.Create(ns);
    const auto id = s.doc.add(b);
    s.doc.setPointsOn(id, true);
    const auto before = s.pts(id);
    const int p = pointAt(before, 2, 1);
    s.doc.selectPoint(id, p);
    // Pulled straight up by 5: it may not leave the net, so it slides toward the ridge instead.
    s.type({"Slide", "2,1,2", "2,1,7"});
    const auto after = s.pts(id);
    const ON_3dPoint q = after[size_t(p)];
    CHECK(q.DistanceTo(dn::nearestOnControlNet(b, q)) < 1e-9);  // on the net as it was
    CHECK(q.z <= 3 + 1e-9 && q.x > 2 && q.x <= 3 + 1e-9);      // up the slope, no higher than the ridge
    CHECK(near(q.y, 1));
    CHECK(s.said.find("Slid 1 control point") != std::string::npos);
    // Sliding sideways along the slope: it follows the slope down.
    CHECK(s.doc.undo());
    s.doc.selectPoint(id, p);
    s.type({"Slide", "2,1,2", "1,1,2"});
    const ON_3dPoint r = s.pts(id)[size_t(p)];
    CHECK(near(r.x, 1.5, 1e-9) && near(r.z, 1.5, 1e-9));  // (1, 1, 2) put back onto the slope z = x
    // A flat surface: a point pulled up stays flat (no bulge), one pulled across moves across.
    Session f;
    const auto flat = f.doc.add(gridSurface(5));
    f.doc.setPointsOn(flat, true);
    const auto fb = f.pts(flat);
    f.doc.selectPoint(flat, pointAt(fb, 2, 2));
    f.type({"Slide", "2,2,0", "2.4,2,3"});
    const ON_3dPoint fp = f.pts(flat)[size_t(pointAt(fb, 2, 2))];
    CHECK(near(fp.z, 0) && near(fp.x, 2.4) && near(fp.y, 2));
}

// 6: SubD symmetry on, a soft drag: the other side changes the same way.
TEST(soft_transform_6_subd_symmetry)
{
    Session s;
    dn::SubDFaceCounts c;
    c.x = c.y = c.z = 4;
    dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = c;
    s.type({"SubDBox", "-4,-4,0", "4,4,0", "8"});
    dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = dn::SubDFaceCounts{};
    const auto id = s.doc.objects().back().id;
    s.doc.clearSelection();
    const ON_SubD* sd = ON_SubD::Cast(s.doc.find(id)->geometry.get());
    const auto before = dn::subdControlPoints(*sd);
    s.type({"Symmetry", "X"});
    s.run.input(dn::Input::enter());
    CHECK(dn::mirrorEdit().on());
    // The top's point at (-2, 0, 8) picked; its partner is (2, 0, 8).
    const auto x = dn::subdIndex(*sd);
    int pick = -1;
    for (size_t i = 0; i < before.size(); ++i)
        if (before[i].DistanceTo(P(-2, 0, 8)) < 1e-9) pick = int(i);
    CHECK(pick >= 0);
    s.doc.selectSubDPart({id, dn::SubDPartVertex, x.vertexIds[size_t(pick)]});
    dn::setSoftTransform({true, 2.5, dn::SoftFalloff::Smooth, false});
    s.type({"Move", "0,0,0", "0,0,1"});
    const auto after = dn::subdControlPoints(*ON_SubD::Cast(s.doc.find(id)->geometry.get()));
    auto zAt = [&](double px, double py, double pz) {
        for (size_t i = 0; i < before.size(); ++i)
            if (before[i].DistanceTo(P(px, py, pz)) < 1e-9) return after[i].z - pz;
        return -1.0;
    };
    CHECK(near(zAt(-2, 0, 8), 1) && near(zAt(2, 0, 8), 1));              // the picked point and its partner
    CHECK(zAt(-4, 0, 8) > 0.05 && near(zAt(-4, 0, 8), zAt(4, 0, 8)));    // the neighbours, the same on both sides
    CHECK(zAt(-2, 2, 8) > 0.05 && near(zAt(-2, 2, 8), zAt(2, 2, 8)));
    CHECK(zAt(0, 0, 8) > 0.05);                                          // on the mirror: it rises and stays on it
    for (size_t i = 0; i < before.size(); ++i)
        if (near(before[i].x, 0)) CHECK(near(after[i].x, 0));
    CHECK(near(zAt(-2, 4, 4), 0) || zAt(-2, 4, 4) >= 0);
}

// 7: one soft drag is one undo step; SoftTransform runs Move softly whatever the switch, and says so.
TEST(soft_transform_7_undo_and_command)
{
    Session s;
    const auto id = s.doc.add(gridSurface(10));
    s.doc.setPointsOn(id, true);
    const auto before = s.pts(id);
    s.doc.selectPoint(id, pointAt(before, 4, 4));
    dn::setSoftTransform({true, 3.0, dn::SoftFalloff::Smooth, false});
    CHECK(dn::applyGumball(s.doc, ON_Xform::TranslationTransformation(0, 0, 2), false) == 1);
    CHECK(s.pts(id) != before);
    CHECK(s.doc.undo() && s.pts(id) == before);
    // The switch off; SoftTransform with Radius=2 Falloff=Linear runs Move softly.
    dn::setSoftTransform({});
    s.doc.selectPoint(id, pointAt(before, 4, 4));
    s.type({"SoftTransform", "Radius=2", "Falloff=Linear", "Mode=Move"});
    CHECK(s.run.promptLine().find("Mode=Move") != std::string::npos && s.run.promptLine().find("Falloff=Linear") != std::string::npos);
    s.run.input(dn::Input::enter());
    s.type({"4,4,0", "4,4,1"});
    CHECK(!s.run.active());
    const auto after = s.pts(id);
    CHECK(near(after[size_t(pointAt(before, 4, 4))].z, 1) && near(after[size_t(pointAt(before, 5, 4))].z, 0.5));
    CHECK(s.said.find("Soft move (radius 2") != std::string::npos);
    CHECK(!dn::softTransform().on && near(dn::softTransform().radius, 2));  // kept for the switch; still off
    CHECK(s.doc.undo() && s.pts(id) == before);
    // Mode=Gumball (the default, the user 2026-11-15): the Soft switch on with the settings, the points left picked for
    // the gumball; a gumball drag then moves them softly.
    s.doc.selectPoint(id, pointAt(before, 4, 4));
    s.type({"SoftTransform", "Radius=2", "Mode=Gumball", ""});
    CHECK(!s.run.active() && dn::softTransform().on && near(dn::softTransform().radius, 2));
    CHECK(s.doc.hasSelectedPoints());
    CHECK(dn::applyGumball(s.doc, ON_Xform::TranslationTransformation(0, 0, 1), false) == 1);
    const auto dragged = s.pts(id);
    CHECK(near(dragged[size_t(pointAt(before, 4, 4))].z, 1) && dragged[size_t(pointAt(before, 5, 4))].z > 0.1);
    CHECK(s.doc.undo() && s.pts(id) == before);
    dn::setSoftTransform({});
    // ToggleSoftTransform: on, off.
    s.type({"ToggleSoftTransform"});
    CHECK(dn::softTransform().on);
    s.type({"ToggleSoftTransform"});
    CHECK(!dn::softTransform().on);
}

// ---------------------------------------------------------------- lasso, brush, box, connected

// 1: 20 points scattered, a C-shaped lasso: only the points inside the C.
TEST(select_lasso_1_c_shape)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    std::vector<ON_3dPoint> where;
    for (int i = 0; i < 20; ++i) {
        const ON_3dPoint p((i * 37) % 11, (i * 53) % 13 * 0.8, 0);
        where.push_back(p);
        ids.push_back(s.doc.add(ON_Point(p)));
    }
    // A C opening to the right: the box 0..10 x 0..10 less the notch x > 3, 3 < y < 7.
    const std::vector<ON_2dPoint> c = {at(-0.5, -0.5), at(10.5, -0.5), at(10.5, 3), at(3, 3), at(3, 7), at(10.5, 7), at(10.5, 10.5), at(-0.5, 10.5)};
    dn::StrokeRequest r;
    r.path = c;
    const dn::StrokePick pick = dn::strokePick(s.doc, top, r);
    size_t expect = 0;
    for (size_t i = 0; i < where.size(); ++i) {
        const bool inNotch = where[i].x > 3 && where[i].y > 3 && where[i].y < 7;
        const bool taken = std::find(pick.objects.begin(), pick.objects.end(), ids[i]) != pick.objects.end();
        CHECK(taken == !inNotch);
        expect += !inNotch;
    }
    CHECK(pick.objects.size() == expect && expect < 20 && expect > 5);
    // A line half inside is not taken (a lasso takes what is wholly inside).
    const auto line = s.doc.add(ON_LineCurve(P(1, 5), P(8, 5)));
    const auto again = dn::strokePick(s.doc, top, r);
    CHECK(std::find(again.objects.begin(), again.objects.end(), line) == again.objects.end());
}

// 2: a surface's control points on, SelBrushPoints swept along a row: the points under the brush, no others.
TEST(select_lasso_2_brush_points)
{
    Session s;
    const auto id = s.doc.add(gridSurface(6));
    s.doc.setPointsOn(id, true);
    dn::StrokeRequest r;
    r.shape = dn::StrokeShape::Brush;
    r.points = true;
    r.radius = 4;  // pixels: under half the 10-pixel spacing
    r.path = {at(-0.2, 2), at(2.5, 2.05), at(5.2, 2)};
    const auto pick = dn::strokePick(s.doc, top, r);
    const auto pts = dn::controlPoints(*s.doc.find(id)->geometry);
    CHECK(pick.points.size() == 6 && pick.objects.empty());
    for (const auto& p : pick.points) CHECK(p.id == id && near(pts[size_t(p.index)].y, 2));
    // The command: its prompt asks for a brush stroke of its size; the window reports what it picked.
    s.type({"SelBrushPoints", "BrushSize=12"});
    CHECK(s.run.prompt().stroke == 2 && s.run.prompt().strokePoints && near(s.run.prompt().brushSize, 12));
    dn::Input in;
    in.kind = dn::Input::Kind::Stroke;
    in.part = 6;
    s.run.input(in);
    CHECK(!s.run.active() && s.said.find("6 points picked.") != std::string::npos);
    // The brush on objects: whatever it passes over (crossing).
    dn::StrokeRequest o;
    o.shape = dn::StrokeShape::Brush;
    o.radius = 5;
    const auto a = s.doc.add(ON_LineCurve(P(20, 0), P(20, 10)));
    const auto b = s.doc.add(ON_LineCurve(P(30, 0), P(30, 10)));
    o.path = {at(18, 5), at(22, 5)};
    const auto hit = dn::strokePick(s.doc, top, o);
    CHECK(hit.objects.size() == 1 && hit.objects[0] == a);
    (void)b;
}

// 3: SubD faces picked with a lasso: the faces inside the loop.
TEST(select_lasso_3_subd_faces)
{
    Session s;
    dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = dn::SubDFaceCounts{};
    s.type({"SubDBox", "0,0,0", "4,4,0", "4"});
    const auto id = s.doc.objects().back().id;
    s.doc.clearSelection();
    dn::StrokeRequest r;
    r.path = {at(-1, -1), at(2.1, -1), at(2.1, 5), at(-1, 5)};
    r.subdKinds = dn::SubDPickFaces;
    const auto pick = dn::strokePick(s.doc, top, r);
    CHECK(!pick.parts.empty() && pick.objects.empty());
    const ON_SubD* sd = ON_SubD::Cast(s.doc.find(id)->geometry.get());
    bool leftTop = false, rightTop = false;
    for (const auto& p : pick.parts) {
        CHECK(p.kind == dn::SubDPartFace);
        const ON_SubDFace* f = sd->FaceFromId(p.comp);
        const ON_3dPoint c = f ? f->ControlNetCenterPoint() : ON_3dPoint::UnsetPoint;
        if (c.z > 3.9) (c.x < 2 ? leftTop : rightTop) = true;
    }
    CHECK(leftTop && !rightTop);
    // The command Lasso asks for a loop and reports.
    s.type({"Lasso"});
    CHECK(s.run.prompt().stroke == 1);
    dn::Input in;
    in.kind = dn::Input::Kind::Stroke;
    in.part = int(pick.parts.size());
    s.run.input(in);
    CHECK(!s.run.active() && s.said.find("items picked.") != std::string::npos);
}

// 4: SelBox round half the scene: what is wholly inside; Crossing=Yes also what it reaches.
TEST(select_lasso_4_sel_box)
{
    Session s;
    const auto in1 = s.doc.add(ON_Point(P(1, 1, 1)));
    const auto in2 = s.doc.add(ON_LineCurve(P(0.5, 0.5, 0.5), P(2, 2, 2)));
    const auto half = s.doc.add(ON_LineCurve(P(2, 2, 2), P(6, 2, 2)));
    const auto out = s.doc.add(ON_Point(P(8, 8, 1)));
    const auto above = s.doc.add(ON_Point(P(1, 1, 5)));
    s.type({"SelBox", "0,0,0", "4,4,0", "3"});
    CHECK(!s.run.active());
    CHECK(s.doc.isSelected(in1) && s.doc.isSelected(in2) && !s.doc.isSelected(half) && !s.doc.isSelected(out) &&
          !s.doc.isSelected(above));
    s.doc.clearSelection();
    s.type({"SelBox", "Crossing", "0,0,0", "4,4,0", "3"});
    CHECK(s.doc.isSelected(in1) && s.doc.isSelected(in2) && s.doc.isSelected(half) && !s.doc.isSelected(out) &&
          !s.doc.isSelected(above));
    // A segment passing through the box with both ends outside reaches into it.
    const dn::Box3 box = dn::boxFromCorners(ON_Plane::World_xy, P(0, 0), P(4, 4), 3);
    CHECK(box.touches(P(-2, 2, 1), P(6, 2, 1)) && !box.touches(P(-2, 2, 4), P(6, 2, 4)));
}

// 5: five lines joined end to end and one apart: SelConnected from one of them takes the five.
TEST(select_lasso_5_sel_connected)
{
    Session s;
    std::vector<dn::ObjectId> chain;
    const ON_3dPoint corners[] = {P(0, 0), P(4, 0), P(4, 3), P(1, 5), P(-2, 3), P(-2, -1)};
    for (int i = 0; i < 5; ++i)
        chain.push_back(i == 2 ? s.doc.add(ON_LineCurve(corners[i + 1], corners[i]))  // one runs the other way
                               : s.doc.add(ON_LineCurve(corners[i], corners[i + 1])));
    const auto apart = s.doc.add(ON_LineCurve(P(10, 10), P(12, 10)));
    s.type({"SelConnected"});
    CHECK(s.run.prompt().pickCurve);
    s.run.input(dn::Input::pickedCurve(chain[2], P(4, 1)));
    CHECK(!s.run.active());
    for (auto id : chain) CHECK(s.doc.isSelected(id));
    CHECK(!s.doc.isSelected(apart));
    CHECK(s.said.find("5 connected objects") != std::string::npos);
    // Surfaces sharing an edge, and a curve ending on one's edge (Both); Type=Curves leaves the surfaces out.
    Session t;
    const auto a = t.doc.add(gridSurface(4));  // 0..3 x 0..3
    ON_Brep b2 = gridSurface(4);
    b2.Translate(ON_3dVector(3, 0, 0));        // 3..6: shares the edge x = 3
    const auto b = t.doc.add(b2);
    ON_Brep b3 = gridSurface(4);
    b3.Translate(ON_3dVector(20, 0, 0));
    const auto c = t.doc.add(b3);
    const auto crv = t.doc.add(ON_LineCurve(P(6, 1), P(8, 1)));  // starts on b's far edge
    auto found = dn::connectedObjects(t.doc, a, dn::ConnectKind::Both, 0.001);
    CHECK(found.size() == 3 && found[0] == a);
    CHECK(std::find(found.begin(), found.end(), b) != found.end() && std::find(found.begin(), found.end(), crv) != found.end());
    CHECK(std::find(found.begin(), found.end(), c) == found.end());
    CHECK(dn::connectedObjects(t.doc, a, dn::ConnectKind::Surfaces, 0.001).size() == 2);
    CHECK(dn::connectedObjects(t.doc, crv, dn::ConnectKind::Curves, 0.001).size() == 1);
}

// 6: Option+drag on empty space lassos (the window's): a stroke's loop picks as Lasso does; a lasso in a Shaded view passes
// over points hidden behind a face.
TEST(select_lasso_6_hidden_in_shaded)
{
    Session s;
    const auto front = s.doc.add(ON_Point(P(1, 1, 5)));
    const auto behind = s.doc.add(ON_Point(P(1, 1, -5)));
    s.doc.add(gridSurface(4));  // a face at z = 0 from 0..3
    dn::StrokeRequest r;
    r.path = {at(0.5, 0.5), at(1.5, 0.5), at(1.5, 1.5), at(0.5, 1.5)};
    const auto wire = dn::strokePick(s.doc, top, r);
    CHECK(wire.objects.size() == 2);  // a wireframe view: both
    r.distance = [](const ON_3dPoint& p) { return 100 - p.z; };
    const auto shaded = dn::strokePick(s.doc, top, r);
    CHECK(shaded.objects.size() == 1 && shaded.objects[0] == front);
    (void)behind;
    CHECK(dn::insideLasso(r.path, at(1, 1)) && !dn::insideLasso(r.path, at(2, 1)));
    CHECK(dn::nearStroke({at(0, 0), at(5, 0)}, 3, at(2.5, 0.2)) && !dn::nearStroke({at(0, 0), at(5, 0)}, 3, at(2.5, 1)));
}
