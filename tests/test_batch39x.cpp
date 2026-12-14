// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X (docs/commands/batch39_plan.md): modeling from an image starts from what the thing is. A run by levels without
// a structure level is refused (a preview gets a hint); the structure says its kind and its symmetry, kept and read back;
// a model clearly not symmetric about the structure's plane is reported by the check.
#include <string>

#include "core/PartStructure.h"
#include "core/PlanLevels.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

dn::json::Value J(const std::string& text) { return *dn::json::parse(text); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

dn::PartBox B(long long id, double x0, double y0, double z0, double x1, double y1, double z1)
{
    dn::PartBox b;
    b.id = id;
    b.min[0] = x0, b.min[1] = y0, b.min[2] = z0, b.max[0] = x1, b.max[1] = y1, b.max[2] = z1;
    return b;
}

const char* kChair = R"({"level": "structure", "kind": "armchair", "symmetry": "x=0",
  "strategy": {"approach": "SubD box modeling", "why": "a one-piece cast frame", "steps": ["a flat SubD grid for the seat",
               "extrude the four legs from its corner faces", "extrude the two arms from its side faces and merge them at the back"]},
  "parts": [{"name": "seat", "seen": true}, {"name": "leg", "count": 4, "seen": true},
            {"name": "arm", "count": 2, "inferred": "the far arm is hidden; armchairs have two"}, {"name": "back", "seen": true}],
  "relations": [{"type": "on", "part": "seat", "on": "leg"}]})";

// A chair 560 wide (x), 500 deep (y): seat at 450, four legs, a back, and one or two arms.
dn::PartObjects chair(bool bothArms)
{
    dn::PartObjects o;
    o["seat"] = {B(1, -280, -250, 420, 280, 250, 450)};
    o["leg"] = {B(2, -270, -240, 0, -240, -210, 420), B(3, 240, -240, 0, 270, -210, 420), B(4, -270, 210, 0, -240, 240, 420),
                B(5, 240, 210, 0, 270, 240, 420)};
    o["back"] = {B(6, -280, 220, 450, 280, 250, 850)};
    o["arm"] = {B(7, 250, -250, 450, 280, 250, 650)};
    if (bothArms) o["arm"].push_back(B(8, -280, -250, 450, -250, 250, 650));
    return o;
}

}  // namespace

TEST(batch39x_run_needs_structure)
{
    std::string why;
    const auto plan = dn::readLayeredPlan(J(R"({"mode": "run", "steps": [
        {"level": "relations", "what": "a chair a little taller than wide"},
        {"level": "masses", "name": "seat", "what": "a box", "calls": [{"tool": "run_command", "command": "Box 0,0,0 10,10,0 2"}]}]})"),
                                          &why);
    CHECK(plan && plan->layered);
    // A run (until_level or not) with no structure, in the plan or kept: refused, with what is missing and an example.
    const dn::StructureNeed run = dn::layeredPlanStructureNeed(*plan, true, false, false);
    CHECK(has(run.error, "needs a structure level first") && has(run.error, "Nothing was run") && has(run.error, "\"kind\": \"armchair\"") &&
          has(run.error, "\"symmetry\": \"x\"") && has(run.error, "hidden") && run.hint.empty());
    // A preview: let through, with a hint.
    const dn::StructureNeed dry = dn::layeredPlanStructureNeed(*plan, false, false, false);
    CHECK(dry.error.empty() && has(dry.hint, "will be refused") && has(dry.hint, "\"level\": \"structure\""));
    // A structure in the plan, or kept with the model by an earlier run: fine.
    CHECK(dn::layeredPlanStructureNeed(*plan, true, true, false).error.empty());
    CHECK(dn::layeredPlanStructureNeed(*plan, true, false, true).error.empty());
    // Not a plan by levels (plain calls), or steps with no calls: nothing to say.
    const auto flat = dn::readLayeredPlan(J(R"({"mode": "run", "calls": [{"tool": "run_command", "command": "Box 0,0,0 10,10,0 2"}]})"), &why);
    CHECK(flat && !flat->layered && dn::layeredPlanStructureNeed(*flat, true, false, false).error.empty());
    const auto talk = dn::readLayeredPlan(J(R"({"mode": "run", "steps": [{"level": "relations", "what": "a chair"}]})"), &why);
    CHECK(talk && dn::layeredPlanStructureNeed(*talk, true, false, false).error.empty());
}

TEST(batch39x_kind_and_symmetry_kept)
{
    std::string why;
    const auto s = dn::readPartStructure(J(kChair), &why);
    CHECK(s && why.empty());
    CHECK(s && s->kind == "armchair" && s->symmetry.given && s->symmetry.axis == 0 && s->symmetry.hasAt && s->symmetry.at == 0);
    CHECK(s && dn::partStructureLacks(*s).empty());
    // Written and read back (as the model keeps it), the same.
    const std::string kept = dn::json::write(dn::partStructureJson(*s));
    const auto back = dn::readPartStructure(J(kept), &why);
    CHECK(back && back->kind == "armchair" && back->symmetry.given && back->symmetry.axis == 0 && back->symmetry.hasAt);
    std::string lines;
    for (const std::string& l : dn::partStructureLines(*back)) lines += l + "\n";
    CHECK(has(lines, "kind: armchair") && has(lines, "symmetry: mirrored across x = 0"));
    // Other forms: a plane alone, an object with at.
    const auto y = dn::readPartStructure(J(R"({"kind": "vase", "symmetry": {"plane": "y", "at": 5}, "parts": [{"name": "body"}]})"), &why);
    CHECK(y && y->symmetry.axis == 1 && y->symmetry.at == 5);
    // A structure without kind or symmetry still reads (one kept before 39X), but a plan's is told what it lacks.
    const auto old = dn::readPartStructure(J(R"({"what": "a table", "parts": [{"name": "top"}]})"), &why);
    CHECK(old && has(dn::partStructureLacks(*old), "kind") && has(dn::partStructureLacks(*old), "symmetry") &&
          has(dn::partStructureLacks(*old), "\"level\": \"structure\""));
    const auto noSym = dn::readPartStructure(J(R"({"kind": "table", "parts": [{"name": "top"}]})"), &why);
    CHECK(noSym && has(dn::partStructureLacks(*noSym), "symmetry") && !has(dn::partStructureLacks(*noSym), "kind (what"));
    // Asymmetric only with the evidence.
    CHECK(!dn::readPartStructure(J(R"({"kind": "chair", "symmetry": "none", "parts": [{"name": "seat"}]})"), &why) && has(why, "needs its basis") &&
          has(why, "hidden"));
    const auto none = dn::readPartStructure(
        J(R"({"kind": "chair", "symmetry": {"plane": "none", "basis": "both arms seen, the left lower"}, "parts": [{"name": "seat"}]})"), &why);
    CHECK(none && none->symmetry.given && none->symmetry.axis < 0 && !has(dn::partStructureLacks(*none), "symmetry (its"));
    CHECK(!dn::readPartStructure(J(R"({"kind": "chair", "symmetry": "sideways", "parts": [{"name": "seat"}]})"), &why) && has(why, "not a plane"));
    CHECK(!dn::readPartStructure(J(R"({"kind": "chair", "symmetry": "x=left", "parts": [{"name": "seat"}]})"), &why) && has(why, "a number"));
    CHECK(!dn::readPartStructure(J(R"({"kind": "", "symmetry": "x", "parts": [{"name": "seat"}]})"), &why) && has(why, "kind is text"));
    // A change of kind or symmetry is said.
    const auto stool = dn::readPartStructure(J(R"({"kind": "stool", "symmetry": "y", "parts": [{"name": "seat"}]})"), &why);
    std::string changes;
    for (const std::string& c : dn::partStructureChanges(*s, *stool)) changes += c + "\n";
    CHECK(has(changes, "kind: armchair -> stool") && has(changes, "symmetry: mirrored across x = 0 -> mirrored across y"));
}

TEST(batch39x_strategy)
{
    std::string why;
    const auto s = dn::readPartStructure(J(kChair), &why);
    CHECK(s && s->strategy.given && s->strategy.approach == "SubD box modeling" && s->strategy.source == "ai" && s->strategy.steps.size() == 3);
    // Its lines: the approach and why, then the steps numbered (plan shows these first).
    const auto lines = dn::strategyLines(s->strategy);
    CHECK(lines.size() == 4 && has(lines[0], "strategy (chosen by the AI): SubD box modeling: a one-piece cast frame") &&
          has(lines[1], "1. a flat SubD grid for the seat") && has(lines[3], "3. extrude the two arms"));
    // Kept and read back.
    const auto back = dn::readPartStructure(J(dn::json::write(dn::partStructureJson(*s))), &why);
    CHECK(back && back->strategy.given && back->strategy.steps == s->strategy.steps && back->strategy.why == s->strategy.why);
    std::string all;
    for (const std::string& l : dn::partStructureLines(*back)) all += l + "\n";
    CHECK(has(all, "strategy (chosen by the AI)") && has(all, "  2. extrude the four legs"));
    // The user's own: taken as given, no why needed, said so.
    const auto user = dn::readPartStructure(J(R"({"kind": "armchair", "symmetry": "x", "parts": [{"name": "seat"}],
        "strategy": {"approach": "SubD box modeling", "source": "user", "steps": ["seat as a 4x4 SubD face", "extrude 4 legs", "extrude 2 arms, merged at the back"]}})"),
                                            &why);
    CHECK(user && user->strategy.source == "user" && has(dn::strategyLines(user->strategy)[0], "given by the user"));
    std::string ch;
    for (const std::string& c : dn::partStructureChanges(*s, *user)) ch += c + "\n";
    CHECK(has(ch, "strategy: SubD box modeling -> SubD box modeling (given by the user)"));
    // Strict: an approach, a why (from the AI), 3 to 6 steps, a known source; a plan's structure without one lacks it.
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "strategy": {"why": "w", "steps": ["a", "b", "c"]}})"), &why) && has(why, "approach"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "strategy": {"approach": "SubD", "steps": ["a", "b", "c"]}})"), &why) && has(why, "why"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "strategy": {"approach": "SubD", "why": "w", "steps": ["a"]}})"), &why) &&
          has(why, "3 to 6"));
    CHECK(!dn::readPartStructure(J(R"({"parts": [{"name": "a"}], "strategy": {"approach": "SubD", "why": "w", "steps": ["a", "b", "c"], "source": "me"}})"),
                                 &why) &&
          has(why, "source"));
    const auto noStrategy = dn::readPartStructure(J(R"({"kind": "chair", "symmetry": "x", "parts": [{"name": "seat"}]})"), &why);
    CHECK(noStrategy && has(dn::partStructureLacks(*noStrategy), "strategy (how the whole is formed"));
}

TEST(batch39x_symmetry_conflict_reported)
{
    std::string why;
    const auto s = dn::readPartStructure(J(kChair), &why);
    CHECK(s.has_value());
    if (!s) return;
    // Both arms: the whole is symmetric about x = 0.
    const dn::StructureCheck ok = dn::checkPartStructure(*s, chair(true), 2);
    CHECK(ok.failing == 0 && ok.relations == 2);
    bool held = false;
    for (const std::string& h : ok.holds) held = held || has(h, "symmetry of the whole");
    CHECK(held);
    // One arm only (the old blind build): reported, naming the arm, how far off, and what to do.
    const dn::StructureCheck bad = dn::checkPartStructure(*s, chair(false), 2);
    CHECK(bad.failing == 1);
    const std::string summary = bad.summary();
    CHECK(has(summary, "symmetry of the whole") && has(summary, "not symmetric about x = 0") && has(summary, "#7 ('arm')") &&
          has(summary, "Mirror") && has(summary, "\"plane\": \"none\""));
    // A small difference (a leg 5 off on a chair ~1000 across) is not a clear asymmetry.
    dn::PartObjects nearly = chair(true);
    nearly["leg"][0].min[0] += 5, nearly["leg"][0].max[0] += 5;
    CHECK(dn::checkPartStructure(*s, nearly, 2).failing == 0);
    // Said asymmetric (with its basis): not checked.
    const auto none = dn::readPartStructure(
        J(R"({"kind": "chair", "symmetry": {"plane": "none", "basis": "one arm, seen from both sides"}, "parts": [{"name": "seat"}, {"name": "leg", "count": 4},
              {"name": "back"}, {"name": "arm"}]})"),
        &why);
    CHECK(none && dn::checkPartStructure(*none, chair(false), 2).failing == 0);
}
