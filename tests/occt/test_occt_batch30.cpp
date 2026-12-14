// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 30C (docs/commands/ai_native_schema.md): FilletEdge Radius=2 Variable=Yes with edges picked before the command
// filleted with the radius remembered from the last run (the third self-test's R4); and the ends' radii typed
// (StartRadius=, EndRadius=), as an MCP client gives them. Built only with OCCT (variable radii are OCCT's).
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/SolidKernel.h"
#include "core/commands/FilletEdgeCommand.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {

double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
double filletCut(double r) { return r * r * (1 - ON_PI / 4); }

bool hasVertex(const ON_Brep& b, const ON_3dPoint& p, double tol = 1e-4)
{
    for (int i = 0; i < b.m_V.Count(); ++i)
        if (b.m_V[i].point.DistanceTo(p) < tol) return true;
    return false;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::occt::installEdgeRounding();
        dn::setSolidKernel(dn::SolidKernel::Auto);
        dn::FilletEdgeCommand::setBackground(false);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    ~Session()
    {
        if (run.active()) run.input(dn::Input::escape());
        dn::FilletEdgeCommand::resetOptions();
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId box() { return doc.add(*occt_shapes::box(0, 0, 0, 10, 10, 10)); }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    int edge(dn::ObjectId id, const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(id);
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).DistanceTo(mid) < 1e-6) return i;
        return -1;
    }
};

}  // namespace

// The remembered radius (4) must not be used when Radius=2 comes before Variable=Yes and the edges were picked first
// (select_parts, Ctrl+Shift).
TEST(b30_fillet_variable_takes_the_radius_given)
{
    Session s;
    // A first run leaves 4 remembered.
    const auto first = s.box();
    s.type({"FilletEdge", "Radius=4"});
    s.run.input(dn::Input::pickedEdge(first, s.edge(first, P(10, 10, 5)), ON_3dPoint::UnsetPoint));
    s.type({""});
    CHECK(!s.run.active());
    // The edge picked before, then the options as run_command gives them.
    const auto id = s.box();
    s.doc.setEdgeParts({{id, s.edge(id, P(10, 10, 5))}});
    // Card 39H3: as run_command gives them, with the name (held for the prompts); Variable=Yes: it waits for Enter.
    s.run.holdOptions({{"Radius", "2"}, {"Variable", "Yes"}});
    s.type({"FilletEdge"});
    CHECK(s.run.active());
    s.type({""});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsSolid() && b->m_F.Count() == 7);
    CHECK(hasVertex(*b, P(10, 8, 0)) && hasVertex(*b, P(10, 8, 10)));  // R2 at both ends, not R4
    CHECK(std::abs(vol(*b) - (1000 - 10 * filletCut(2))) < 1e-3);
    std::printf("  Radius=2 Variable=Yes after a run with 4: volume %.4f (R2 %.4f)\n", vol(*b), 1000 - 10 * filletCut(2));
}

// StartRadius / EndRadius: each chosen edge's start and end (list_edges' start and end), typed.
TEST(b30_fillet_variable_start_end_radius)
{
    Session s;
    const auto id = s.box();
    const int e = s.edge(id, P(10, 10, 5));
    const ON_BrepEdge& edge = s.brep(id)->m_E[e];
    const ON_3dPoint start = edge.PointAtStart(), end = edge.PointAtEnd();
    s.type({"FilletEdge", "Radius=1", "Variable=Yes"});
    s.run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
    bool offered = false;
    for (const auto& o : s.run.prompt().options) offered = offered || o.name == "StartRadius";
    CHECK(offered && s.run.prompt().text.find("StartRadius=r") != std::string::npos);
    s.type({"StartRadius=2", "EndRadius=6", ""});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && b->m_F.Count() == 7);
    // R2 where the edge starts, R6 where it ends (on the box's top or bottom: z of the end).
    CHECK(hasVertex(*b, P(10, 8, start.z)) && hasVertex(*b, P(8, 10, start.z)));
    CHECK(hasVertex(*b, P(10, 4, end.z)) && hasVertex(*b, P(4, 10, end.z)));
    const double v = vol(*b);
    CHECK(v < 1000 - 10 * filletCut(2) && v > 1000 - 10 * filletCut(6));
    // Without edges they are not offered, and a bad value says so.
    Session t;
    t.type({"FilletEdge", "Variable=Yes"});
    t.said.clear();
    t.type({"StartRadius=2"});
    CHECK(t.run.active());
    const auto id2 = t.box();
    t.run.input(dn::Input::pickedEdge(id2, t.edge(id2, P(10, 10, 5)), ON_3dPoint::UnsetPoint));
    t.said.clear();
    t.type({"EndRadius=-1"});
    CHECK(t.said.find("EndRadius=<radius>") != std::string::npos);
}
