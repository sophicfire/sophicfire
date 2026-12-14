// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Faces and edges by index with OCCT, as the app has them (batch 27A, docs/commands/mcp_ai_modeling.md, section 4 rows
// 1-3): the edge found with list_edges picked by index and rounded by FilletEdge Radius=2; the same edge given to a
// waiting FilletEdge with part=; a filleted box's top pushed by a distance (the fillets follow), and pushed into
// another box (joined). Built only with OCCT (dnurbs_occt_tests).
// Card 39H3 (docs/commands/batch39_plan.md): with edges picked first and a size given (Radius=2 with the name, typed next,
// or a number), FilletEdge / ChamferEdge / BlendEdge finish without another Enter, one undo step; no size: they wait.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/MoveFace.h"
#include "core/ObjectInfo.h"
#include "core/PartsByIndex.h"
#include "core/ToolsFiles.h"
#include "core/commands/FilletEdgeCommand.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctStretch.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {
double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    Session()
    {
        dn::occt::installEdgeRounding();
        dn::occt::installFaceOffsetting();
        dn::occt::installDirectEdit();
        dn::FilletEdgeCommand::setBackground(false);
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    // The index list_edges gives the edge whose midpoint is `mid` (read from its rows, as an AI client would).
    int listedEdge(dn::ObjectId id, const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(id);
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (dn::edgePartPoint(*b, i).DistanceTo(mid) < 1e-6) return i;
        return -1;
    }
    int faceTowards(dn::ObjectId id, const ON_3dVector& n) const
    {
        const ON_Brep* b = brep(id);
        int best = -1;
        double most = -2;
        for (int i = 0; i < b->m_F.Count(); ++i)
            if (const double d = dn::outwardNormal(*b, i) * n; d > most) most = d, best = i;
        return best;
    }
    // A line as a script or MCP's run_command plays it (options after the name held for its prompts).
    void line(const std::string& text)
    {
        dn::CommandFilePlayer player(run);
        player.play({{1, text}}, "test");
    }
    void finish()
    {
        if (run.active() && run.prompt().text.rfind("Press Enter", 0) == 0) type({""});
    }
};
// The solid's top, from its tight box (get_scene's): OCCT's faces may lie on larger surfaces.
double topZ(const Session& s, dn::ObjectId id) { return dn::objectBox(s.doc, *s.doc.find(id)).m_max.z; }
// What a 10 x 20 x 5 box loses to a radius 2 fillet along its 10 long front top edge.
const double kFilleted = 1000 - (4 - ON_PI) * 10;
}  // namespace

// Row 1: list_edges' index of the front top edge, select_parts, FilletEdge Radius=2, Enter: rounded, one undo step.
TEST(occt_parts_1_select_then_filletedge)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    const int front = s.listedEdge(id, P(5, 0, 5));
    CHECK(front >= 0);
    CHECK(dn::selectParts(s.doc, id, {front}, false, "set").empty());
    const size_t undo = s.doc.undoCount();
    s.type({"FilletEdge", "Radius=2"});  // card 39H3: picked edges and a size: done, no Enter
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && b->m_F.Count() == 7 && near(vol(*b), kFilleted, 1e-6));
    // The rounded face is along x at the front top: list_faces says cylinder, radius 2.
    CHECK(dn::listFaces(s.doc, *s.doc.find(id)).json().find("\"type\":\"cylinder\",\"radius\":2") != std::string::npos);
    CHECK(s.doc.undoCount() == undo + 1);
    s.doc.undo();
    CHECK(s.brep(id)->m_F.Count() == 6);
}

// Row 2: FilletEdge waiting for edges, given the same edge with part=: as if it had been clicked.
TEST(occt_parts_2_part_while_filletedge_waits)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    s.type({"FilletEdge", "Radius=2"});
    CHECK(s.run.active() && s.run.prompt().pickEdges);
    std::string why;
    const auto in = dn::partInput(s.doc, s.run.prompt(), id, -1, s.listedEdge(id, P(5, 0, 5)), why);
    CHECK(in.has_value());
    if (in) s.run.input(*in);
    s.type({""});
    s.finish();
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsSolid() && b->m_F.Count() == 7 && near(vol(*b), kFilleted, 1e-6));
}

// Row 3: the filleted box's top pushed 5 (stretched with its fillet), then pushed into a box above it (joined).
TEST(occt_parts_3_push_face_filleted_and_into_another)
{
    Session s;
    const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
    CHECK(dn::selectParts(s.doc, id, {s.listedEdge(id, P(5, 0, 5))}, false, "set").empty());
    s.type({"FilletEdge", "Radius=2"});
    CHECK(!s.run.active() && s.brep(id)->m_F.Count() == 7);
    const size_t undo = s.doc.undoCount();
    const int top = s.faceTowards(id, ON_3dVector::ZAxis);
    dn::FaceDragApplied a = dn::pushFaces(s.doc, id, {top}, 5, dn::PushBoolean::Auto);
    CHECK(a.changed == 1 && a.why.empty());
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid());
    CHECK(std::abs(topZ(s, id) - 10) < 1e-6 && near(vol(*b), kFilleted + 10 * 20 * 5, 1e-4));
    CHECK(s.doc.undoCount() == undo + 1);
    s.doc.undo();
    CHECK(std::abs(topZ(s, id) - 5) < 1e-6);
    const auto above = s.doc.add(*box(2, 4, 7, 8, 16, 12));
    a = dn::pushFaces(s.doc, id, {s.faceTowards(id, ON_3dVector::ZAxis)}, 5, dn::PushBoolean::Auto);
    CHECK(a.changed == 1 && a.joined == 1 && !s.doc.find(above));
    b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && std::abs(topZ(s, id) - 12) < 1e-6);
    CHECK(near(vol(*b), kFilleted + 10 * 20 * 5 + 6 * 12 * 2, 1e-4));
    s.doc.undo();
    CHECK(s.doc.find(above) && std::abs(topZ(s, id) - 5) < 1e-6);
}

// Card 39H3 row 9: the four top edges picked, then FilletEdge Radius=2 / ChamferEdge Distance=1 / BlendEdge Distance=1 as
// one line (MCP's run_command), a number typed next, or Radius=2 typed next: done at once, one undo step. Without a size
// the command waits (and says to give one); edges clicked inside the command still wait for Enter.
TEST(occt_parts_39h3_picked_edges_finish_with_a_size)
{
    auto topEdges = [](Session& s, dn::ObjectId id) {
        std::vector<int> out;
        for (const ON_3dPoint& m : {P(5, 0, 5), P(10, 10, 5), P(5, 20, 5), P(0, 10, 5)}) out.push_back(s.listedEdge(id, m));
        return out;
    };
    struct Case {
        const char* how;
        std::vector<const char*> typed;  // after the picking; a line when one entry has a space
        int faces;                       // the solid's faces after it
    };
    const std::vector<Case> cases = {
        {"FilletEdge Radius=2 as one line", {"FilletEdge Radius=2"}, 10},
        {"FilletEdge Radius=2 Variable=No as one line", {"FilletEdge Radius=2 Variable=No"}, 10},
        {"FilletEdge, then Radius=2", {"FilletEdge", "Radius=2"}, 10},
        {"FilletEdge, then 2", {"FilletEdge", "2"}, 10},
        {"ChamferEdge Distance=1 Style=Equal as one line", {"ChamferEdge Distance=1 Style=Equal"}, 10},
        {"ChamferEdge, then 1", {"ChamferEdge", "1"}, 10},
        {"BlendEdge Distance=1 as one line", {"BlendEdge Distance=1"}, 0},
        {"BlendEdge, then 1", {"BlendEdge", "1"}, 0},
    };
    for (const Case& c : cases) {
        Session s;
        dn::FilletEdgeCommand::resetOptions();
        const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
        const auto edges = topEdges(s, id);
        CHECK(std::find(edges.begin(), edges.end(), -1) == edges.end());
        CHECK(dn::selectParts(s.doc, id, edges, false, "set").empty());
        const size_t undo = s.doc.undoCount();
        for (const char* t : c.typed) {
            if (std::string(t).find(' ') != std::string::npos) s.line(t);
            else s.run.typed(t);
        }
        const bool done = !s.run.active();
        CHECK(done);
        const ON_Brep* b = s.brep(id);
        CHECK(b && b->IsValid() && b->IsSolid() && vol(*b) < 1000 - 1);
        if (c.faces) CHECK(b && b->m_F.Count() == c.faces);
        else CHECK(b && b->m_F.Count() > 6);
        CHECK(s.doc.undoCount() == undo + 1);
        if (!done) std::printf("    %s: still waiting at '%s'\n", c.how, s.run.prompt().text.c_str());
        s.doc.undo();
        CHECK(s.brep(id)->m_F.Count() == 6);
    }
    // No size given (an option only, or nothing): it waits and asks.
    for (const char* line : {"FilletEdge Variable=No", "FilletEdge"}) {
        Session s;
        const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
        CHECK(dn::selectParts(s.doc, id, topEdges(s, id), false, "set").empty());
        s.line(line);
        CHECK(s.run.active() && s.brep(id)->m_F.Count() == 6);
        s.run.typed("1.5");  // then a number: done
        CHECK(!s.run.active() && s.brep(id)->m_F.Count() == 10);
    }
    // Variable=Yes (its ends' radii come next): Radius=1 with the name does not finish it.
    {
        Session s;
        const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
        CHECK(dn::selectParts(s.doc, id, {s.listedEdge(id, P(5, 0, 5))}, false, "set").empty());
        s.line("FilletEdge Radius=1 Variable=Yes");
        CHECK(s.run.active() && s.brep(id)->m_F.Count() == 6);
        s.run.input(dn::Input::escape());
        dn::FilletEdgeCommand::resetOptions();
    }
    // Edges clicked inside the command (not picked before it): the size previews, Enter applies, as before.
    {
        Session s;
        const auto id = s.doc.add(*box(0, 0, 0, 10, 20, 5));
        s.type({"FilletEdge"});
        std::string why;
        const auto in = dn::partInput(s.doc, s.run.prompt(), id, -1, s.listedEdge(id, P(5, 0, 5)), why);
        CHECK(in.has_value());
        if (in) s.run.input(*in);
        s.type({"Radius=2"});
        CHECK(s.run.active());
        s.type({""});
        CHECK(!s.run.active() && s.brep(id)->m_F.Count() == 7);
    }
}
