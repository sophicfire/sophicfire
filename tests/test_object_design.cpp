// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 32C (docs/commands/ai_native_features.md): where objects came from (MadeBy), names and tags (objects and faces)
// kept in the 3dm file, find_objects, set_history_value and relations.
#include <cmath>
#include <cstdlib>
#include <string>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/ObjectDesign.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::string tempPath(const char* name)
{
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + name;
}

dn::ObjectId newest(const dn::Document& doc)
{
    dn::ObjectId id = 0;
    for (const auto& o : doc.objects()) id = std::max(id, o.id);
    return id;
}

dn::ObjectId addBox(dn::Document& doc, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return doc.add(*b);
}

dn::ObjectId addCylinder(dn::Document& doc, const ON_3dPoint& base, double r, double h)
{
    ON_Cylinder cyl(ON_Circle(ON_Plane(base, ON_3dVector::ZAxis), r), h);
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, true, true));
    return doc.add(*b);
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

// Row 9: Box, then get_object: made_by says Box and what was given.
TEST(design_box_made_by)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Box");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(40, 20)));
    run.input(dn::Input::typed("10"));
    CHECK(!run.active());
    const dn::Object* box = doc.find(newest(doc));
    CHECK(box && box->madeBy && box->madeBy->command == "Box");
    CHECK(box && box->madeBy && box->madeBy->input.size() >= 3);
    const std::string j = dn::madeByInfo(doc, *box).json();
    CHECK(contains(j, "\"command\":\"Box\""));
    CHECK(contains(j, "10"));
    CHECK(contains(j, "Not recomputable"));
    // Changed by a step: changed_by says so; undo and redo keep it.
    const dn::ObjectId id = box->id;
    doc.beginUndo("Move");
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(box->geometry->Duplicate()));
    const ON_Xform xf = ON_Xform::TranslationTransformation(0, 0, 5);
    g->Transform(xf);
    doc.replace(id, *g, &xf);
    doc.endUndo();
    CHECK(doc.find(id)->madeBy->command == "Box");
    CHECK(doc.find(id)->madeBy->changedBy.size() == 1 && doc.find(id)->madeBy->changedBy[0] == "Move");
    doc.undo();
    CHECK(doc.find(id)->madeBy->changedBy.empty());
    doc.redo();
    CHECK(doc.find(id)->madeBy->changedBy.size() == 1);
    // A boolean's result: made from both, which are gone.
    const dn::ObjectId b2 = addBox(doc, P(30, 0, 0), P(60, 20, 10));
    doc.setSelection({id, b2});
    run.typed("BooleanUnion");
    if (run.active()) run.input(dn::Input::enter());
    const dn::Object* u = doc.find(newest(doc));
    CHECK(u && u->id != b2 && u->madeBy && u->madeBy->command == "BooleanUnion");
    CHECK(u && u->madeBy && u->madeBy->from.size() == 2);
    if (u && u->madeBy && !u->madeBy->fromCommand.empty()) CHECK(u->madeBy->fromCommand[0] == "Box");
}

// A command that does not use the selection does not list it as what it was made from.
TEST(design_selection_not_taken)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId other = addBox(doc, P(100, 0, 0), P(110, 10, 10));
    doc.setSelection({other});
    run.typed("Box");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(10, 10)));
    run.input(dn::Input::typed("10"));
    const dn::Object* box = doc.find(newest(doc));
    CHECK(box && box->id != other && box->madeBy && box->madeBy->from.empty());
}

// Construction history: made_by.history, and a value changed and made again (set_history_value).
TEST(design_history_value)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_NurbsCurve nc;
    ON_LineCurve(P(0, 0), P(10, 0)).GetNurbForm(nc);
    const dn::ObjectId c = doc.add(nc);
    dn::historySettings() = dn::HistorySettings{};
    dn::historySettings().record = true;
    doc.setSelection({c});
    run.typed("ExtrudeCrv");
    run.input(dn::Input::typed("5"));
    const dn::ObjectId srf = newest(doc);
    CHECK(srf != c && dn::hasHistory(*doc.find(srf)));
    const std::string j = dn::madeByInfo(doc, *doc.find(srf)).json();
    CHECK(contains(j, "\"history\""));
    CHECK(contains(j, "set_history_value"));
    CHECK(contains(j, "\"distance\":5"));
    CHECK(doc.find(srf)->madeBy && doc.find(srf)->madeBy->from.size() == 1);
    doc.beginUndo("[AI] set_history_value");
    std::string why;
    CHECK(dn::setHistoryValue(doc, srf, "distance", 12, &why) == 1);
    doc.endUndo();
    CHECK(std::abs(doc.find(srf)->geometry->BoundingBox().m_max.z - 12) < 1e-6);
    CHECK(dn::hasHistory(*doc.find(srf)));  // still has it, with the new value
    CHECK(contains(dn::madeByInfo(doc, *doc.find(srf)).json(), "\"distance\":12"));
    CHECK(dn::setHistoryValue(doc, srf, "nothing", 1, &why) == 0 && contains(why, "distance"));
    doc.undo();
    CHECK(std::abs(doc.find(srf)->geometry->BoundingBox().m_max.z - 5) < 1e-6);
    dn::historySettings() = dn::HistorySettings{};
}

// Row 10: names and tags (objects and faces), found and selected by them, kept through a 3dm file.
TEST(design_names_tags_3dm)
{
    dn::Document doc;
    const dn::ObjectId a = addBox(doc, P(0, 0, 0), P(10, 10, 40));
    const dn::ObjectId b = addBox(doc, P(30, 0, 0), P(40, 10, 40));
    const dn::ObjectId c = addCylinder(doc, P(100, 0, 0), 3, 5);
    doc.beginUndo("[AI] name_object");
    doc.setObjectName(a, "left leg");
    CHECK(doc.setObjectTags(a, {" Leg", "oak", "leg"}));
    doc.setObjectName(b, "right leg");
    doc.setObjectTags(b, {"leg"});
    dn::FaceLabel top;
    top.name = "mount";
    top.tags = {"Top"};
    CHECK(dn::placeFaceLabel(*doc.find(a)->geometry, 5, top));
    CHECK(doc.setFaceLabels(a, {{5, top}}));
    doc.endUndo();
    CHECK(doc.find(a)->tags == (std::vector<std::string>{"leg", "oak"}));
    CHECK(doc.find(a)->faceLabels.at(5).tags == std::vector<std::string>{"top"});

    dn::FindQuery q;
    q.tags = {"leg"};
    CHECK(dn::findObjects(doc, q).size() == 2);
    q = {};
    q.name = "LEFT LEG";
    q.exactName = true;
    CHECK(dn::findObjects(doc, q).size() == 1 && dn::findObjects(doc, q)[0].id == a);
    q = {};
    q.name = "leg";
    CHECK(dn::findObjects(doc, q).size() == 2);
    q = {};
    q.kind = "solid";
    q.maxSize = 20;
    CHECK(dn::findObjects(doc, q).size() == 1 && dn::findObjects(doc, q)[0].id == c);
    q = {};
    q.faceName = "mount";
    CHECK(dn::findObjects(doc, q).size() == 1 && dn::findObjects(doc, q)[0].faces == std::vector<int>{5});
    CHECK(contains(dn::findObjectsInfo(doc, q).json(), "\"name\":\"mount\""));
    dn::Info details = dn::Info::mapOf();
    dn::addDesignDetails(doc, *doc.find(a), details);
    CHECK(contains(details.json(), "\"tags\":[\"leg\",\"oak\"]") && contains(details.json(), "named_faces"));

    // Undo takes the names and tags back as one step.
    doc.undo();
    CHECK(doc.find(a)->name.empty() && doc.find(a)->tags.empty() && doc.find(a)->faceLabels.empty());
    doc.redo();
    CHECK(doc.find(a)->name == "left leg" && doc.find(a)->tags.size() == 2);

    const std::string path = tempPath("dnurbs_design_names.3dm");
    std::string err;
    CHECK(dn::write3dm(doc, path, &err));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &err));
    q = {};
    q.name = "left leg";
    q.exactName = true;
    const auto found = dn::findObjects(back, q);
    CHECK(found.size() == 1);
    if (!found.empty()) {
        const dn::Object* o = back.find(found[0].id);
        CHECK(o->tags == (std::vector<std::string>{"leg", "oak"}));
        CHECK(o->faceLabels.size() == 1 && o->faceLabels.count(5) && o->faceLabels.at(5).name == "mount");
    }
    q = {};
    q.tags = {"leg"};
    CHECK(dn::findObjects(back, q).size() == 2);
    // DNURBS_KEEP_DESIGN_3DM=<path>: the file kept there too (to open it in DNURBS or Rhino by hand).
    if (const char* keep = std::getenv("DNURBS_KEEP_DESIGN_3DM")) CHECK(dn::write3dm(doc, keep));
    std::remove(path.c_str());
}

// MadeBy is kept in the 3dm file too.
TEST(design_made_by_3dm)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Box");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(4, 4)));
    run.input(dn::Input::typed("4"));
    const std::string path = tempPath("dnurbs_design_madeby.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 1);
    if (!back.objects().empty()) {
        const dn::Object& o = back.objects().front();
        CHECK(o.madeBy && o.madeBy->command == "Box" && o.madeBy->input.size() == doc.objects().front().madeBy->input.size());
    }
    std::remove(path.c_str());
}

// Face labels follow a change that adds faces (found again by position).
TEST(design_face_labels_follow)
{
    dn::Document doc;
    const dn::ObjectId a = addBox(doc, P(0, 0, 0), P(10, 10, 10));
    dn::FaceLabel top;
    top.name = "top";
    CHECK(dn::placeFaceLabel(*doc.find(a)->geometry, 5, top));
    CHECK(std::abs(top.where.z - 10) < 1e-6 && top.normal.z > 0.99);
    doc.setFaceLabels(a, {{5, top}});
    // The same box with a hole through it: more faces; the top is found again.
    const ON_Brep* b = ON_Brep::Cast(doc.find(a)->geometry.get());
    ON_Cylinder cyl(ON_Circle(ON_Plane(P(5, 5, -1), ON_3dVector::ZAxis), 2), 12);
    std::unique_ptr<ON_Brep> drill(ON_BrepCylinder(cyl, true, true));
    const dn::BooleanResult r = dn::booleanSolids(*b, *drill, dn::BooleanOp::Difference, 0.001);
    CHECK(r.breps.size() == 1);
    if (r.breps.size() == 1) {
        doc.beginUndo("BooleanDifference");
        doc.replace(a, *r.breps[0]);
        doc.endUndo();
        const auto& labels = doc.find(a)->faceLabels;
        CHECK(labels.size() == 1);
        if (labels.size() == 1) {
            const int f = labels.begin()->first;
            const ON_3dPoint m = dn::faceMiddlePoint(*ON_Brep::Cast(doc.find(a)->geometry.get()), f);
            CHECK(std::abs(m.z - 10) < 1e-6);
        }
    }
}

// Row 11: two coaxial parts sitting on each other: coaxial, touching (which faces), gap 0.
TEST(design_relations_coaxial_touching)
{
    dn::Document doc;
    const dn::ObjectId a = addCylinder(doc, P(0, 0, 0), 5, 10);
    const dn::ObjectId b = addCylinder(doc, P(0, 0, 10), 3, 8);
    const dn::Info r = dn::relations(doc, {a, b}, 0.01);
    const std::string j = r.json();
    CHECK(!r.get("error"));
    const dn::Info* pairs = r.get("pairs");
    CHECK(pairs && pairs->list.size() == 1);
    if (pairs && pairs->list.size() == 1) {
        const dn::Info& p = pairs->list[0];
        CHECK(p.get("state") && p.get("state")->text == "touching");
        CHECK(p.get("gap") && p.get("gap")->number == 0);
        CHECK(p.get("coaxial") && !p.get("coaxial")->list.empty());
        const dn::Info* c = p.get("contacts");
        CHECK(c && c->list.size() == 1);
        if (c && c->list.size() == 1) {
            // a's top cap against b's bottom cap, the smaller disc's area.
            CHECK(std::abs(c->list[0].get("area")->number - ON_PI * 9) < 0.05 * ON_PI * 9);
            const ON_Brep* ba = ON_Brep::Cast(doc.find(a)->geometry.get());
            const ON_3dPoint m = dn::faceMiddlePoint(*ba, int(c->list[0].get("face_a")->number));
            CHECK(std::abs(m.z - 10) < 1e-6);
        }
    }
    CHECK(contains(j, "touching") && contains(j, "coaxial"));
}

// A shaft in a hole of the same size: cylinder against cylinder; two boxes apart: facing faces and the gap; mirror images.
TEST(design_relations_gap_symmetric)
{
    dn::Document doc;
    const dn::ObjectId a = addBox(doc, P(-12, 0, 0), P(-2, 10, 10));
    const dn::ObjectId b = addBox(doc, P(2, 0, 0), P(12, 10, 10));
    const dn::Info r = dn::relations(doc, {a, b}, 0.01);
    const dn::Info& p = r.get("pairs")->list.at(0);
    CHECK(p.get("state")->text == "apart");
    CHECK(std::abs(p.get("gap")->number - 4) < 1e-6);
    CHECK(p.get("facing") && std::abs(p.get("facing")->list.at(0).get("gap")->number - 4) < 1e-6);
    CHECK(p.get("coplanar") && p.get("coplanar")->list.size() == 4);  // top, bottom, front, back flush
    CHECK(p.get("symmetric") && p.get("symmetric")->get("plane")->text == "YZ");
    // One id: the parts near it.
    const dn::Info one = dn::relations(doc, {a}, 0.01);
    CHECK(one.get("near") && one.get("near")->number == 1);
    // A pin in a hole of its size.
    ON_Cylinder hole(ON_Circle(ON_Plane(P(50, 0, -1), ON_3dVector::ZAxis), 3), 12);
    std::unique_ptr<ON_Brep> drill(ON_BrepCylinder(hole, true, true));
    ON_3dPoint c[8] = {P(40, -10, 0), P(60, -10, 0), P(60, 10, 0), P(40, 10, 0), P(40, -10, 10), P(60, -10, 10), P(60, 10, 10), P(40, 10, 10)};
    std::unique_ptr<ON_Brep> block(ON_BrepBox(c));
    const dn::BooleanResult holed = dn::booleanSolids(*block, *drill, dn::BooleanOp::Difference, 0.001);
    CHECK(holed.breps.size() == 1);
    if (holed.breps.size() == 1) {
        const dn::ObjectId plate = doc.add(*holed.breps[0]);
        const dn::ObjectId pin = addCylinder(doc, P(50, 0, 0), 3, 20);
        const dn::Info rr = dn::relations(doc, {plate, pin}, 0.01);
        const dn::Info& pp = rr.get("pairs")->list.at(0);
        const dn::Info* contacts = pp.get("contacts");
        bool cylinderContact = false;
        if (contacts)
            for (const dn::Info& x : contacts->list) cylinderContact = cylinderContact || x.get("type")->text == "cylinder";
        CHECK(cylinderContact);
        CHECK(pp.get("coaxial") != nullptr);
    }
}
