// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37B (docs/commands/batch37_plan.md): direct editing and solid sticking points from the batch 36 scoring, the
// core's side without OCCT. ExtrudeCrvTapered's DraftAngle typed with more digits than it shows is taken without an
// "Unknown input" (a_hard_14); Sweep1 does not take a curve the last command left selected for its rail unasked, and
// says which curve it took (a_fluid_07); FilletChain starts with edges picked before it, several separate chains in one
// go, blended G2 too (a_hard_12). OCCT's side: tests/occt/test_occt_batch37b.cpp; MCP: tests/mcp/test_batch37b_live.py.
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/HardSurface.h"
#include "core/Boolean.h"
#include "core/Measure.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    // A command line as the MCP's run_command plays it (words and Name=Value options).
    void line(const std::string& text)
    {
        dn::CommandFilePlayer player(run);
        player.play({{1, text}}, "test");
    }
};
std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
const ON_Brep* brepOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
// The upright edges of a box (their ends at different heights).
std::vector<int> uprightEdges(const ON_Brep& b)
{
    std::vector<int> out;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (std::abs(b.m_E[e].PointAtStart().z - b.m_E[e].PointAtEnd().z) > 1) out.push_back(e);
    return out;
}
}  // namespace

// a_hard_14: the angle typed with all its digits was used and the history said Unknown input "DraftAngle=4.2891533...".
TEST(batch37b_tapered_draft_angle_typed_with_many_digits)
{
    dn::initOpenNurbs();
    Session s;
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(0, 0), P(10000, 0), P(10000, 8000), P(0, 8000), P(0, 0)}) pl.Append(p);
    const dn::ObjectId rect = s.doc.add(ON_PolylineCurve(pl));
    s.doc.setSelection({rect});
    s.line("ExtrudeCrvTapered DraftAngle=4.289153328819018 Solid=Yes 40000");
    CHECK(!s.run.active());
    CHECK(!has(s.said, "Unknown input"));
    const ON_Brep* made = nullptr;
    for (const dn::Object& o : s.doc.objects())
        if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) made = b;
    CHECK(made && made->IsSolid());
    if (!made) return;
    // Drawn in by tan(4.2891533 deg) x 40000 = 3000 each side: the top is 4000 x 2000.
    const ON_BoundingBox bb = made->BoundingBox();
    CHECK(std::abs(bb.m_max.z - 40000) < 1);
    double topMinX = 1e9, topMaxX = -1e9;
    for (int v = 0; v < made->m_V.Count(); ++v)
        if (std::abs(made->m_V[v].point.z - 40000) < 1) topMinX = std::min(topMinX, made->m_V[v].point.x), topMaxX = std::max(topMaxX, made->m_V[v].point.x);
    CHECK(std::abs((topMaxX - topMinX) - 4000) < 1);
    // A value typed that the option cannot take is still said (DraftAngle=95: not an angle it takes).
    Session t;
    const dn::ObjectId r2 = t.doc.add(ON_PolylineCurve(pl));
    t.doc.setSelection({r2});
    t.line("ExtrudeCrvTapered DraftAngle=95 Solid=Yes 1000");
    CHECK(has(t.said, "between -89 and 89"));
    // Solid is remembered between runs: left as it was (No) for the tests after this one.
    t.run.input(dn::Input::escape());
    t.doc.setSelection({r2});
    t.line("ExtrudeCrvTapered Solid=No 10");
}

// a_fluid_07: the section arc just made and still selected was taken for the rail, the rail prompt skipped.
TEST(batch37b_sweep1_curve_left_selected_is_not_the_rail)
{
    dn::initOpenNurbs();
    Session s;
    const dn::ObjectId path = s.doc.add(ON_LineCurve(P(0, 0, 0), P(0, 10000, 0)));
    s.line("Arc 3Point -3000,0,0 0,0,200 3000,0,0");
    dn::ObjectId arc = 0;
    for (const dn::Object& o : s.doc.objects())
        if (o.id != path && ON_Curve::Cast(o.geometry.get())) arc = o.id;
    CHECK(arc != 0);
    // Moved (as when it is turned square to the path): Move leaves it selected, it is the last command's result.
    s.doc.setSelection({arc});
    s.line("Move 0,0,0 0,0,0.5");
    CHECK(s.doc.isSelected(arc) && s.doc.selectionLeftByLastCommand());
    s.said.clear();
    s.run.typed("Sweep1");
    CHECK(s.run.active());
    CHECK(has(s.run.prompt().text, "rail"));
    CHECK(has(s.said, "still selected from the last command"));
    s.run.input(dn::Input::pickedCurve(path, P(0, 0, 0)));
    CHECK(has(s.said, "Rail: curve " + std::to_string(path)));
    CHECK(s.doc.isSelected(arc));
    s.run.input(dn::Input::enter());  // the arc as the cross-section
    s.run.input(dn::Input::enter());  // make it
    CHECK(!s.run.active());
    const ON_Brep* srf = nullptr;
    for (const dn::Object& o : s.doc.objects())
        if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) srf = b;
    CHECK(srf != nullptr);
    if (srf) {
        const ON_BoundingBox bb = srf->BoundingBox();
        std::printf("    sweep box %g %g %g .. %g %g %g\n", bb.m_min.x, bb.m_min.y, bb.m_min.z, bb.m_max.x, bb.m_max.y, bb.m_max.z);
        CHECK(std::abs(bb.m_max.y - 10000) < 1 && std::abs(bb.m_max.x - 3000) < 1);
    }
    // A curve selected on purpose (select, a click) is the rail, and Sweep1 says so.
    Session t;
    const dn::ObjectId p2 = t.doc.add(ON_LineCurve(P(0, 0, 0), P(0, 10000, 0)));
    t.doc.setSelection({p2});
    t.run.typed("Sweep1");
    CHECK(has(t.said, "Rail: curve " + std::to_string(p2) + " (selected before Sweep1)"));
    CHECK(has(t.run.prompt().text, "cross-section"));
}

// a_hard_12: select_parts of a tower's four upright edges, then FilletChain Type=Blend: it waited for an edge instead.
TEST(batch37b_fillet_chain_takes_picked_edges_several_chains)
{
    dn::initOpenNurbs();
    for (const char* type : {"Fillet", "Blend"}) {
        Session s;
        const dn::ObjectId id = s.doc.add(*box(P(0, 0, 0), P(30000, 20000, 40000)));
        const ON_Brep* b = brepOf(s.doc, id);
        const std::vector<int> ups = uprightEdges(*b);
        CHECK(ups.size() == 4);
        std::vector<std::pair<dn::ObjectId, int>> parts;
        for (int e : ups) parts.push_back({id, e});
        s.doc.setEdgeParts(parts);
        const double v0 = dn::brepVolume(*b).value;
        s.line(std::string("FilletChain Radius=5000 Type=") + type);
        CHECK(!s.run.active());
        CHECK(has(s.said, "4 separate chains"));
        const ON_Brep* r = brepOf(s.doc, id);
        CHECK(r && r->IsSolid() && r->IsValid() && r->m_F.Count() >= 10);
        if (r) CHECK(dn::brepVolume(*r).value < v0 - 4 * 0.1 * 5000 * 5000 * 40000);
        std::printf("    FilletChain Type=%s on 4 picked corners: %s", type, s.said.c_str());
    }
    // Picked without options typed: it waits for Enter, saying what it will do.
    Session s;
    const dn::ObjectId id = s.doc.add(*box(P(0, 0, 0), P(30, 20, 40)));
    const std::vector<int> ups = uprightEdges(*brepOf(s.doc, id));
    s.doc.setEdgeParts({{id, ups[0]}, {id, ups[1]}});
    s.run.typed("FilletChain");
    CHECK(s.run.active() && has(s.run.prompt().text, "Press Enter") && has(s.run.prompt().text, "2 picked edges"));
    s.run.input(dn::Input::typed("Radius=2"));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && has(s.said, "2 separate chains"));
}

// a_hard_05: a bevelled tower's groove boxes running past its whole width (nicking the bevels in a 25 mm triangle): the
// second one cut "could not be joined into a closed solid", and all five cutters at once failed. Every seed of the
// cutter's face settled on the bevel's corner edge, on its border, so the 35 mm piece of curve across the bevel was
// never traced (SurfaceIntersect: seeds a little way along the curve from such a point are tried now).
TEST(batch37b_cutters_grazing_bevels)
{
    dn::initOpenNurbs();
    ON_Polyline pl;
    for (const ON_3dPoint& p : {P(1500, 0), P(16500, 0), P(18000, 1500), P(18000, 10500), P(16500, 12000), P(1500, 12000), P(0, 10500), P(0, 1500), P(1500, 0)})
        pl.Append(p);
    std::string why;
    auto tower = dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 30000), true, 0.001, why);
    CHECK(tower && tower->IsSolid());
    if (!tower) return;
    for (double x0 : {-100.0, -10.0, -50.0}) {
        std::vector<std::unique_ptr<ON_Brep>> cutters;
        cutters.push_back(box(P(6000, -10, 9000), P(12000, 1500, 21000)));
        for (double z : {2980.0, 5980.0, 23980.0, 26980.0}) cutters.push_back(box(P(x0, -10, z), P(18000 - x0, 25, z + 40)));
        // One after another.
        std::unique_ptr<ON_Brep> cur(new ON_Brep(*tower));
        bool all = true;
        for (const auto& c : cutters) {
            dn::BooleanResult r = dn::booleanSolids(*cur, *c, dn::BooleanOp::Difference, 0.001);
            if (r.breps.size() != 1) {
                all = false;
                std::printf("    x0 %g: %s\n", x0, r.error.c_str());
                break;
            }
            cur = std::move(r.breps[0]);
        }
        CHECK(all && cur->IsSolid() && cur->IsValid());
        // All at once (BooleanDifference with five cutters selected).
        std::vector<const ON_Brep*> first{tower.get()}, second;
        for (auto& c : cutters) second.push_back(c.get());
        dn::BooleanResult r = dn::booleanSets(first, second, dn::BooleanOp::Difference, 0.001);
        CHECK(r.error.empty() && r.breps.size() == 1);
        if (r.breps.size() != 1) continue;
        CHECK(r.breps[0]->IsSolid() && r.breps[0]->IsValid());
        const double v = dn::brepVolume(*r.breps[0]).value;
        CHECK(std::abs(v - 6.23694e12) < 0.003 * 6.23694e12);
    }
}
