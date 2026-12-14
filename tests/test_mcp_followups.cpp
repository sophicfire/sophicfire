// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 28A (docs/commands/mcp_ai_followups.md, section 4 rows 1-7): what the MCP side gives a command in place of the
// screen, and how it finds and bakes. Objects by id for a waiting command (Sweep1's rail and cross-sections, ArrayCrv's
// path from either end, refusals); find_commands by words; one output of a node baked; the face a click turns a view
// to; the last command's name (Enter with nothing waiting tells it).
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandGuides.h"
#include "core/CommandRunner.h"
#include "core/CommandSearch.h"
#include "core/Document.h"
#include "core/PartsByIndex.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    // object= as the window does it: an input given, or the object selected.
    bool give(dn::ObjectId id, const std::string& end = {})
    {
        const dn::ObjectGiven g = dn::objectInput(doc, run.prompt(), id, end);
        if (!g.why.empty()) {
            said = g.why;
            return false;
        }
        if (g.select) doc.select(id, true);
        else run.input(*g.input);
        return true;
    }
    std::vector<ON_3dPoint> points() const
    {
        std::vector<ON_3dPoint> out;
        for (const auto& o : doc.objects())
            if (const auto* p = ON_Point::Cast(o.geometry.get())) out.push_back(p->point);
        return out;
    }
};

bool has(const std::vector<ON_3dPoint>& pts, const ON_3dPoint& p)
{
    return std::any_of(pts.begin(), pts.end(), [&](const ON_3dPoint& q) { return q.DistanceTo(p) < 1e-6; });
}

std::unique_ptr<ON_Brep> box(double x, double y, double z)
{
    const ON_3dPoint c[8] = {P(0, 0, 0), P(x, 0, 0), P(x, y, 0), P(0, y, 0), P(0, 0, z), P(x, 0, z), P(x, y, z), P(0, y, z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// ArrayCrv of a point at `at` along the line 0,0 - 40,0 with 3 items, the path given by id from `end`.
std::vector<ON_3dPoint> arrayFrom(const std::string& end, const ON_3dPoint& at)
{
    Session s;
    const auto point = s.doc.add(ON_Point(at));
    const auto path = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    s.doc.setSelection({point});
    s.run.typed("ArrayCrv");
    CHECK(s.run.active() && s.run.prompt().pickCurve);
    CHECK(s.give(path, end));
    s.run.typed("Items");
    s.run.typed("3");
    if (s.run.active()) s.run.typed("");  // 28B makes the count finish it at once
    CHECK(!s.run.active());
    return s.points();
}

}  // namespace

// Row 2: the path by id from its start or its end, as a click near that end.
TEST(mcp28a_object_arraycrv_ends)
{
    const auto fromStart = arrayFrom("start", P(0, 0));
    CHECK(fromStart.size() == 3 && has(fromStart, P(20, 0)) && has(fromStart, P(40, 0)));
    const auto fromEnd = arrayFrom("end", P(40, 0));
    CHECK(fromEnd.size() == 3 && has(fromEnd, P(20, 0)) && has(fromEnd, P(0, 0)));
}

// Row 1: Sweep1's rail by id, then its cross-section by id (selected, as a click), Enter: a surface.
TEST(mcp28a_object_sweep1)
{
    Session s;
    const auto rail = s.doc.add(ON_LineCurve(P(0, 0, 0), P(0, 30, 0)));
    ON_Circle circle(ON_Plane(P(0, 0, 0), ON_3dVector(0, 1, 0)), 3);
    const auto profile = s.doc.add(ON_ArcCurve(circle));
    s.run.typed("Sweep1");
    CHECK(s.run.active() && s.run.prompt().pickCurve);
    CHECK(s.give(rail));
    CHECK(s.run.active() && s.run.prompt().selectObjects);
    CHECK(s.give(profile) && s.doc.isSelected(profile));
    s.run.typed("");  // the cross-sections are given
    for (int i = 0; i < 3 && s.run.active(); ++i) s.run.typed("");  // accept the options
    CHECK(!s.run.active());
    int breps = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) ++breps;
    CHECK(breps == 1);
}

// What object= refuses, changing nothing, and says why.
TEST(mcp28a_object_refusals)
{
    Session s;
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto solid = s.doc.add(*box(10, 10, 5));
    const dn::Prompt none;  // a point is asked for
    CHECK(dn::objectInput(s.doc, none, line, "").why.find("not asking for an object") != std::string::npos);
    dn::Prompt curve;
    curve.pickCurve = true;
    CHECK(dn::objectInput(s.doc, curve, 999, "").why.find("No object with id 999") != std::string::npos);
    CHECK(dn::objectInput(s.doc, curve, solid, "").why.find("asks for a curve") != std::string::npos);
    CHECK(dn::objectInput(s.doc, curve, solid, "start").why.find("\"end\" is for curves") != std::string::npos);
    CHECK(dn::objectInput(s.doc, curve, line, "middle").why.find("\"start\" or \"end\"") != std::string::npos);
    const auto mid = dn::objectInput(s.doc, curve, line, "");
    CHECK(mid.input && mid.input->kind == dn::Input::Kind::Curve && mid.input->point.DistanceTo(P(5, 0)) < 1e-6);
    dn::Prompt faces;
    faces.pickFaces = true;
    CHECK(dn::objectInput(s.doc, faces, solid, "").why.find("part={") != std::string::npos);
    dn::Prompt curves;
    curves.selectObjects = true;
    curves.selectKinds = dn::SelectCurves;
    CHECK(dn::objectInput(s.doc, curves, solid, "").why.find("does not take") != std::string::npos);
    const auto taken = dn::objectInput(s.doc, curves, line, "end");
    CHECK(taken.select && !taken.note.empty());
    CHECK(s.doc.selected().empty());  // objectInput itself changes nothing
}

// Row 4: find_commands by words, best first, among the guides' commands and a few without a guide.
TEST(mcp28a_find_commands_words)
{
    std::vector<dn::CommandSearchEntry> entries;
    for (const dn::CommandGuide& g : dn::commandGuides()) entries.push_back({g.name, "", "", "", g.what, true, true});
    if (!dn::findCommandGuide("Array")) entries.push_back({"Array", "transform.array", "Rectangular", "Transform Array", "", false, true});
    entries.push_back({"ArraySrf", "transform.array_srf", "Along Surface", "Transform Array", "", false, true});
    auto top = [&](const std::string& q, size_t n) {
        std::vector<std::string> names;
        for (size_t i : dn::searchCommands(entries, q))
            if (names.size() < n) names.push_back(entries[i].name);
        return names;
    };
    auto in = [](const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); };
    const auto arrays = top("array along a direction", 3);
    CHECK(in(arrays, "ArrayLinear") && in(arrays, "ArrayCrv"));
    std::printf("  'array along a direction': %s, %s, %s\n", arrays.size() > 0 ? arrays[0].c_str() : "-",
                arrays.size() > 1 ? arrays[1].c_str() : "-", arrays.size() > 2 ? arrays[2].c_str() : "-");
    const auto fillet = top("fillet edge", 3);
    std::printf("  'fillet edge': %s, %s, %s\n", fillet.size() > 0 ? fillet[0].c_str() : "-", fillet.size() > 1 ? fillet[1].c_str() : "-",
                fillet.size() > 2 ? fillet[2].c_str() : "-");
    CHECK(!fillet.empty() && fillet[0] == "FilletEdge");
    CHECK(top("sphere", 1) == std::vector<std::string>{"Sphere"});
    CHECK(top("xyzzy plugh", 5).empty());
    CHECK(dn::searchWords("the curves of a box") == (std::vector<std::string>{"curve", "box"}));
    CHECK(dn::searchWords("a") == std::vector<std::string>{"a"});  // nothing but small words: kept
    CHECK(dn::searchCommands(entries, "").size() == entries.size());
}

// Row 5: a Square Grid baked with out=Cells gives only the cells; counts per output; a wrong name refused.
TEST(mcp28a_bake_one_output)
{
    using namespace dn::nodes;
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    ctx.model = &model;
    const NodeId grid = g.add("grid.square");
    CHECK(grid != 0);
    g.setValue(grid, "Extent X", {Value::integer(2)});
    g.setValue(grid, "Extent Y", {Value::integer(3)});
    ev.runAll(ctx);
    const auto counts = bakeCounts(g, {grid}, "cells");
    CHECK(counts.size() == 2 && counts[0].output == "Cells" && counts[0].count == 6 && counts[0].baked);
    CHECK(counts.size() == 2 && counts[1].output == "Points" && counts[1].count > 0 && !counts[1].baked);
    CHECK(checkBakeOutput(g, {grid}, "Cell").find("its outputs: Cells, Points") != std::string::npos);
    CHECK(checkBakeOutput(g, {grid}, "CELLS").empty());
    const auto ids = bake(g, {grid}, model, "Cells");
    CHECK(ids.size() == 6);
    for (const auto& o : model.objects()) CHECK(ON_Curve::Cast(o.geometry.get()) != nullptr);
    CHECK(model.undo() && model.objects().empty());
    CHECK(bake(g, {grid}, model).size() == size_t(6 + counts[1].count));  // no out: every output, as before
}

// Row 3: the faces a click lands on, to turn a view to look at them from outside.
TEST(mcp28a_click_face_normal)
{
    dn::Document doc;
    doc.add(*box(10, 10, 5));
    const auto top = dn::solidFaceNormalsAt(doc, P(5, 5, 5), 1e-3);
    CHECK(top.size() == 1 && top[0].z > 0.999);
    const auto side = dn::solidFaceNormalsAt(doc, P(0, 5, 2), 1e-3);
    CHECK(side.size() == 1 && side[0].x < -0.999);
    CHECK(dn::solidFaceNormalsAt(doc, P(5, 0, 5), 1e-3).size() == 2);  // on an edge: both faces
    CHECK(dn::solidFaceNormalsAt(doc, P(5, 5, 2), 1e-3).empty());       // inside, on no face
    CHECK(dn::solidFaceNormalsAt(doc, P(50, 5, 5), 1e-3).empty());
}

// Row 7: the command Enter would repeat is known by name (the MCP answer names it instead of running it).
TEST(mcp28a_last_command_name)
{
    Session s;
    CHECK(s.run.lastName().empty());
    s.run.typed("Line");
    s.run.typed("0,0,0");
    s.run.typed("10,0,0");
    CHECK(!s.run.active() && s.run.lastName() == "Line" && s.run.canRepeat());
}
