// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39J3 (docs/commands/batch39_plan.md, rows 10-11): edges by where they are (where's "max" / "min", face=, near=)
// for list_edges, select_parts and intent fillet / chamfer; face names found again by their face's geometry (and said
// when lost); Cylinder taking a typed point as the axis's other end; Polyline closing itself with words after it.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/BrepWhere.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Intents.h"
#include "core/ObjectDesign.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// An L-shaped block (a 10 x 10 square with its 6 x 6 corner at +x +y cut away), 5 tall.
std::unique_ptr<ON_Brep> lBlock()
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(0, 0, 0), P(10, 0, 0), P(10, 4, 0), P(4, 4, 0), P(4, 10, 0), P(0, 10, 0), P(0, 0, 0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 5), true, 0.001, why);
}

dn::json::Value J(const std::string& text) { return *dn::json::parse(text); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// The face whose middle (box centre) is `m`; the planar face lying at that level facing `n` otherwise.
int faceFacing(const ON_Brep& b, const ON_3dVector& n, double level)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_Plane pl;
        if (!b.m_F[f].SurfaceOf()->IsPlanar(&pl, 1e-6)) continue;
        ON_3dVector z = pl.zaxis;
        if (b.m_F[f].m_bRev) z = -z;
        if (b.IsSolid() && b.SolidOrientation() == -1) z = -z;
        const ON_3dPoint c = b.m_F[f].BoundingBox().Center();
        if (z * n > 0.999 && std::fabs(c.x * n.x + c.y * n.y + c.z * n.z - level) < 1e-6) return f;
    }
    return -1;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    dn::ObjectId newest() const
    {
        dn::ObjectId id = 0;
        for (const dn::Object& o : doc.objects()) id = std::max(id, o.id);
        return id;
    }
};

}  // namespace

TEST(batch39j3_edges_by_where_they_are)
{
    dn::initOpenNurbs();
    const auto b = box(0, 0, 0, 30, 20, 8);
    std::string why;
    // "max" / "min" on an axis: the top's and bottom's four edges, the top face.
    const auto top = dn::brepPartsWhere(*b, false, J(R"({"z": "max"})"), 0.001, &why);
    CHECK(top && top->size() == 4);
    const auto bottom = dn::brepPartsWhere(*b, false, J(R"({"z": "min"})"), 0.001, &why);
    CHECK(bottom && bottom->size() == 4 && *bottom != *top);
    const auto byNumber = dn::brepPartsWhere(*b, false, J(R"({"z": 8})"), 0.001, &why);
    CHECK(byNumber && *byNumber == *top);
    const auto topFace = dn::brepPartsWhere(*b, true, J(R"({"z": "max"})"), 0.001, &why);
    CHECK(topFace && topFace->size() == 1 && (*topFace)[0] == faceFacing(*b, ON_3dVector(0, 0, 1), 8));
    const auto inPlane = dn::brepPartsWhere(*b, false, J(R"({"plane": {"x": "max"}})"), 0.001, &why);
    CHECK(inPlane && inPlane->size() == 4);
    // face=: the edges round the faces meeting a face condition.
    const auto upFaces = dn::brepPartsWhere(*b, false, J(R"({"face": {"normal": [0, 0, 1]}})"), 0.001, &why);
    CHECK(upFaces && *upFaces == *top);
    const auto frontAndTop = dn::brepPartsWhere(*b, false, J(R"({"face": {"normal": [0, -1, 0]}, "z": "max"})"), 0.001, &why);
    CHECK(frontAndTop && frontAndTop->size() == 1);
    // near=: the nearest edge; with within=, every edge that near.
    const auto nearOne = dn::brepPartsWhere(*b, false, J(R"({"near": [15, -1, 8.5]})"), 0.001, &why);
    CHECK(nearOne && nearOne->size() == 1 && frontAndTop && *nearOne == *frontAndTop);
    const auto corner = dn::brepPartsWhere(*b, false, J(R"({"near": [0, 0, 0], "within": 0.5})"), 0.001, &why);
    CHECK(corner && corner->size() == 3);
    const auto nearFace = dn::brepPartsWhere(*b, true, J(R"({"near": [15, 10, 20]})"), 0.001, &why);
    CHECK(nearFace && topFace && *nearFace == *topFace);
    // Said wrong: what is wrong.
    CHECK(!dn::brepPartsWhere(*b, false, J(R"({"z": "highest"})"), 0.001, &why) && has(why, "\"max\""));
    CHECK(!dn::brepPartsWhere(*b, true, J(R"({"face": {"z": 8}})"), 0.001, &why) && has(why, "picks edges"));
    CHECK(!dn::brepPartsWhere(*b, false, J(R"({"within": 2})"), 0.001, &why) && has(why, "within goes with near"));
    CHECK(!dn::brepPartsWhere(*b, false, J(R"({"near": [1, 2]})"), 0.001, &why) && has(why, "near is a point"));
}

TEST(batch39j3_intent_fillet_by_where)
{
    dn::initOpenNurbs();
    dn::Document doc;
    const dn::ObjectId id = doc.add(*box(0, 0, 0, 30, 20, 8));
    const auto e = dn::expandIntent(doc, J(R"({"op": "fillet", "id": )" + std::to_string(id) + R"(, "where": {"z": "max"}, "radius": 2})"),
                                    ON_Plane::World_xy, 0, {});
    CHECK(e.why.empty());
    CHECK(e.steps.size() == 2 && e.steps[0].tool == "select_parts" && e.steps[0].args.get("edges") && e.steps[0].args.get("edges")->items.size() == 4);
    CHECK(has(e.summary, "4 edges where"));
    bool said = false;
    for (const std::string& n : e.notes) said = said || (has(n, "picked by where they are") && has(n, "straight edge"));
    CHECK(said);
    // plane= and loop= as where's keys; a chamfer the same.
    const auto c = dn::expandIntent(doc, J(R"({"op": "chamfer", "id": )" + std::to_string(id) + R"(, "plane": {"z": 0}, "distance": 1})"),
                                    ON_Plane::World_xy, 0, {});
    CHECK(c.why.empty() && c.steps.size() == 2 && c.steps[0].args.get("edges")->items.size() == 4);
    const auto none = dn::expandIntent(doc, J(R"({"op": "fillet", "id": )" + std::to_string(id) + R"(, "where": {"radius": 3}, "radius": 1})"),
                                       ON_Plane::World_xy, 0, {});
    CHECK(has(none.why, "no edge of object"));
    const auto two = dn::expandIntent(doc, J(R"({"op": "fillet", "id": )" + std::to_string(id) + R"(, "edges": [0], "where": {"z": 0}, "radius": 1})"),
                                      ON_Plane::World_xy, 0, {});
    CHECK(has(two.why, "give one of"));
    CHECK(dn::intentArgumentError(J(R"({"op": "fillet", "id": 1, "where": {"z": "max"}, "radius": 2})")).empty());
}

TEST(batch39j3_face_names_follow_by_geometry)
{
    dn::initOpenNurbs();
    const auto b = box(0, 0, 0, 10, 10, 5);
    const int top = faceFacing(*b, ON_3dVector(0, 0, 1), 5);
    const int back = faceFacing(*b, ON_3dVector(0, 1, 0), 10);
    const int right = faceFacing(*b, ON_3dVector(1, 0, 0), 10);
    std::map<int, dn::FaceLabel> labels;
    labels[top].name = "top";
    labels[back].name = "back";
    labels[right].name = "right";
    for (auto& [f, l] : labels) dn::placeFaceLabel(*b, f, l);
    // A corner cut away (the L): the top is smaller, the back shorter, both still there; the right side at x 10 is
    // still there too (shorter).
    const auto l = lBlock();
    std::vector<std::string> lost;
    auto got = dn::followFaceLabels(*b, *l, labels, 0.001, &lost);
    CHECK(lost.empty());
    CHECK(got.size() == 3);
    CHECK(got.count(faceFacing(*l, ON_3dVector(0, 0, 1), 5)) && got[faceFacing(*l, ON_3dVector(0, 0, 1), 5)].name == "top");
    CHECK(got.count(faceFacing(*l, ON_3dVector(0, 1, 0), 10)) && got[faceFacing(*l, ON_3dVector(0, 1, 0), 10)].name == "back");
    CHECK(got.count(faceFacing(*l, ON_3dVector(1, 0, 0), 10)) && got[faceFacing(*l, ON_3dVector(1, 0, 0), 10)].name == "right");
    // The top pushed up (as many faces): the top found again, moved; the sides on their planes.
    const auto taller = box(0, 0, 0, 10, 10, 8);
    lost.clear();
    got = dn::followFaceLabels(*b, *taller, labels, 0.001, &lost);
    CHECK(lost.empty() && got.size() == 3);
    CHECK(got.count(faceFacing(*taller, ON_3dVector(0, 0, 1), 8)) && got[faceFacing(*taller, ON_3dVector(0, 0, 1), 8)].name == "top");
    // A solid with no face where the right side was: that name is lost and said, not given to another face.
    ON_Circle circle(ON_Plane::World_xy, 5);
    circle.Translate(ON_3dVector(5, 5, 0));
    std::string why;
    const auto cyl = dn::extrudeCurve(ON_ArcCurve(circle), ON_3dVector(0, 0, 5), true, 0.001, why);
    lost.clear();
    got = dn::followFaceLabels(*b, *cyl, labels, 0.001, &lost, false);
    CHECK(got.size() == 1);  // the top: the cylinder's top cap lies on the same plane
    CHECK(lost.size() == 2 && std::any_of(lost.begin(), lost.end(), [](const std::string& s) { return has(s, "'right'"); }));
    for (const auto& [f, x] : got) CHECK(x.name == "top" && f == faceFacing(*cyl, ON_3dVector(0, 0, 1), 5));
}

TEST(batch39j3_face_names_through_steps)
{
    dn::initOpenNurbs();
    dn::Document doc;
    const dn::ObjectId id = doc.add(*box(0, 0, 0, 10, 10, 5));
    {
        const auto& b = *ON_Brep::Cast(doc.find(id)->geometry.get());
        std::map<int, dn::FaceLabel> labels;
        labels[faceFacing(b, ON_3dVector(0, 0, 1), 5)].name = "top";
        labels[faceFacing(b, ON_3dVector(1, 0, 0), 10)].name = "right";
        for (auto& [f, l] : labels) dn::placeFaceLabel(b, f, l);
        doc.setFaceLabels(id, labels);
    }
    // A step that uses the box up and makes the L (as a boolean does): the names go to the L's faces.
    doc.beginUndo("BooleanDifference");
    doc.remove(id);
    const dn::ObjectId lid = doc.add(*lBlock());
    doc.endUndo();
    const dn::Object* lo = doc.find(lid);
    CHECK(lo && lo->faceLabels.size() == 2);
    const unsigned long before = dn::lostFaceNameSerial();
    // A step that changes it into something with no right side: 'right' is lost and said.
    ON_Circle circle(ON_Plane::World_xy, 3);
    circle.Translate(ON_3dVector(3, 3, 0));
    std::string why;
    doc.beginUndo("Squash");
    doc.replace(lid, *dn::extrudeCurve(ON_ArcCurve(circle), ON_3dVector(0, 0, 5), true, 0.001, why));
    doc.endUndo();
    CHECK(dn::lostFaceNameSerial() == before + 1);
    const auto lost = dn::lostFaceNames(doc);
    CHECK(!lost.empty() && has(lost.back().what, "'right'") && lost.back().step == "Squash" && lost.back().id == lid);
    lo = doc.find(lid);
    CHECK(lo && lo->faceLabels.size() == 1 && lo->faceLabels.begin()->second.name == "top");
}

TEST(batch39j3_cylinder_to_a_typed_point)
{
    dn::initOpenNurbs();
    Session s;
    // The point is the axis's other end: along x, 40 long, in one line with no stop.
    CHECK(s.line("Cylinder 0,0,10 5 40,0,10"));
    const dn::Object* o = s.doc.find(s.newest());
    CHECK(o != nullptr);
    if (o) {
        const ON_BoundingBox bb = o->geometry->BoundingBox();
        CHECK(std::fabs(bb.m_min.x - 0) < 1e-6 && std::fabs(bb.m_max.x - 40) < 1e-6);
        CHECK(std::fabs(bb.m_min.z - 5) < 1e-6 && std::fabs(bb.m_max.z - 15) < 1e-6);
    }
    // A number is still a height; a point straight above the centre is the same as its height.
    CHECK(s.line("Cylinder 100,0,0 5 30"));
    CHECK(std::fabs(s.doc.find(s.newest())->geometry->BoundingBox().m_max.z - 30) < 1e-6);
    CHECK(s.line("Cylinder 200,0,0 5 200,0,25"));
    const ON_BoundingBox up = s.doc.find(s.newest())->geometry->BoundingBox();
    CHECK(std::fabs(up.m_max.z - 25) < 1e-6 && std::fabs(up.m_min.x - 195) < 1e-6 && std::fabs(up.m_max.x - 205) < 1e-6);
}

TEST(batch39j3_polyline_closed_then_enter)
{
    dn::initOpenNurbs();
    Session s;
    const size_t before = s.doc.objects().size();
    // Closing on its first point ends it; the Enter after it is a note, the line does not fail, nothing repeats.
    CHECK(s.line("Polyline 0,0,0 10,0,0 10,10,0 0,0,0 Enter"));
    CHECK(s.doc.objects().size() == before + 1);
    const auto* c = ON_Curve::Cast(s.doc.find(s.newest())->geometry.get());
    CHECK(c && c->IsClosed());
    CHECK(!s.run.active());
}
