// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): plan's steps by level (core/PlanLevels.h), the projected
// proportions of a view (core/ViewProportions.h) and a photo's camera from its vanishing points; the logic topic of
// the modeling guide is well formed.
#include <cmath>
#include <memory>
#include <string>

#include "core/Document.h"
#include "core/ModelingGuide.h"
#include "core/PlanLevels.h"
#include "core/ViewProportions.h"
#include "testing.h"

namespace {

dn::json::Value parsed(const char* text) { return *dn::json::parse(text); }

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

dn::ObjectId addBox(dn::Document& doc, double x0, double y0, double z0, double x1, double y1, double z1, const char* name = nullptr)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    doc.beginUndo("Box");
    const dn::ObjectId id = doc.add(*b);
    doc.endUndo();
    if (name) doc.setObjectName(id, name);
    return id;
}

// A Front view: x to the right, z up; 2 pixels a unit, the origin at pixel (100, 500).
dn::Projector front()
{
    return [](const ON_3dPoint& p) { return ON_2dPoint(100 + 2 * p.x, 500 - 2 * p.z); };
}

bool near(double a, double b, double tol = 0.02) { return std::fabs(a - b) <= tol; }

}  // namespace

// Steps by level: read from steps (with their calls flattened) or from annotated calls; levels inherited; the table.
TEST(modeling_logic_1_plan_levels)
{
    std::string why;
    const auto p = dn::readLayeredPlan(parsed(R"({"steps": [
        {"level": "relations", "what": "cup about 1.1 times as tall as wide, handle on the right", "ratios": {"whole.w/whole.h": 1.2},
         "unsure": ["handle round or flat in section?"]},
        {"level": "masses", "name": "cup body", "what": "revolve the half profile", "params": {"★height": 90, "wall": 3},
         "why": "the profile is one curve: taper and belly stay one edit", "calls": [
            {"tool": "run_command", "command": "Polyline 0,0,0 40,0,0 45,0,90 0,0,90"},
            {"tool": "run_command", "command": "Revolve"}]},
        {"name": "handle", "what": "sweep a section along a rail", "depends": ["cup body"], "calls": [
            {"tool": "run_command", "command": "Circle 0,0,0 5"}]},
        {"level": "details", "name": "rim", "what": "round the rim", "params": ["★radius=1.5"], "calls": [
            {"tool": "run_command", "command": "FilletEdge Radius=1.5"}]}
    ], "until_level": "masses"})"), &why);
    CHECK(p && why.empty());
    if (!p) return;
    CHECK(p->layered && p->steps.size() == 4 && p->calls.items.size() == 4);
    CHECK(p->steps[1].firstCall == 0 && p->steps[1].calls == 2 && p->steps[2].firstCall == 2 && p->steps[0].calls == 0);
    CHECK(dn::levelOf(*p, 2) == dn::ModelingLevel::Masses);  // left out: the step before's
    CHECK(p->steps[1].params.size() == 2 && p->steps[1].params[0].often && p->steps[1].params[0].name == "height" && !p->steps[1].params[1].often);
    CHECK(p->steps[3].params.size() == 1 && p->steps[3].params[0].often && p->steps[3].params[0].value == "1.5");
    // until_level masses: the details call is not run.
    CHECK(dn::layeredCallRuns(*p, 0) && dn::layeredCallRuns(*p, 2) && !dn::layeredCallRuns(*p, 3));
    CHECK(dn::nextLevelAfterStop(*p) == dn::ModelingLevel::Details);
    const std::string t = dn::layeredPlanTable(*p);
    CHECK(has(t, "Layered plan: 4 steps (relations 1, masses 2, details 1)"));
    CHECK(has(t, "| 2 | revolve the half profile | cup body |  | \xE2\x98\x85height=90, wall=3 |"));
    CHECK(has(t, "| 4 | round the rim | rim |  | \xE2\x98\x85radius=1.5 |  |  | 4 (not run) |"));
    CHECK(has(t, "handle round or flat in section?") && has(t, "view_proportions compare={\"whole.w/whole.h\":1.2}"));
    CHECK(dn::layeredPlanRatios(*p) == "{\"whole.w/whole.h\":1.2}");
    CHECK(p->notes.empty());

    // The old form: calls without step fields are plan as before (not layered).
    const auto old = dn::readLayeredPlan(parsed(R"({"calls": [{"tool": "run_command", "command": "Box 0,0,0 1,1,0 1"}]})"), &why);
    CHECK(old && !old->layered && dn::layeredPlanTable(*old).empty());
    // Calls carrying step fields: the product's name as "product"; name_object's own "name" stays the tool's argument.
    const auto annotated = dn::readLayeredPlan(parsed(R"({"calls": [
        {"tool": "run_command", "command": "Box 0,0,0 1,1,0 1", "level": "masses", "product": "block", "why": "a block"},
        {"tool": "name_object", "id": "$1", "name": "block"},
        {"tool": "run_command", "command": "FilletEdge", "level": "details", "product": "block"}]})"), &why);
    CHECK(annotated && annotated->layered && annotated->steps.size() == 2 && annotated->steps[0].calls == 2);
    CHECK(annotated && annotated->calls.items[0].get("level") == nullptr && annotated->calls.items[0].get("product") == nullptr &&
          annotated->calls.items[1].str("name") == "block");

    // Notes: a level going back, fillets before masses, a depends on nothing, no relations.
    const auto bad = dn::readLayeredPlan(parsed(R"({"steps": [
        {"level": "details", "name": "edge", "calls": [{"tool": "run_command", "command": "FilletEdge Radius=2"}]},
        {"level": "masses", "name": "body", "depends": ["base"], "calls": [{"tool": "run_command", "command": "Box 0,0,0 1,1,0 1"}]}]})"), &why);
    CHECK(bad && bad->notes.size() == 4);
    if (bad) {
        const std::string t2 = dn::layeredPlanTable(*bad);
        CHECK(has(t2, "step 2 (masses) comes after a details step") && has(t2, "rounds edges before the last masses step") &&
              has(t2, "depends on 'base', which no step names") && has(t2, "no relations step"));
    }
    // Errors are told.
    CHECK(!dn::readLayeredPlan(parsed(R"({"steps": [{"level": "walls"}]})"), &why) && has(why, "none of relations, masses"));
    CHECK(!dn::readLayeredPlan(parsed(R"({"steps": [{"level": "masses"}], "calls": [{"tool": "get_state"}]})"), &why) && has(why, "not both"));
    CHECK(!dn::readLayeredPlan(parsed(R"({"steps": [{"level": "masses"}], "from_level": "details", "until_level": "masses"})"), &why));
    CHECK(!dn::readLayeredPlan(parsed(R"({"calls": [{"tool": "get_state"}], "until_level": "masses"})"), &why) && has(why, "need steps"));
    CHECK(dn::modelingLevelNamed("Masses") == dn::ModelingLevel::Masses && dn::modelingLevelNamed("3") == dn::ModelingLevel::Details &&
          dn::modelingLevelNamed("\xE5\xA4\xA7\xE5\x85\xB3\xE7\xB3\xBB") == dn::ModelingLevel::Relations);

    // "$name" of a product, whole strings and words.
    const dn::json::Value r = dn::resolveProductNames(parsed(R"({"ids": ["$cup body", "$2"], "command": "SelID $cup body", "x": "$cup"})"),
                                                      {{"cup body", 12}, {"cup", 3}});
    CHECK(r.get("ids")->items[0].isNumber() && r.get("ids")->items[0].n == 12 && r.get("ids")->items[1].s == "$2");
    CHECK(r.str("command") == "SelID 12" && r.get("x")->isNumber() && r.get("x")->n == 3);
}

// The projected proportions: boxes, ratios, gaps, symmetry and the compared ratios, against numbers worked out by hand.
TEST(modeling_logic_2_view_proportions)
{
    dn::Document doc;
    const dn::ObjectId tall = addBox(doc, 0, 0, 0, 100, 50, 200, "tower");
    const dn::ObjectId low = addBox(doc, 150, 0, 0, 200, 50, 100);
    const auto parts = dn::defaultProportionParts(doc);
    CHECK(parts.size() == 2 && parts[0].label == "tower" && parts[1].label == "#" + std::to_string(low));
    const dn::ViewProportions v = dn::measureViewProportions(doc, front(), 800, 600, parts);
    CHECK(v.whole.shown && near(v.whole.width(), 400, 0.5) && near(v.whole.height(), 400, 0.5));
    CHECK(near(v.parts[0].width(), 200, 0.5) && near(v.parts[0].height(), 400, 0.5));
    CHECK(near(v.parts[1].width(), 100, 0.5) && near(v.parts[1].height(), 200, 0.5));
    std::string why;
    CHECK(near(*dn::viewRatio(v, "whole.w/whole.h", &why), 1.0));
    CHECK(near(*dn::viewRatio(v, "tower.w/tower.h", &why), 0.5));
    CHECK(near(*dn::viewRatio(v, "#" + std::to_string(low) + ".h/tower.h", &why), 0.5));
    // The gap: 50 units = 100 px = 0.25 of the whole's height (within the grid's cell).
    CHECK(v.gaps.size() == 1 && !v.gaps[0].overlap && near(v.gaps[0].pixels / 400, 0.25, 0.01));
    CHECK(near(*dn::viewRatio(v, "gap(tower," + std::string("#") + std::to_string(low) + ")/whole.h", &why), 0.25, 0.01));
    // Silhouette areas: 200 x 400 and 100 x 200 pixels.
    CHECK(near(v.parts[0].area / v.whole.area, 0.8, 0.02));
    // Not symmetric about the middle (x 200 px of the whole's 400): the silhouette and its mirror share 2 x 100 x 200 of
    // their 160000 px2 together: 0.25.
    CHECK(near(v.symmetry, 0.25, 0.03));
    const auto cmp = dn::compareViewRatios(v, {{"whole.w/whole.h", 0.8}, {"tower.w/tower.h", 0.5}, {"nothing.h/whole.h", 1}}, 0.05);
    CHECK(cmp.size() == 3 && !cmp[0].ok && near(cmp[0].off, 0.25) && cmp[1].ok && !cmp[2].error.empty());
    const std::string text = dn::viewProportionsText(v, cmp, "Front (parallel)", 0.5);
    CHECK(has(text, "whole: 2 parts, 400 x 400 px, w/h 1.000") && has(text, "- tower (#") && has(text, "w 0.500 h 1.000 w/h 0.500"));
    CHECK(has(text, "compare: 1 of 3 within tolerance") && has(text, "whole.w/whole.h: want 0.800, got 1.000 (+25.0%) OFF"));
    CHECK(has(text, "1 px = 0.5000 model units"));

    // One box: symmetric; touching boxes: touching.
    dn::Document one;
    addBox(one, 0, 0, 0, 100, 100, 100);
    const auto s = dn::measureViewProportions(one, front(), 800, 600, dn::defaultProportionParts(one));
    CHECK(s.symmetry > 0.98 && s.gaps.empty());
    dn::Document two;
    addBox(two, 0, 0, 0, 100, 100, 100, "a");
    addBox(two, 100, 0, 0, 150, 100, 50, "b");
    const auto t = dn::measureViewProportions(two, front(), 800, 600, dn::defaultProportionParts(two));
    CHECK(t.gaps.size() == 1 && t.gaps[0].pixels == 0);
    // Same name, one part.
    dn::Document named;
    addBox(named, 0, 0, 0, 10, 10, 10, "ball");
    addBox(named, 20, 0, 0, 30, 10, 10, "ball");
    CHECK(dn::defaultProportionParts(named).size() == 1 && dn::defaultProportionParts(named)[0].ids.size() == 2);
    (void)tall;
}

// A two-point perspective photo's camera: points made with a known camera come back to it.
TEST(modeling_logic_3_vanishing_camera)
{
    // A camera looking level, 30 degrees from +x toward +y, focal 800 px, an image of 1600 x 1000.
    const double f = 800, a = 30 * 3.14159265358979 / 180;
    const double w = 1600, h = 1000;
    const ON_2dPoint v1(w / 2 + f * std::tan(a), h / 2), v2(w / 2 - f / std::tan(a), h / 2);
    const auto c = dn::cameraFromVanishingPoints(v1, v2, w, h, true, 1600, 1000);
    CHECK(c.ok && near(c.focal, 800, 0.5) && near(c.yaw, 30, 0.05) && c.pitch == 0 && near(c.horizon, 0.5));
    CHECK(near(c.lens, 24.0 * 800 / 1000, 0.01));  // DNURBS's lens: focal = lens / 12 x half the shorter side
    const ON_3dVector d = dn::vanishingViewDirection(c, ON_3dVector(1, 0, 0));
    CHECK(near(d.x, std::cos(a), 1e-3) && near(d.y, std::sin(a), 1e-3) && near(d.z, 0, 1e-9));
    // Looking down 10 degrees: the horizon above the middle.
    const double p = 10 * 3.14159265358979 / 180;
    const double yh = h / 2 - f * std::tan(p);
    const ON_2dPoint d1(w / 2 + f * std::tan(a) / std::cos(p), yh), d2(w / 2 - f / std::tan(a) / std::cos(p), yh);
    const auto down = dn::cameraFromVanishingPoints(d1, d2, w, h, false, 1600, 1000);
    CHECK(down.ok && near(down.focal, 800, 0.5) && near(down.pitch, 10, 0.05) && near(down.yaw, 30, 0.05));
    // Both on one side: no camera.
    CHECK(!dn::cameraFromVanishingPoints(ON_2dPoint(900, 500), ON_2dPoint(1200, 500), w, h, true, 0, 0).ok);
}

// The logic topic: its sections, each with steps and an example; get_guide logic/levels reads one.
TEST(modeling_logic_4_guide_topic)
{
    const dn::GuideTopic* t = dn::findGuideTopic("logic");
    CHECK(t != nullptr);
    if (!t) return;
    CHECK(t->sections.size() >= 6);
    for (const char* n : {"levels", "image", "forming", "steps", "selectors", "changes", "matching"}) {
        bool found = false;
        for (const auto& s : t->sections) found = found || (s.name == n && s.steps.size() >= 3 && !s.examples.empty());
        if (!found) std::printf("  logic section %s: missing, or without steps or an example\n", n);
        CHECK(found);
        const auto text = dn::guideText(std::string("logic/") + n);
        CHECK(text && has(*text, "## ") && has(*text, ("(" + std::string(n) + ")").c_str()));
    }
    CHECK(!dn::guideText("logic/nothing"));
    const std::string all = dn::guideTopicText(*t);
    CHECK(has(all, "## Sections") && has(all, "get_guide topic=logic/NAME") && has(all, "plan {"));
}
