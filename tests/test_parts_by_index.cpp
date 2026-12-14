// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Faces and edges by index (batch 27A, docs/commands/mcp_ai_modeling.md, section 4 rows 1-4): select_parts sets the
// picked faces / edges, part= gives a waiting command exactly that face or edge, push_face pushes by a distance in one
// undo step (joining what it reaches); a wrong index changes nothing and says so. DNURBS's own kernel here; the OCCT side
// is tests/occt/test_occt_parts_by_index.cpp.
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/MoveFace.h"
#include "core/ObjectInfo.h"
#include "core/PartsByIndex.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0),
                       P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    int faceTowards(dn::ObjectId id, const ON_3dVector& n) const
    {
        const ON_Brep* b = brep(id);
        int best = -1;
        double most = -2;
        for (int i = 0; i < b->m_F.Count(); ++i)
            if (const double d = dn::outwardNormal(*b, i) * n; d > most) most = d, best = i;
        return best;
    }
    int edgeAt(dn::ObjectId id, const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(id);
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (dn::edgePartPoint(*b, i).DistanceTo(mid) < 1e-6) return i;
        return -1;
    }
    // part= as the window gives it: the input for the waiting prompt.
    bool part(dn::ObjectId id, int face, int edge, std::string* whyOut = nullptr)
    {
        std::string why;
        const auto in = dn::partInput(doc, run.prompt(), id, face, edge, why);
        if (whyOut) *whyOut = why;
        if (!in) return false;
        run.input(*in);
        return true;
    }
};
}  // namespace

TEST(parts_select_set_add_remove)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    s.doc.setSelection({id});
    CHECK(dn::selectParts(s.doc, id, {1, 3}, false, "set").empty());
    CHECK(s.doc.edgeParts() == (std::vector<std::pair<dn::ObjectId, int>>{{id, 1}, {id, 3}}));
    CHECK(s.doc.selected().empty());  // the objects' selection gives way, as with Ctrl+Shift clicks
    CHECK(dn::selectParts(s.doc, id, {5}, false, "add").empty());
    CHECK(s.doc.edgeParts().size() == 3);
    CHECK(dn::selectParts(s.doc, id, {1}, false, "remove").empty());
    CHECK(s.doc.edgeParts() == (std::vector<std::pair<dn::ObjectId, int>>{{id, 3}, {id, 5}}));
    // Faces and edges one kind at a time.
    CHECK(dn::selectParts(s.doc, id, {0}, true, "set").empty());
    CHECK(s.doc.faceParts().size() == 1 && s.doc.edgeParts().empty());
    CHECK(!dn::selectParts(s.doc, id, {0}, true, "toggle").empty());
}

// Row 4: a missing index or object: said clearly, nothing changed.
TEST(parts_4_missing_index_changes_nothing)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    CHECK(dn::selectParts(s.doc, id, {2}, false, "set").empty());
    std::string why = dn::selectParts(s.doc, id, {2, 12, 40}, false, "set");
    CHECK(contains(why, "has no edges 12, 40") && contains(why, "12 edges (0-11)") && contains(why, "list_edges again"));
    CHECK(s.doc.edgeParts() == (std::vector<std::pair<dn::ObjectId, int>>{{id, 2}}));  // as it was
    why = dn::selectParts(s.doc, id, {6}, true, "set");
    CHECK(contains(why, "has no face 6") && contains(why, "list_faces again"));
    CHECK(contains(dn::selectParts(s.doc, 999, {0}, true, "set"), "No object with id 999"));
    CHECK(contains(dn::selectParts(s.doc, id, {}, true, "set"), "at least one face"));
    ON_LineCurve line(P(0, 0), P(1, 0));
    const auto lid = s.doc.add(line);
    CHECK(contains(dn::checkParts(s.doc, lid, {0}, false), "is a LineCurve"));
    // push_face with a missing face: nothing done, no undo step.
    const size_t undo = s.doc.undoCount();
    const dn::FaceDragApplied a = dn::pushFaces(s.doc, id, {9}, 5, dn::PushBoolean::Auto);
    CHECK(a.changed == 0 && contains(a.why, "has no face 9") && s.doc.undoCount() == undo);
    CHECK(std::abs(s.brep(id)->BoundingBox().m_max.z - 5) < 1e-9);
    // part= with a missing edge while a command waits: refused, the command still waits as it was.
    s.type({"DupEdge"});
    const std::string prompt = s.run.prompt().text;
    CHECK(!s.part(id, -1, 30, &why) && contains(why, "has no edge 30"));
    CHECK(s.run.active() && s.run.prompt().text == prompt);
    s.run.input(dn::Input::escape());
}

// part=: the point a click would give (the face's middle as list_faces says, the edge's midpoint), only for a prompt that
// asks for that kind.
TEST(parts_part_input_matches_prompt)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    const ON_Brep* b = s.brep(id);
    const int top = s.faceTowards(id, ON_3dVector::ZAxis);
    dn::Prompt faces;
    faces.pickFaces = true;
    std::string why;
    auto in = dn::partInput(s.doc, faces, id, top, -1, why);
    CHECK(in && in->kind == dn::Input::Kind::Face && in->object == id && in->part == top);
    CHECK(in && in->point.DistanceTo(P(5, 10, 5)) < 1e-6);
    // The same point as list_faces' row.
    const dn::Info rows = dn::listFaces(s.doc, *s.doc.find(id));
    CHECK(contains(rows.json(), "\"point\":[5,10,5]"));
    // A face asked for, an edge given: refused.
    CHECK(!dn::partInput(s.doc, faces, id, -1, 0, why) && contains(why, "not asking for an edge"));
    dn::Prompt edges;
    edges.pickEdges = true;
    edges.text = "Select edges to fillet";
    const int e = s.edgeAt(id, P(5, 0, 5));
    in = dn::partInput(s.doc, edges, id, -1, e, why);
    CHECK(in && in->kind == dn::Input::Kind::Edge && in->part == e && in->point.DistanceTo(P(5, 0, 5)) < 1e-9);
    CHECK(!dn::partInput(s.doc, edges, id, top, -1, why) && contains(why, "not asking for a face") && contains(why, "Select edges to fillet"));
    CHECK(!dn::partInput(s.doc, edges, id, top, e, why) && contains(why, "either"));
    dn::Prompt meshFaces;
    meshFaces.pickFaces = meshFaces.pickMeshFaces = true;
    CHECK(!dn::partInput(s.doc, meshFaces, id, top, -1, why) && contains(why, "mesh face"));
    dn::Prompt curves;  // a curve or an edge under the cursor (FilletEdge's variable radius points ...)
    curves.curveUnderCursor = true;
    CHECK(dn::partInput(s.doc, curves, id, -1, e, why).has_value());
    CHECK(b == s.brep(id));  // nothing changed by asking
}

// Row 2 (own kernel): a command waiting for an edge or a face given it by index: DupEdge, ExtractSrf.
TEST(parts_2_waiting_commands_take_parts)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    s.type({"DupEdge"});
    CHECK(s.part(id, -1, s.edgeAt(id, P(10, 10, 5))));
    s.type({""});
    CHECK(!s.run.active() && s.doc.objects().size() == 2);
    const auto* c = ON_Curve::Cast(s.doc.objects().back().geometry.get());
    CHECK(c && c->PointAtStart().DistanceTo(P(10, 0, 5)) + c->PointAtEnd().DistanceTo(P(10, 20, 5)) < 1e-6 ||
          c && c->PointAtStart().DistanceTo(P(10, 20, 5)) + c->PointAtEnd().DistanceTo(P(10, 0, 5)) < 1e-6);
    s.type({"ExtractSrf"});
    CHECK(s.part(id, s.faceTowards(id, ON_3dVector::ZAxis), -1));
    s.type({""});
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    CHECK(s.brep(id)->m_F.Count() == 5);
}

// Row 1 (own kernel): edges picked by index, then FilletEdge Radius=2 (no Enter since card 39H3): that edge rounded, one undo step.
TEST(parts_1_select_then_filletedge)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    const int front = s.edgeAt(id, P(5, 0, 5));  // the front top edge
    CHECK(dn::selectParts(s.doc, id, {front}, false, "set").empty());
    const size_t undo = s.doc.undoCount();
    s.type({"FilletEdge", "Radius=2"});  // card 39H3: picked edges and a size: done, no Enter
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsSolid() && b->m_F.Count() == 7);
    CHECK(b && std::abs(dn::brepVolume(*b).value - (1000 - (4 - ON_PI) * 10)) < 0.05);
    CHECK(s.doc.undoCount() == undo + 1);
    s.doc.undo();
    CHECK(s.brep(id)->m_F.Count() == 6);
}

// Row 3 (own kernel and Boolean): the top pushed 5 by a distance; into a box above it joins; Boolean none does not.
TEST(parts_3_push_face)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    const size_t undo = s.doc.undoCount();
    const int top = s.faceTowards(id, ON_3dVector::ZAxis);
    dn::FaceDragApplied a = dn::pushFaces(s.doc, id, {top}, 5, dn::PushBoolean::Auto);
    CHECK(a.changed == 1 && a.joined == 0 && a.how == "planar (Sophicfire)");
    CHECK(std::abs(s.brep(id)->BoundingBox().m_max.z - 10) < 1e-9 && std::abs(dn::brepVolume(*s.brep(id)).value - 2000) < 1e-6);
    CHECK(s.doc.undoCount() == undo + 1);
    CHECK(s.doc.faceParts().size() == 1 && s.doc.faceParts()[0].first == id);  // the pushed face, picked again
    CHECK(dn::pushBoolean() == dn::PushBoolean::Auto);
    s.doc.undo();
    CHECK(std::abs(s.brep(id)->BoundingBox().m_max.z - 5) < 1e-9);
    // Into another box above: joined, one undo step brings both back.
    const auto above = s.doc.add(*box(2, 2, 7, 8, 8, 12));
    a = dn::pushFaces(s.doc, id, {top}, 5, dn::PushBoolean::None);
    CHECK(a.changed == 1 && a.joined == 0 && s.doc.find(above));
    CHECK(dn::pushBoolean() == dn::PushBoolean::Auto);  // the user's own choice is left as it was
    s.doc.undo();
    a = dn::pushFaces(s.doc, id, {top}, 5, dn::PushBoolean::Auto);
    CHECK(a.changed == 1 && a.joined == 1 && !s.doc.find(above));
    CHECK(s.brep(id) && s.brep(id)->IsSolid() && std::abs(s.brep(id)->BoundingBox().m_max.z - 12) < 1e-6);
    s.doc.undo();
    CHECK(s.doc.find(above) && std::abs(s.brep(id)->BoundingBox().m_max.z - 5) < 1e-9);
    // Distance 0 refused.
    CHECK(contains(dn::pushFaces(s.doc, id, {top}, 0, dn::PushBoolean::Auto).why, "distance is 0"));
}
