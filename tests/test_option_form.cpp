// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 27B (docs/commands/mcp_ai_modeling.md): options written Name=Value for every command, options typed with the
// name kept for a later prompt or given before a command that runs at once, Enter on a solid's height prompt, new
// curves left selected, ExtrudeSubD on every edge of a flat SubD and InsertEdge on picked edges.
//
// Options are remembered for the whole run, so each test sets the ones it relies on and puts back the ones it changed.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SubDNet.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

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
    // One line played as run_command plays it; true when it ran to its end.
    bool line(const std::string& text)
    {
        player.play(dn::commandFileLines(text), "test");
        if (std::getenv("DN_DEBUG_OPT")) {
            for (const auto& l : run.recentLog()) std::printf("    log: %s\n", l.c_str());
            for (const auto& m : said) std::printf("    said: %s\n", m.c_str());
        }
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidSomething(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
    const dn::Object& last() const { return doc.objects().back(); }
    void selectAll()
    {
        doc.clearSelection();
        for (const auto& o : doc.objects()) doc.select(o.id);
    }
};

const ON_Brep* brepOf(const dn::Object& o) { return ON_Brep::Cast(o.geometry.get()); }

double heightOf(const dn::Object& o)
{
    const ON_BoundingBox b = o.geometry->BoundingBox();
    return b.m_max.z - b.m_min.z;
}

size_t subdFaces(const dn::Object& o)
{
    const auto* s = ON_SubD::Cast(o.geometry.get());
    return s ? dn::subdNet(*s).faces.size() : 0;
}

}  // namespace

TEST(option_form_assignment_is_recognised)
{
    using R = dn::CommandRunner;
    using NV = std::pair<std::string, std::string>;
    CHECK(R::optionAssignment("Solid=Yes") == NV("Solid", "Yes"));
    CHECK(R::optionAssignment("num_sides2=6") == NV("num_sides2", "6"));
    CHECK(!R::optionAssignment("Solid"));
    CHECK(!R::optionAssignment("=Yes"));
    CHECK(!R::optionAssignment("Solid="));
    CHECK(!R::optionAssignment("10,0,0"));
    CHECK(!R::optionAssignment("2Point=Yes"));  // a name starts with a letter
}

// Row 5 and row 9: Circle leaves the circle selected; ExtrudeCrv Solid=Yes 10 twice gives two solids, whatever Solid was.
// Row 7: the old form (the name alone) still flips it.
TEST(option_form_extrudecrv_solid_twice)
{
    Session s;
    CHECK(s.line("Circle 0,0,0 5"));
    CHECK(s.doc.selected().size() == 1);
    CHECK(s.line("ExtrudeCrv Solid=Yes 10"));
    const auto* first = brepOf(s.last());
    CHECK(first && first->IsSolid());
    CHECK(s.line("Circle 20,0,0 5"));
    CHECK(s.line("ExtrudeCrv Solid=Yes 10"));
    const auto* second = brepOf(s.last());
    CHECK(second && second->IsSolid());
    // Without it an open tube (Solid starts No each run); the name alone flips it, the old form.
    CHECK(s.line("Circle 40,0,0 5"));
    CHECK(s.line("ExtrudeCrv 10"));
    const auto* open = brepOf(s.last());
    CHECK(open && !open->IsSolid());
    CHECK(s.line("Circle 60,0,0 5"));
    CHECK(s.line("ExtrudeCrv Solid 10"));
    const auto* flipped = brepOf(s.last());
    CHECK(flipped && flipped->IsSolid());
    // Solid=No when it is No already changes nothing: open.
    CHECK(s.line("Circle 80,0,0 5"));
    CHECK(s.line("ExtrudeCrv Solid=no 10"));
    const auto* stillOpen = brepOf(s.last());
    CHECK(stillOpen && !stillOpen->IsSolid());
    CHECK(!s.saidSomething("Unknown input"));
}

// A Name=Value typed at the prompt itself (not with the name), as send_input gives it.
TEST(option_form_typed_at_the_prompt)
{
    Session s;
    CHECK(s.line("Circle 0,0,0 5"));
    s.run.start("ExtrudeCrv");
    CHECK(s.run.active());
    s.run.typed("solid=Yes");  // the name in any case
    CHECK(s.run.promptLine().find("Solid=Yes") != std::string::npos);
    s.run.typed("Solid=Yes");  // again: stays Yes
    CHECK(s.run.promptLine().find("Solid=Yes") != std::string::npos);
    s.run.typed("Solid=No");
    CHECK(s.run.promptLine().find("Solid=No") != std::string::npos);
    s.run.typed("10");
    CHECK(!s.run.active());
    const auto* b = brepOf(s.last());
    CHECK(b && !b->IsSolid());
}

// A number option: Polygon NumSides=6 (and the old NumSides 6). A list option: BoundingBox Output=Curves.
TEST(option_form_number_and_list_options)
{
    Session s;
    CHECK(s.line("Polygon NumSides=6 0,0,0 5,0,0"));
    const auto* pl = ON_PolylineCurve::Cast(s.last().geometry.get());
    CHECK(pl && pl->PointCount() == 7);
    CHECK(s.line("Polygon NumSides 4 20,0,0 25,0,0"));
    pl = ON_PolylineCurve::Cast(s.last().geometry.get());
    CHECK(pl && pl->PointCount() == 5);
    CHECK(s.line("Polygon NumSides=5 40,0,0 45,0,0"));  // put back the first default
    // BoundingBox with the sphere selected runs at once, with the options typed with its name.
    Session b;
    CHECK(b.line("Sphere 0,0,0 5"));
    b.selectAll();
    CHECK(b.line("BoundingBox Output=Curves"));
    CHECK(b.doc.objects().size() > 2);  // curves, not one box
    CHECK(ON_Curve::Cast(b.last().geometry.get()) != nullptr);
    b.doc.clearSelection();
    b.doc.select(b.doc.objects().front().id);  // the sphere
    const size_t before = b.doc.objects().size();
    CHECK(b.line("BoundingBox Output=Solid"));
    CHECK(b.doc.objects().size() == before + 1);
    CHECK(brepOf(b.last()) && brepOf(b.last())->IsSolid());
}

// Row 6: Copy InPlace=Yes copies in place at once (an option of the "copy from" prompt, typed with the name).
TEST(option_form_copy_in_place)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    const dn::ObjectId box = s.last().id;
    s.doc.clearSelection();
    s.doc.select(box);
    CHECK(s.line("Copy InPlace=Yes"));
    CHECK(s.doc.objects().size() == 2);
    const ON_BoundingBox a = s.doc.objects()[0].geometry->BoundingBox(), c = s.doc.objects()[1].geometry->BoundingBox();
    CHECK(a.m_min.DistanceTo(c.m_min) < 1e-9 && a.m_max.DistanceTo(c.m_max) < 1e-9);
    CHECK(s.doc.selected().size() == 1 && s.doc.selected()[0] != box);  // the copy is selected
    // Typed at the prompt too.
    s.doc.clearSelection();
    s.doc.select(box);
    s.run.start("Copy");
    s.run.typed("InPlace");
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 3);
}

// Rotate Copy=Yes: the copy option of a later prompt given with the name; the original stays.
TEST(option_form_rotate_copy)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,2,0 2"));
    s.selectAll();
    CHECK(s.line("Rotate Copy=Yes 0,0,0 90 Enter"));
    CHECK(s.doc.objects().size() == 2);
    const ON_BoundingBox turned = s.last().geometry->BoundingBox();
    CHECK(std::abs(turned.m_max.y - 10) < 1e-6);
    // Copy is remembered: put it back for the other tests.
    s.selectAll();
    s.doc.clearSelection();
    s.doc.select(s.doc.objects().front().id);
    CHECK(s.line("Rotate Copy=No 0,0,0 0.001"));
    CHECK(s.doc.objects().size() == 2);
}

// An option no prompt offers is reported when the command ends; a held option is given at the first prompt offering it.
TEST(option_form_unused_option_reported)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    s.selectAll();
    CHECK(s.line("Move Bogus=Yes 0,0,0 1,0,0"));
    CHECK(s.saidSomething("option Bogus=Yes was not used"));
    CHECK(s.run.heldOptions().empty());
    // Typed mid-command at a prompt that does not offer it: kept, then given (Copy's "copy from" prompt offers InPlace).
    s.doc.clearSelection();
    s.run.start("Copy");
    s.run.typed("InPlace=Yes");  // the selection prompt has no options
    CHECK(s.run.active());
    CHECK(s.run.heldOptions().size() == 1);
    s.doc.select(s.doc.objects().front().id);
    s.run.typed("");  // Enter: the selection is taken, the next prompt offers InPlace
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 2);
}

// Commands that run at once on a ready selection take the options typed with their name first.
TEST(option_form_run_at_once_commands)
{
    Session s;
    CHECK(s.line("Line 0,0,0 10,0,10"));
    s.selectAll();
    CHECK(s.line("ProjectToCPlane DeleteInput=No"));
    CHECK(s.doc.objects().size() == 2);  // the original kept, a flat copy added
    CHECK(s.line("Line 0,0,0 10,0,10"));
    s.doc.clearSelection();
    s.doc.select(s.last().id);
    const size_t before = s.doc.objects().size();
    CHECK(s.line("ProjectToCPlane DeleteInput=Yes"));  // and back (it is remembered)
    CHECK(s.doc.objects().size() == before);
    // Without options it still runs at once.
    CHECK(s.line("Line 0,0,0 10,0,10"));
    s.doc.clearSelection();
    s.doc.select(s.last().id);
    CHECK(s.line("ProjectToCPlane"));
    CHECK(std::abs(heightOf(s.last())) < 1e-9);

    // ToSubD DeleteInput=No keeps the mesh; DeleteInput=Yes (put back) replaces it.
    Session t;
    CHECK(t.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 5"));
    t.selectAll();
    CHECK(t.line("ToSubD DeleteInput=No"));
    CHECK(t.doc.objects().size() == 2);
    CHECK(ON_SubD::Cast(t.last().geometry.get()) != nullptr);
    CHECK(t.line("MeshBox 20,0,0 30,10,0 5"));
    t.doc.clearSelection();
    t.doc.select(t.last().id);
    CHECK(t.line("ToSubD DeleteInput=Yes"));
    CHECK(t.doc.objects().size() == 3);

    // SelSubDEdges Type=Boundary on a closed SubD: no open edges, nothing picked.
    Session d;
    CHECK(d.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10"));
    d.selectAll();
    CHECK(d.line("SelSubDEdges Type=Boundary"));
    CHECK(d.doc.subdParts().empty());
    d.selectAll();
    CHECK(d.line("SelSubDEdges Type=All"));
    CHECK(d.doc.subdParts().size() == 48);
}

// Rows 8: Enter on the height prompt takes the last height; the first time the width (Box) or diameter; Escape cancels.
TEST(option_form_height_enter)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 7"));
    CHECK(s.line("Box 20,0,0 30,10,0 Enter"));
    CHECK(std::abs(heightOf(s.last()) - 7) < 1e-9);
    CHECK(s.line("Cylinder 0,30,0 5 6"));
    CHECK(s.line("Cylinder 20,30,0 5 Enter"));
    CHECK(std::abs(heightOf(s.last()) - 6) < 1e-9);
    CHECK(s.line("Cone 0,60,0 5 4"));
    CHECK(s.line("Cone 20,60,0 5 Enter"));
    CHECK(std::abs(heightOf(s.last()) - 4) < 1e-9);
    CHECK(s.line("Tube 0,90,0 5 4 3"));
    CHECK(s.line("Tube 20,90,0 5 4 Enter"));
    CHECK(std::abs(heightOf(s.last()) - 3) < 1e-9);
    CHECK(s.line("Pyramid NumSides=4 0,120,0 5,120,0 9"));
    CHECK(s.line("Pyramid 20,120,0 25,120,0 Enter"));
    CHECK(std::abs(heightOf(s.last()) - 9) < 1e-9);
    // Escape still cancels.
    const size_t n = s.doc.objects().size();
    s.run.start("Cylinder");
    s.run.typed("50,0,0");
    s.run.typed("5");
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == n);
}

// Row 9: the curves drawn are left selected, like Box.
TEST(option_form_new_curves_selected)
{
    Session s;
    for (const char* line : {"Circle 0,0,0 5", "Arc 0,0,0 5,0,0 90", "Ellipse 0,0,0 10,0,0 0,5,0", "Rectangle 0,0,0 10,5,0",
                             "Polygon 0,0,0 5,0,0"}) {
        CHECK(s.line(line));
        CHECK(s.doc.selected().size() == 1 && s.doc.selected()[0] == s.last().id);
    }
}

// ExtrudeSubD with every edge of a flat SubD picked (SelSubDEdges): only the outer edges go out, the result is valid.
TEST(option_form_extrudesubd_skips_inner_edges)
{
    Session s;
    CHECK(s.line("MeshPlane XFaces=2 YFaces=2 0,0,0 10,10,0"));
    s.selectAll();
    CHECK(s.line("ToSubD"));
    CHECK(ON_SubD::Cast(s.last().geometry.get()) != nullptr);
    CHECK(subdFaces(s.last()) == 4);
    s.selectAll();
    CHECK(s.line("SelSubDEdges Type=All"));
    CHECK(s.doc.subdParts().size() == 12);
    CHECK(s.line("ExtrudeSubD 2"));
    const auto* sd = ON_SubD::Cast(s.last().geometry.get());
    CHECK(sd && sd->IsValid());
    CHECK(subdFaces(s.last()) == 4 + 8);  // a strip on each of the 8 outer edges
    CHECK(!s.saidSomething("not valid"));
}

// InsertEdge on SubD edges picked before it starts: each cut across at its middle, at once.
TEST(option_form_insertedge_picked_edges)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10"));
    const dn::ObjectId id = s.last().id;
    CHECK(subdFaces(s.last()) == 24);
    const auto* sd = ON_SubD::Cast(s.last().geometry.get());
    unsigned edge = 0;
    ON_SubDEdgeIterator it(*sd);
    for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge())
        if (e->m_face_count == 2) {
            edge = e->m_id;
            break;
        }
    s.doc.clearSelection();
    s.doc.setSubDParts({{id, dn::SubDPartEdge, edge}});
    CHECK(s.line("InsertEdge"));
    CHECK(subdFaces(*s.doc.find(id)) == 24 + 8);  // a ring round the box: 8 faces cut in two
    // The click form still works.
    s.doc.setSubDParts({});
    s.run.start("InsertEdge");
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
}
