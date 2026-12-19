// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-PHYS (docs/commands/render_window.md): the render window's physics, the model's side. A page matrix
// (metres, Y up, column-major) read as a transform of the model (its units, Z up); the result kept: a copy of each
// moved object where the physics left it, on a layer of its own with its name and colour, the originals hidden, all
// in one undo step.
#include <array>
#include <cmath>
#include <memory>

#include "core/Document.h"
#include "core/RenderPhysics.h"
#include "testing.h"

namespace {

std::unique_ptr<ON_Brep> physBox(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// The page matrix (column-major) of a turn by `a` about the page's Y (the model's Z) and a move (tx, ty, tz) in metres.
std::array<double, 16> pageTurnY(double a, double tx, double ty, double tz)
{
    const double c = std::cos(a), s = std::sin(a);
    return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, tx, ty, tz, 1};
}

}  // namespace

TEST(render_physics_page_matrix_to_model)
{
    // A move: page (1, 2, 3) m is the model's (1000, -3000, 2000) mm.
    ON_Xform x = dn::render::pageMatrixToModel(pageTurnY(0, 1, 2, 3), 0.001);
    ON_3dPoint p = x * ON_3dPoint(10, 20, 30);
    CHECK(p.DistanceTo(ON_3dPoint(1010, -2980, 2030)) < 1e-9);
    // A turn of 90 degrees about the page's up is one about the model's Z: the page's +X goes to its -Z, which is the
    // model's +Y; so the model's X axis goes to +Y (counter-clockwise seen from the top).
    x = dn::render::pageMatrixToModel(pageTurnY(M_PI / 2, 0, 0, 0), 1.0);
    p = x * ON_3dPoint(1, 0, 0);
    CHECK(p.DistanceTo(ON_3dPoint(0, 1, 0)) < 1e-9);
    p = x * ON_3dPoint(0, 0, 5);
    CHECK(p.DistanceTo(ON_3dPoint(0, 0, 5)) < 1e-9);
    // A column falling over (a turn about the page's X, which is the model's X): its top goes sideways in the model.
    const double c = std::cos(M_PI / 2), s = std::sin(M_PI / 2);
    const std::array<double, 16> fall = {1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1};
    x = dn::render::pageMatrixToModel(fall, 1.0);
    p = x * ON_3dPoint(0, 0, 3);  // the top, 3 up: page (0, 3, 0) -> (0, 0, 3) towards the viewer -> the model's -Y
    CHECK(p.DistanceTo(ON_3dPoint(0, -3, 0)) < 1e-9);
}

TEST(render_move_objects_in_place)
{
    dn::Document doc;
    const dn::ObjectId a = doc.add(*physBox(0, 0, 0, 400, 400, 3200), 0);
    const dn::ObjectId b = doc.add(*physBox(2000, 0, 0, 2400, 400, 3200), 0);
    const dn::ObjectId c = doc.add(*physBox(4000, 0, 0, 4400, 400, 3200), 0);
    doc.setGroups(a, {{1, "House"}});
    doc.setGroups(b, {{1, "House"}});
    doc.setState(b, false, true);
    const ON_Xform xf = dn::render::pageMatrixToModel(pageTurnY(0, 1, 0, 2), 0.001);
    doc.beginUndo("Move Building");
    const auto moved = dn::render::moveObjects(doc, {a, b, 9999}, xf);
    doc.endUndo();
    CHECK(moved.size() == 1 && moved[0] == a);  // the locked one and the one that is gone stay out
    CHECK(doc.find(a)->geometry->BoundingBox().m_min.DistanceTo(ON_3dPoint(1000, -2000, 0)) < 1e-6);
    CHECK(doc.find(a)->groups.size() == 1);
    CHECK(doc.find(b)->geometry->BoundingBox().m_min.DistanceTo(ON_3dPoint(2000, 0, 0)) < 1e-6);
    CHECK(doc.find(c)->geometry->BoundingBox().m_min.DistanceTo(ON_3dPoint(4000, 0, 0)) < 1e-6);
    CHECK(doc.objects().size() == 3);
    doc.undo();
    CHECK(doc.find(a)->geometry->BoundingBox().m_min.DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-6);
}

TEST(render_physics_bake_one_undo)
{
    dn::Document doc;
    const dn::ObjectId a = doc.add(*physBox(0, 0, 0, 400, 400, 3200), 0);
    const dn::ObjectId b = doc.add(*physBox(2000, 0, 0, 2400, 400, 3200), 0);
    doc.setObjectName(a, "column A");
    doc.setObjectColor(a, ON_Color(200, 10, 10));
    const size_t before = doc.objects().size(), layersBefore = doc.layers().size();
    ON_Xform moveUp = ON_Xform::TranslationTransformation(0, 0, 500);
    doc.beginUndo("Physics Result");
    std::string why;
    const auto r = dn::render::bakePhysics(doc, {{a, moveUp}, {b, ON_Xform::IdentityTransformation}, {9999, moveUp}}, "", true, &why);
    doc.endUndo();
    CHECK(r.made.size() == 2);   // the one that is gone skipped
    CHECK(r.hidden.size() == 2);
    CHECK(r.layerName == "Physics result");
    CHECK(doc.layers().size() == layersBefore + 1);
    const dn::Object* copy = doc.find(r.made[0]);
    CHECK(copy && copy->layer == r.layer && copy->name == "column A" && copy->color == ON_Color(200, 10, 10));
    ON_BoundingBox bb = copy->geometry->BoundingBox();
    CHECK(std::abs(bb.m_min.z - 500) < 1e-6 && std::abs(bb.m_max.z - 3700) < 1e-6);
    CHECK(doc.find(a)->hidden && doc.find(b)->hidden);
    // A second result goes on a layer of its own.
    doc.beginUndo("Physics Result");
    const auto r2 = dn::render::bakePhysics(doc, {{a, moveUp}}, "", false, &why);
    doc.endUndo();
    CHECK(r2.layerName == "Physics result 2" && r2.hidden.empty());
    // A named layer that is there is used as it is.
    doc.beginUndo("Physics Result");
    const auto r3 = dn::render::bakePhysics(doc, {{b, moveUp}}, "Physics result", false, &why);
    doc.endUndo();
    CHECK(r3.layer == r.layer);
    // One undo step each: three undos take it all back.
    CHECK(doc.undo() && doc.undo() && doc.undo());
    CHECK(doc.objects().size() == before);
    CHECK(!doc.find(a)->hidden && !doc.find(b)->hidden);
    CHECK(doc.find(r.made[0]) == nullptr);
}
