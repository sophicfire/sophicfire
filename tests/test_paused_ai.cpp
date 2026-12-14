// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card PAUSEAI: domains paused for AI clients (core/PausedDomains.h,
// data/mcp/paused_domains.json). The file lists every paused command (each one a command Sophicfire has), tool, check
// item, style kind, intent and reference_image op, guide topic, node kind and asset kind; the generic ones (CrvSeam,
// SrfSeam, curve.seam, pattern.library ...) are not caught; the refusal names the command and what to do instead; the
// lines of a run_command or a batch are read for one; the guide neither lists nor serves a paused topic; the runner's
// start guard refuses a command before it starts, and a runner without one (the user's own) starts every command.
// The window's and the bridge's paths are tested live: tests/mcp/test_paused_ai_live.py.
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ModelingGuide.h"
#include "core/PausedDomains.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace pz = dn::paused;

namespace {
std::string slurp(const std::string& rel)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/" + rel, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}  // namespace

TEST(paused_ai_1_the_file)
{
    // Three domains, each with its reason and what to do instead.
    std::set<std::string> ids;
    for (const pz::Domain& d : pz::domains()) {
        ids.insert(d.id);
        CHECK(!d.why.empty() && !d.instead.empty());
    }
    CHECK(ids == (std::set<std::string>{"vehicles", "clothing", "shoes"}));
    // Every command the card names, by name and by registry id, in any case and as typed (-_Vehicle).
    for (const char* c : {"Vehicle", "VehiclePart", "VehicleStyle", "VehicleDesign", "Pattern", "Seam", "PatternSegment", "ArrangePieces",
                          "PatternView", "ClothSim", "ClothBake", "ClothStretchMap", "PatternsOut", "Mannequin", "Fabric"})
        CHECK(pz::commandPaused(c));
    CHECK(pz::commandDomain("vehicle")->id == "vehicles");
    CHECK(pz::commandDomain("_-ClothSim")->id == "clothing");
    CHECK(pz::commandDomain("tools.vehicle_part")->id == "vehicles");
    CHECK(pz::commandName("!_vehiclestyle") == "VehicleStyle");
    // Each command item has its registry id and a reason, and that id is the registry's for that name.
    const std::string registry = slurp("registry/commands.json");
    for (const pz::Domain& d : pz::domains())
        for (const pz::Item& i : d.commands) {
            CHECK(!i.id.empty() && !i.why.empty());
            CHECK(has(registry, "\"id\": \"" + i.id + "\",\n   \"name\": \"" + i.name + "\""));
        }
    // The generic commands stay: seams of curves and surfaces, patterns of other kinds.
    for (const char* c : {"CrvSeam", "SrfSeam", "Box", "Sweep1", "SubDFromMesh", "ArrayCrv", "TraceryPattern", "SeamPlane", ""}) CHECK(!pz::commandPaused(c));
    // Shoes: no command on main (they wait on a paused branch); nothing named for footwear is a command here.
    for (const pz::Domain& d : pz::domains())
        if (d.id == "shoes") CHECK(d.commands.empty() && d.nodeKinds.empty());
}

TEST(paused_ai_2_tools_items_kinds)
{
    CHECK(pz::toolDomain("cloth") && pz::toolDomain("Cloth"));
    for (const char* t : {"run_command", "check", "nodes", "intent", "assets", "get_guide"}) CHECK(!pz::toolDomain(t));
    for (const char* i : {"vehicle_package", "vehicle_surface", "vehicle_anatomy"}) CHECK(pz::checkItemDomain(i));
    for (const char* i : {"style_fit", "base_surface", "curved", "mesh_health", "valid"}) CHECK(!pz::checkItemDomain(i));
    CHECK(pz::styleKindDomain("vehicle") && !pz::styleKindDomain("form") && !pz::styleKindDomain("arch") && !pz::styleKindDomain("jewelry"));
    CHECK(pz::intentOpDomain("vehicle") && !pz::intentOpDomain("jewelry") && !pz::intentOpDomain("fillet"));
    CHECK(pz::referenceImageOpDomain("vehicle") && !pz::referenceImageOpDomain("form_style") && !pz::referenceImageOpDomain("style"));
    CHECK(pz::guideTopicDomain("vehicles") && pz::guideTopicDomain("cloth") && !pz::guideTopicDomain("base_surface") && !pz::guideTopicDomain("surfaces"));
    CHECK(pz::assetKindDomain("pattern") && !pz::assetKindDomain("material") && !pz::assetKindDomain("style"));
}

TEST(paused_ai_3_node_kinds)
{
    // The card's kinds and every kind under the listed prefixes; command nodes of paused commands; nothing else.
    for (const char* k : {"vehicle.package", "vehicle.wheel", "cloth.pattern", "cloth.mesh", "cloth.goals", "cloth.collide", "garment.body",
                          "cmd:tools.vehicle", "cmd:tools.cloth_sim", "cmd:view.pattern_view"})
        CHECK(pz::nodeKindDomain(k));
    for (const char* k : {"pattern.library", "curve.seam", "crv.circle", "cmd:tools.box", "vehicle", "clothes.thing", "", "cmd:"}) CHECK(!pz::nodeKindDomain(k));
    // Every kind the node library has in the Vehicle and Garment categories, and every cloth.* kind, is paused; the
    // kinds called Pattern in other categories are not.
    int vehicle = 0, cloth = 0, garment = 0;
    for (const auto& k : dn::nodes::nodeKinds()) {
        if (k.category == "Vehicle") { ++vehicle; CHECK(pz::nodeKindDomain(k.key)); }
        if (k.category == "Garment") { ++garment; CHECK(pz::nodeKindDomain(k.key)); }
        if (k.key.rfind("cloth.", 0) == 0) { ++cloth; CHECK(pz::nodeKindDomain(k.key)); }
        if (k.key.rfind("pattern.", 0) == 0 || k.key.rfind("jewel", 0) == 0) CHECK(!pz::nodeKindDomain(k.key));
    }
    CHECK(vehicle >= 2 && cloth == 4 && garment >= 1);
}

TEST(paused_ai_4_messages_and_lines)
{
    const std::string m = pz::commandMessage("vehicle");
    CHECK(m == "Vehicle is paused for AI clients (vehicles are not ready yet); build a base surface with the base-surface method instead "
               "(get_guide topic=base_surface)");
    CHECK(has(pz::commandMessage("ClothSim"), "ClothSim is paused for AI clients (clothing is not ready yet)"));
    CHECK(pz::commandMessage("CrvSeam").empty());
    // run_command's text and a batch's lines: one command a line, the first word its name; comments skipped.
    CHECK(pz::firstPausedCommandIn("Box 0,0,0 10,10,0 5\n_Pattern\nCircle 0,0,0 3") == "Pattern");
    CHECK(pz::firstPausedCommandIn("  -vehicle Type=sedan") == "Vehicle");
    CHECK(pz::firstPausedCommandIn("CrvSeam\nSrfSeam\n; Vehicle in a comment\n# ClothSim too") == "");
    CHECK(pz::firstPausedCommandIn("Box 0,0,0 1,1,0 1 Seam") == "");  // a word later in a line is not a command
    CHECK(pz::firstPausedCommandIn("") == "");
}

TEST(paused_ai_5_guide_hides_paused_topics)
{
    const std::string list = dn::guideTopicList();
    CHECK(!has(list, "- vehicles: ") && !has(list, "- cloth: "));
    CHECK(has(list, "- base_surface: ") && has(list, "- surfaces: ") && has(list, "- jewelry: "));
    const auto v = dn::guideText("vehicles");
    CHECK(v && has(*v, "paused for AI clients") && has(*v, "topic=base_surface") && !has(*v, "## Steps"));
    const auto c = dn::guideText("cloth");
    CHECK(c && has(*c, "paused for AI clients") && !has(*c, "op=add_panel"));
    CHECK(dn::guideText("base_surface") && !has(*dn::guideText("base_surface"), "paused"));
    // The topics are still in the guide itself (their examples keep running in the guide tests).
    CHECK(dn::findGuideTopic("vehicles") && dn::findGuideTopic("cloth"));
}

TEST(paused_ai_6_unpaused_by_the_file)
{
    // One place decides: a file without the vehicles domain un-pauses all of it, the rest as before.
    pz::setForTest(R"({"domains": [{"id": "clothing", "why": "w", "instead": "do x", "commands": [{"name": "ClothSim", "id": "tools.cloth_sim"}],
                       "tools": ["cloth"], "guide_topics": ["cloth"], "node_kinds": ["cloth.*"]}]})");
    CHECK(!pz::commandPaused("Vehicle") && !pz::nodeKindDomain("vehicle.package") && !pz::guideTopicDomain("vehicles"));
    CHECK(pz::commandPaused("ClothSim") && pz::toolDomain("cloth") && pz::nodeKindDomain("cloth.mesh"));
    CHECK(pz::commandMessage("clothsim") == "ClothSim is paused for AI clients (w); do x");
    CHECK(has(dn::guideTopicList(), "- vehicles: ") && !has(dn::guideTopicList(), "- cloth: "));
    pz::setForTest("{}");
    CHECK(pz::domains().empty() && !pz::commandPaused("ClothSim") && has(dn::guideTopicList(), "- cloth: "));
    pz::setForTest("");  // the built-in file again
    CHECK(pz::commandPaused("Vehicle") && pz::domains().size() == 3);
}

TEST(paused_ai_7_runner_start_guard)
{
    // The window's guard (an AI client working it) refuses before the command starts, said on the command line; a
    // running command is left as it was. Without a guard (the user's own runner) every command starts.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    CHECK(run.start("Vehicle"));
    CHECK(!has(said, "paused"));
    if (run.active()) run.input(dn::Input::escape());
    CHECK(!run.active());
    run.setStartGuard([](const std::string& name) { return pz::commandMessage(name); });
    CHECK(run.start("Line"));  // a command not paused starts, and keeps running
    CHECK(run.active() && run.runningName() == "Line");
    said.clear();
    CHECK(!run.start("ClothSim"));
    CHECK(run.active() && run.runningName() == "Line");  // the refusal did not cancel Line
    CHECK(has(said, "ClothSim is paused for AI clients"));
    run.input(dn::Input::escape());
    const size_t objects = doc.objects().size();
    CHECK(!run.start("vehicle"));
    CHECK(!run.active() && doc.objects().size() == objects);
    CHECK(run.start("CrvSeam"));  // not refused
    CHECK(!has(said, "CrvSeam is paused"));
    if (run.active()) run.input(dn::Input::escape());
    run.setStartGuard({});
    said.clear();
    CHECK(run.start("Vehicle"));  // the guard gone (the user's own work): Vehicle starts again
    CHECK(!has(said, "paused"));
    if (run.active()) run.input(dn::Input::escape());
}
