// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Gumball (docs/commands/gumball.md, section 6): layout, picking and drag math with a simple projection.
#include <algorithm>
#include <cmath>

#include "core/ControlPoints.h"
#include "core/Gumball.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
// Top view at 10 px per unit, origin at (100,100), screen y down. View rays go straight down.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_Line rayAt(double x, double y) { return ON_Line(P(x, y, 50), P(x, y, -50)); }
// A view from the front-ish side, so z shows (x to the right, z up, y foreshortened).
const dn::Projector tilted = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x + 4 * p.y, 100 - 10 * p.z - 4 * p.y); };

dn::GumballShape topShape(const ON_3dPoint& c) { return dn::gumballShape(ON_Plane(c, ON_3dVector(0, 0, 1)), 7, 70, top); }

bool same(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-9; }
}  // namespace

TEST(gumball_1_layout_in_top)
{
    const auto g = topShape(P(0, 0));
    CHECK(g.axisShown[0] && g.axisShown[1] && !g.axisShown[2]);    // z points at the viewer
    CHECK(!g.planeShown[0] && !g.planeShown[1] && g.planeShown[2]);  // only the xy arc and patch
    const auto t = dn::gumballShape(ON_Plane(P(0, 0), ON_3dVector(0, 0, 1)), 7, 70, tilted);
    CHECK(t.axisShown[0] && t.axisShown[1] && t.axisShown[2]);
}

TEST(gumball_1_center_of_selection)
{
    dn::Document doc;
    const auto c = doc.add(ON_ArcCurve(ON_Circle(P(3, 4), 2)));
    CHECK(!dn::gumballCenter(doc).IsValid());  // nothing selected
    doc.setSelection({c});
    CHECK(same(dn::gumballCenter(doc), P(3, 4)));
}

TEST(gumball_picking)
{
    const auto g = topShape(P(0, 0));  // arrows 70 px long: x to (170,100), y to (100,30)
    CHECK(dn::gumballPick(g, top, ON_2dPoint(102, 101)) == dn::GumballPart::Center);
    CHECK(dn::gumballPick(g, top, ON_2dPoint(160, 102)) == dn::GumballPart::MoveX);
    CHECK(dn::gumballPick(g, top, ON_2dPoint(101, 40)) == dn::GumballPart::MoveY);
    CHECK(dn::gumballPick(g, top, ON_2dPoint(37, 101)) == dn::GumballPart::ScaleX);   // 0.9 of 70 px on the far side
    CHECK(dn::gumballPick(g, top, ON_2dPoint(100, 163)) == dn::GumballPart::ScaleY);
    CHECK(dn::gumballPick(g, top, ON_2dPoint(126, 74)) == dn::GumballPart::PlaneXY);
    // The xy arc at 0.8 of the arrow: 56 px from the centre, at 45 degrees.
    CHECK(dn::gumballPick(g, top, ON_2dPoint(100 + 56 * std::cos(ON_PI / 4), 100 - 56 * std::sin(ON_PI / 4))) ==
          dn::GumballPart::RotateZ);
    CHECK(dn::gumballPick(g, top, ON_2dPoint(40, 40)) == dn::GumballPart::None);
}

TEST(gumball_3_move_along_x)
{
    const auto g = topShape(P(0, 0));
    const auto d = dn::gumballDrag(g, dn::GumballPart::MoveX, rayAt(5, 0), rayAt(15, 3), ON_xy_plane);
    CHECK(d.ok && std::abs(d.value - 10) < 1e-9);
    ON_3dPoint p = P(1, 2, 3);
    p.Transform(d.xf);
    CHECK(same(p, P(11, 2, 3)));
}

TEST(gumball_3_move_along_z_in_a_side_view)
{
    // A front view (looking along +y): rays are horizontal; dragging up moves along z.
    const auto g = dn::gumballShape(ON_Plane(P(0, 0), ON_3dVector(0, 0, 1)), 7, 70, tilted);
    const auto d = dn::gumballDrag(g, dn::GumballPart::MoveZ, ON_Line(P(0, -50, 2), P(0, 50, 2)),
                                   ON_Line(P(1, -50, 6), P(1, 50, 6)), ON_xy_plane);
    CHECK(d.ok && std::abs(d.value - 4) < 1e-9);
}

TEST(gumball_4_rotate_round_z)
{
    const auto g = topShape(P(1, 1));
    const auto d = dn::gumballDrag(g, dn::GumballPart::RotateZ, rayAt(5, 1), rayAt(1, 5), ON_xy_plane);
    CHECK(d.ok && std::abs(d.value - 90) < 1e-9);
    ON_3dPoint p = P(3, 1);
    p.Transform(d.xf);
    CHECK(same(p, P(1, 3)));  // right-hand rule round +z, about the centre
}

TEST(gumball_5_scale_along_x)
{
    dn::Document doc;
    const auto c = doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 2)));
    doc.setSelection({c});
    const auto g = topShape(dn::gumballCenter(doc));
    const auto d = dn::gumballDrag(g, dn::GumballPart::ScaleX, rayAt(3, 0), rayAt(6, 1), ON_xy_plane);
    CHECK(d.ok && std::abs(d.value - 2) < 1e-9);
    CHECK(dn::applyGumball(doc, d.xf, false) == 1);
    const auto* crv = ON_Curve::Cast(doc.find(c)->geometry.get());
    ON_BoundingBox box = crv ? crv->BoundingBox() : ON_BoundingBox();
    CHECK(std::abs(box.m_max.x - 4) < 1e-6 && std::abs(box.m_max.y - 2) < 1e-6);  // stretched in x only
    CHECK(doc.undo() && std::abs(ON_Curve::Cast(doc.find(c)->geometry.get())->BoundingBox().m_max.x - 2) < 1e-9);
}

TEST(gumball_6_plane_move)
{
    const auto g = dn::gumballShape(ON_Plane(P(0, 0), ON_3dVector(0, 0, 1)), 7, 70, tilted);
    // Rays from a tilted direction: the xy patch keeps z.
    const ON_3dVector dir(0.3, 0.5, -1);
    const auto d = dn::gumballDrag(g, dn::GumballPart::PlaneXY, ON_Line(P(2, 2, 0) - 50 * dir, P(2, 2, 0) + 50 * dir),
                                   ON_Line(P(5, 7, 0) - 50 * dir, P(5, 7, 0) + 50 * dir), ON_xy_plane);
    CHECK(d.ok && std::abs(d.move.z) < 1e-9 && std::abs(d.move.x - 3) < 1e-9 && std::abs(d.move.y - 5) < 1e-9);
}

TEST(gumball_7_8_typed_values)
{
    const ON_Plane frame(P(1, 1), ON_3dVector(0, 0, 1));
    ON_3dPoint p = P(1, 1);
    p.Transform(*dn::gumballTyped(frame, dn::GumballPart::MoveY, 5));
    CHECK(same(p, P(1, 6)));
    ON_3dPoint q = P(2, 1);
    q.Transform(*dn::gumballTyped(frame, dn::GumballPart::RotateZ, -30));
    CHECK(same(q, P(1 + std::cos(-ON_PI / 6), 1 + std::sin(-ON_PI / 6))));
    CHECK(!dn::gumballTyped(frame, dn::GumballPart::ScaleX, 0));
}

TEST(gumball_9_copy)
{
    dn::Document doc;
    const auto c = doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    doc.setSelection({c});
    CHECK(dn::applyGumball(doc, ON_Xform::TranslationTransformation(0, 5, 0), true) == 1);
    CHECK(doc.objects().size() == 2 && doc.find(c) && same(ON_Curve::Cast(doc.find(c)->geometry.get())->PointAtStart(), P(0, 0)));
    CHECK(doc.selected().size() == 1 && doc.selected()[0] != c);  // the copy is selected
    CHECK(doc.undo() && doc.objects().size() == 1);
}

TEST(gumball_10_snap_projects_onto_axis)
{
    const auto g = topShape(P(0, 0));
    const auto d = dn::gumballDrag(g, dn::GumballPart::MoveX, rayAt(5, 0), rayAt(9, 2), ON_xy_plane, P(12, 4, 0));
    CHECK(d.ok && std::abs(d.value - 12) < 1e-9);  // the centre (0) goes to the snap's x (12), wherever the drag began
    // The centre ball, grabbed a little off the centre, snapped onto a point: the centre lands exactly on it
    // (user report).
    const auto c = dn::gumballDrag(g, dn::GumballPart::Center, rayAt(0.4, -0.3), rayAt(9, 2), ON_xy_plane, P(12, 4, 0));
    CHECK(c.ok && (c.move - ON_3dVector(12, 4, 0)).Length() < 1e-9);
    // Without a snap the drag stays relative to where it began.
    const auto r = dn::gumballDrag(g, dn::GumballPart::Center, rayAt(0.4, -0.3), rayAt(9, 2), ON_xy_plane);
    CHECK(r.ok && (r.move - ON_3dVector(8.6, 2.3, 0)).Length() < 1e-9);
}

TEST(gumball_12_control_points)
{
    dn::Document doc;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(5, 0), P(10, 0)}) pl.Append(p);
    const auto c = doc.add(ON_PolylineCurve(pl));
    doc.setPointsOn(c, true);
    doc.selectPoint(c, 1);
    CHECK(same(dn::gumballCenter(doc), P(5, 0)));
    dn::applyGumball(doc, ON_Xform::TranslationTransformation(0, 3, 0), false);
    const auto pts = dn::controlPoints(*doc.find(c)->geometry);
    CHECK(pts.size() == 3 && same(pts[0], P(0, 0)) && same(pts[1], P(5, 3)) && same(pts[2], P(10, 0)));
}

TEST(gumball_undo_keeps_selection)
{
    // After undoing a gumball move the object is still selected, so the gumball stays on it.
    dn::Document doc;
    const auto c = doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    doc.setSelection({c});
    dn::applyGumball(doc, ON_Xform::TranslationTransformation(5, 0, 0), false);
    CHECK(doc.undo() && doc.isSelected(c));
    CHECK(doc.redo() && doc.isSelected(c));
}

#include "core/Meshing.h"
#include "core/SurfaceTools.h"

namespace {
// Signed volume from the display mesh (divergence theorem): positive when normals point out.
double meshVolume(const ON_Brep& b)
{
    const dn::DisplayMesh m = dn::meshBrep(b);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        const ON_3dVector a(m.vertices[size_t(i)]), c(m.vertices[size_t(j)]), d(m.vertices[size_t(k)]);
        v += a * ON_CrossProduct(c, d) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}
}  // namespace

TEST(gumball_extrude_dot_picking)
{
    auto g = topShape(P(0, 0));
    CHECK(dn::gumballPick(g, top, ON_2dPoint(138.5, 100)) == dn::GumballPart::ExtrudeX);  // 0.55 of 70 px
    g.extrudable = false;  // control points only: no dots, the arrow is there
    CHECK(dn::gumballPick(g, top, ON_2dPoint(138.5, 100)) == dn::GumballPart::MoveX);
}

TEST(gumball_extrude_curves_and_surfaces)
{
    // A line: one face; the line stays; the new surface is selected; one undo removes it.
    dn::Document doc;
    const auto l = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    doc.setSelection({l});
    CHECK(dn::canGumballExtrude(doc));
    CHECK(dn::applyGumballExtrude(doc, ON_3dVector(0, 0, 5)) == 1);
    CHECK(doc.objects().size() == 2 && doc.find(l) && doc.selected().size() == 1 && doc.selected()[0] != l);
    const auto* b = ON_Brep::Cast(doc.find(doc.selected()[0])->geometry.get());
    CHECK(b && b->IsValid() && b->m_F.Count() == 1 && std::abs(b->BoundingBox().m_max.z - 5) < 1e-9);
    CHECK(doc.undo() && doc.objects().size() == 1);

    // A closed circle: an open tube (as ExtrudeCrv makes it), not a solid.
    dn::Document d2;
    d2.setSelection({d2.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)))});
    dn::applyGumballExtrude(d2, ON_3dVector(0, 0, -4));  // the other way along z
    const auto* tube = ON_Brep::Cast(d2.find(d2.selected()[0])->geometry.get());
    CHECK(tube && tube->IsValid() && !tube->IsSolid() && std::abs(tube->BoundingBox().m_min.z + 4) < 1e-9);

    // A flat surface: a closed solid, normals out (positive volume 20 x 10 x 3).
    dn::Document d3;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(20, 0), P(20, 10), P(0, 10), P(0, 0)}) pl.Append(p);
    const ON_PolylineCurve edge(pl);
    auto flat = dn::planarSurfaces({&edge}, ON_3dVector(0, 0, 1), 0.001);
    d3.setSelection({d3.add(*flat.breps[0])});
    CHECK(dn::applyGumballExtrude(d3, ON_3dVector(0, 0, 3)) == 1);
    const auto* solid = ON_Brep::Cast(d3.find(d3.selected()[0])->geometry.get());
    CHECK(solid && solid->IsValid() && solid->IsSolid() && std::abs(meshVolume(*solid) - 600) < 1e-6);
    // Extruded downwards the normals still point out.
    dn::Document d4;
    d4.setSelection({d4.add(*flat.breps[0])});
    dn::applyGumballExtrude(d4, ON_3dVector(0, 0, -3));
    const auto* down = ON_Brep::Cast(d4.find(d4.selected()[0])->geometry.get());
    CHECK(down && down->IsSolid() && std::abs(meshVolume(*down) - 600) < 1e-6);
    // A solid cannot be extruded.
    d3.setSelection({d3.selected()[0]});
    CHECK(!dn::canGumballExtrude(d3));
}

#include <filesystem>

#include "core/File3dm.h"

TEST(gumball_11_object_frame_follows_rotation)
{
    dn::Document doc;
    const auto c = doc.add(ON_LineCurve(P(0, 0), P(4, 0)));
    doc.setSelection({c});
    const ON_Plane cp(P(0, 0), ON_3dVector(0, 0, 1));
    // New objects face the world axes.
    CHECK(dn::gumballAxes(doc, dn::GumballAlign::Object, cp).xaxis == ON_3dVector::XAxis);
    // Turn it 30 degrees round z with the gumball: the object's frame turns too.
    dn::applyGumball(doc, *dn::gumballTyped(ON_Plane(P(2, 0), ON_3dVector(0, 0, 1)), dn::GumballPart::RotateZ, 30), false);
    const ON_Plane f = dn::gumballAxes(doc, dn::GumballAlign::Object, cp);
    CHECK(std::abs(f.xaxis.x - std::cos(ON_PI / 6)) < 1e-12 && std::abs(f.xaxis.y - std::sin(ON_PI / 6)) < 1e-12);
    CHECK(std::abs(f.zaxis.z - 1) < 1e-12);
    // CPlane and World ignore it.
    CHECK(dn::gumballAxes(doc, dn::GumballAlign::World, cp).xaxis == ON_3dVector::XAxis);
    // Dragging the x arrow now moves along the object's own x.
    const dn::GumballShape g = dn::gumballShape(ON_Plane(P(2, 0), f.xaxis, f.yaxis), 7, 70, top);
    const auto move = dn::gumballTyped(g.frame, dn::GumballPart::MoveX, 2);
    ON_3dPoint q = P(0, 0);
    q.Transform(*move);
    CHECK(same(q, P(2 * std::cos(ON_PI / 6), 2 * std::sin(ON_PI / 6))));
    // A move keeps the direction; undo puts the old frame back.
    dn::applyGumball(doc, ON_Xform::TranslationTransformation(5, 5, 0), false);
    CHECK(std::abs(dn::gumballAxes(doc, dn::GumballAlign::Object, cp).xaxis * f.xaxis - 1) < 1e-12);
    CHECK(doc.undo() && doc.undo());
    CHECK(dn::gumballAxes(doc, dn::GumballAlign::Object, cp).xaxis == ON_3dVector::XAxis);
}

TEST(gumball_11_frames_of_copies_points_and_files)
{
    dn::Document doc;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(5, 0), P(10, 0)}) pl.Append(p);
    const auto c = doc.add(ON_PolylineCurve(pl));
    doc.setSelection({c});
    ON_Xform turn;
    turn.Rotation(ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    dn::applyGumball(doc, turn, false);
    const ON_3dVector x = doc.find(c)->frame.xaxis;
    CHECK(std::abs(x.y - 1) < 1e-12);
    // A copy carries the frame (turned by the copy's own transform: a move here).
    dn::applyGumball(doc, ON_Xform::TranslationTransformation(0, 20, 0), true);
    const auto copy = doc.selected()[0];
    CHECK(copy != c && std::abs(doc.find(copy)->frame.xaxis * x - 1) < 1e-12);
    // Moving control points leaves the frame alone.
    doc.setSelection({});
    doc.setPointsOn(c, true);
    doc.selectPoint(c, 1);
    ON_Xform other;
    other.Rotation(ON_PI / 4, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    dn::applyGumball(doc, other, false);
    CHECK(std::abs(doc.find(c)->frame.xaxis * x - 1) < 1e-12);
    // Two objects with different frames: the gumball falls back to the construction plane.
    doc.allPointsOff();
    const auto plain = doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    doc.setSelection({c, plain});
    const ON_Plane front(P(0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
    CHECK(dn::gumballAxes(doc, dn::GumballAlign::Object, front).yaxis == ON_3dVector::ZAxis);
    // Saved and read back.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_frame.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    bool found = false;
    for (const auto& o : back.objects())
        if (std::abs(o.frame.xaxis * x - 1) < 1e-12) found = true;
    CHECK(found);
    std::filesystem::remove(path);
}

#include "core/CommandRunner.h"

TEST(gumball_11_made_from_keeps_direction)
{
    // A circle turned 30 degrees, then extruded: the new surface faces the same way (user report).
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto c = doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    doc.setSelection({c});
    dn::applyGumball(doc, *dn::gumballTyped(ON_Plane(P(0, 0), ON_3dVector(0, 0, 1)), dn::GumballPart::RotateZ, 30), false);
    const ON_3dVector x = doc.find(c)->frame.xaxis;
    CHECK(std::abs(x.y - 0.5) < 1e-12);
    dn::applyGumballExtrude(doc, ON_3dVector(0, 0, 4));
    CHECK(std::abs(doc.find(doc.selected()[0])->frame.xaxis * x - 1) < 1e-12);
    // ExtrudeCrv too.
    doc.setSelection({c});
    run.typed("ExtrudeCrv");
    run.typed("6");
    const dn::Object& last = doc.objects().back();
    CHECK(ON_Brep::Cast(last.geometry.get()) && std::abs(last.frame.xaxis * x - 1) < 1e-12);
    // Explode keeps it on every piece.
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(5, 0), P(5, 5)}) pl.Append(p);
    const auto poly = doc.add(ON_PolylineCurve(pl));
    doc.setSelection({poly});
    dn::applyGumball(doc, *dn::gumballTyped(ON_Plane(P(0, 0), ON_3dVector(0, 0, 1)), dn::GumballPart::RotateZ, 30), false);
    run.typed("Explode");
    bool all = doc.selected().size() == 2;
    for (auto id : doc.selected()) all = all && std::abs(doc.find(id)->frame.xaxis * x - 1) < 1e-12;
    CHECK(all);
}

#include "core/PointInput.h"

TEST(ortho_measures_from_the_rotation_centre)
{
    // Rotate: after the centre and a reference point, Ortho works from the centre (90-degree steps),
    // not from the reference point (which allowed only 0 or 180 degrees; user report).
    dn::Document doc;
    dn::CommandRunner run{doc};
    doc.setSelection({doc.add(ON_LineCurve(P(2, 0), P(6, 0)))});
    run.typed("Rotate");
    run.typed("0,0");
    run.typed("5,0");  // first reference point
    const auto base = run.orthoBase();
    CHECK(base && same(*base, P(0, 0)));
    // The cursor up and slightly right of the centre goes straight up: 90 degrees.
    CHECK(base && same(dn::orthoPoint(*base, P(0.5, 4), ON_xy_plane), P(0, 4)));
    run.input(dn::Input::escape());
    // Other commands still work from the last point.
    run.typed("Line");
    run.typed("3,3");
    CHECK(run.orthoBase() && same(*run.orthoBase(), P(3, 3)));
}

TEST(gumball_ortho_follows_turned_axes)
{
    // A gumball turned 30 degrees (following the object): Ortho keeps a centre-ball drag along its own x.
    const double c = std::cos(ON_PI / 6), s = std::sin(ON_PI / 6);
    const ON_Plane frame(P(0, 0), ON_3dVector(c, s, 0), ON_3dVector(-s, c, 0));
    const auto g = dn::gumballShape(frame, 7, 70, top);
    const auto d = dn::gumballDrag(g, dn::GumballPart::Center, rayAt(0, 0), rayAt(9, 6), ON_xy_plane, std::nullopt, true);
    CHECK(d.ok && std::abs(ON_CrossProduct(d.move, frame.xaxis).Length()) < 1e-9 && d.move.Length() > 1);
    // A plane patch drag (xy) with Ortho keeps to one of the patch's two axes.
    const auto e = dn::gumballDrag(g, dn::GumballPart::PlaneXY, rayAt(1, 1), rayAt(2, 8), ON_xy_plane, std::nullopt, true);
    CHECK(e.ok && std::abs(ON_CrossProduct(e.move, frame.yaxis).Length()) < 1e-9);
    // Without Ortho it moves freely.
    const auto f = dn::gumballDrag(g, dn::GumballPart::Center, rayAt(0, 0), rayAt(9, 6), ON_xy_plane, std::nullopt, false);
    CHECK(f.ok && (f.move - ON_3dVector(9, 6, 0)).Length() < 1e-9);
}

TEST(gumball_ortho_rotates_in_quarter_turns)
{
    const auto g = topShape(P(0, 0));
    // A drag of about 70 degrees: 90 with Ortho, as dragged without.
    const auto a = dn::gumballDrag(g, dn::GumballPart::RotateZ, rayAt(5, 0), rayAt(std::cos(1.22), std::sin(1.22)),
                                   ON_xy_plane, std::nullopt, true);
    CHECK(a.ok && std::abs(a.value - 90) < 1e-9);
    const auto b = dn::gumballDrag(g, dn::GumballPart::RotateZ, rayAt(5, 0), rayAt(std::cos(1.22), std::sin(1.22)),
                                   ON_xy_plane, std::nullopt, false);
    CHECK(b.ok && std::abs(b.value - 1.22 * 180 / ON_PI) < 1e-6);
    // About 30 degrees rounds to none at all; about -150 to -180.
    const auto c = dn::gumballDrag(g, dn::GumballPart::RotateZ, rayAt(5, 0), rayAt(std::cos(0.5), std::sin(0.5)),
                                   ON_xy_plane, std::nullopt, true);
    CHECK(c.ok && std::abs(c.value) < 1e-9);
    const auto d = dn::gumballDrag(g, dn::GumballPart::RotateZ, rayAt(5, 0), rayAt(std::cos(-2.6), std::sin(-2.6)),
                                   ON_xy_plane, std::nullopt, true);
    CHECK(d.ok && std::abs(std::abs(d.value) - 180) < 1e-9);
}

TEST(gumball_live_drag_objects)
{
    // A drag shows whole objects live (the viewports draw them moved); control points being moved
    // still come as a preview, since their curve changes shape.
    dn::Document doc;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(5, 0), P(10, 0)}) pl.Append(p);
    const auto curve = doc.add(ON_PolylineCurve(pl));
    const auto point = doc.add(ON_Point(P(20, 0)));
    const auto other = doc.add(ON_LineCurve(P(0, 5), P(5, 5)));
    doc.setSelection({point, other});
    doc.setPointsOn(curve, true);
    doc.selectPoint(curve, 1);
    const ON_Xform xf = ON_Xform::TranslationTransformation(0, 3, 0);
    const auto live = dn::gumballLiveObjects(doc, false);
    CHECK(live.size() == 2 && std::count(live.begin(), live.end(), point) && std::count(live.begin(), live.end(), other));
    const dn::Preview pv = dn::gumballPreview(doc, xf, false, true);
    CHECK(pv.shapes.size() == 1 && pv.quiet.size() == 1 && pv.quiet[0] == curve);  // only the reshaped curve
    // Without live drawing, the whole preview as before.
    CHECK(dn::gumballPreview(doc, xf, false).shapes.size() == 3);
    // Copying: every selected object is shown live as a copy, nothing previewed.
    CHECK(dn::gumballLiveObjects(doc, true).size() == 2 && dn::gumballPreview(doc, xf, true, true).shapes.empty());
}

TEST(gumball_stays_put_after_a_turn)
{
    // An L-shaped polyline: turning it changes its bounding box, so its box centre moves. After a turn
    // the gumball stays at the turn's centre, and the next turn is round the same point.
    dn::Document doc;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 2)}) pl.Append(p);
    const auto c = doc.add(ON_PolylineCurve(pl));
    doc.setSelection({c});
    const ON_3dPoint centre = dn::gumballCenter(doc);
    CHECK(same(centre, P(5, 1)));
    ON_Xform turn;
    turn.Rotation(ON_PI / 6, ON_3dVector(0, 0, 1), centre);
    dn::applyGumball(doc, turn, false);
    std::optional<dn::GumballPin> pin = dn::pinGumball(doc, centre);
    CHECK(!same(dn::gumballCenter(doc), centre));          // the box centre moved...
    CHECK(same(dn::gumballCenter(doc, pin), centre));      // ...the gumball did not
    // Something else moves it (e.g. Undo): back to the box centre.
    doc.undo();
    doc.setSelection({c});
    CHECK(same(dn::gumballCenter(doc, pin), centre));      // undone: the box centre is the old one again
    dn::applyGumball(doc, ON_Xform::TranslationTransformation(3, 0, 0), false);
    CHECK(same(dn::gumballCenter(doc, pin), P(8, 1)));     // moved by something the pin does not know
    // Another selection: the pin does not apply.
    const auto other = doc.add(ON_LineCurve(P(0, 5), P(4, 5)));
    pin = dn::pinGumball(doc, P(100, 100));
    doc.setSelection({other});
    CHECK(same(dn::gumballCenter(doc, pin), P(2, 5)));
}
