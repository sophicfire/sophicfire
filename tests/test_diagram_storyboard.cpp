// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41C (docs/commands/diagram.md): storyboard frames as step diagrams (what changed from the frame before), the
// grammar's checks catching wrong sheets, and the 41B leftovers in the style (figures drawn larger, back hidden edges
// only, hidden figures on top, labels on a paper backing).
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/Boolean.h"
#include "core/Diagram.h"
#include "core/DiagramStoryboard.h"
#include "core/Document.h"
#include "core/Storyboard.h"
#include "testing.h"

namespace {

std::unique_ptr<ON_Brep> box(double x, double y, double z, double w, double d, double h)
{
    ON_3dPoint c[8] = {ON_3dPoint(x, y, z), ON_3dPoint(x + w, y, z), ON_3dPoint(x + w, y + d, z), ON_3dPoint(x, y + d, z),
                       ON_3dPoint(x, y, z + h), ON_3dPoint(x + w, y, z + h), ON_3dPoint(x + w, y + d, z + h), ON_3dPoint(x, y + d, z + h)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::shared_ptr<const ON_Geometry> sbox(double x, double y, double z, double w, double d, double h)
{
    return std::shared_ptr<const ON_Geometry>(box(x, y, z, w, d, h).release());
}

dn::DiagramObject obj(std::shared_ptr<const ON_Geometry> g, const std::string& role = {}, dn::ObjectId id = 0)
{
    dn::DiagramObject o;
    o.geometry = std::move(g);
    o.role = role;
    o.id = id;
    return o;
}

dn::DiagramStep step(std::vector<dn::DiagramObject> objects, const std::string& title = "TEST  测试")
{
    dn::DiagramStep s;
    s.title = title;
    s.caption = "一句说明";
    s.objects = std::move(objects);
    return s;
}

int count(const dn::DiagramTile& t, const std::string& layer, const std::string& role = "*")
{
    return int(std::count_if(t.items.begin(), t.items.end(), [&](const dn::DiagramItem& i) { return i.layer == layer && (role == "*" || i.role == role); }));
}

int roles(const dn::DiagramStep& s, const std::string& role)
{
    return int(std::count_if(s.objects.begin(), s.objects.end(), [&](const dn::DiagramObject& o) { return o.role == role; }));
}

std::shared_ptr<const ON_Geometry> point(double x, double y, double z) { return std::make_shared<ON_Point>(ON_3dPoint(x, y, z)); }

}  // namespace

TEST(diagram41c_style)
{
    const dn::DiagramStyle& st = dn::diagramStyle("lineage");
    CHECK(std::abs(st.personExaggerate - 1.8) < 1e-9 && std::abs(st.treeExaggerate - 0.6) < 1e-9);
    CHECK(st.hiddenEdges == "back");
    CHECK(st.hiddenFiguresOnTop);
    CHECK(st.labelHalo > 0);
    CHECK(st.ruleGhosts && st.ruleHiddenEdges);
    const auto parsed = dn::parseDiagramStyle(R"({"id": "x", "figures": {"exaggerate": {"person": 1, "tree": 1}, "hidden": "leave_out"},
                                                 "hidden_edges": {"draw": "all"}})");
    CHECK(parsed && parsed->personExaggerate == 1 && !parsed->hiddenFiguresOnTop && parsed->hiddenEdges == "all");
}

TEST(diagram41c_back_hidden_edges)
{
    // A low block behind a tall one: "all" draws the low block's edges the tall one hides; "back" only the corners behind.
    dn::DiagramRequest rq;
    rq.steps = {step({obj(sbox(0, 0, 0, 10, 10, 30)), obj(sbox(-4, 14, 0, 18, 8, 6))})};
    const dn::DiagramSheet back = dn::buildDiagram(rq);
    dn::DiagramStyle all = dn::diagramStyle();
    all.hiddenEdges = "all";
    rq.style = &all;
    const dn::DiagramSheet every = dn::buildDiagram(rq);
    dn::DiagramStyle none = all;
    none.hiddenEdges = "none";
    rq.style = &none;
    const dn::DiagramSheet nothing = dn::buildDiagram(rq);
    const int nb = count(back.tiles[0], "hidden"), na = count(every.tiles[0], "hidden");
    std::printf("  hidden edges: back %d, all %d\n", nb, na);
    CHECK(nb >= 3 && na > nb);
    CHECK(count(nothing.tiles[0], "hidden") == 0);
    // One box: its three back edges either way.
    dn::DiagramRequest one;
    one.steps = {step({obj(sbox(0, 0, 0, 10, 10, 10))})};
    CHECK(count(dn::buildDiagram(one).tiles[0], "hidden") == 3);
}

TEST(diagram41c_figures)
{
    // A person and a tree in front of a block, and a tree behind it.
    auto make = [](const dn::DiagramStyle* st) {
        dn::DiagramRequest rq;
        rq.style = st;
        rq.steps = {step({obj(sbox(0, 0, 0, 20, 20, 40)), obj(point(30, -10, 0), "person"), obj(point(30, -5, 0), "tree"),
                          obj(point(4, 24, 0), "tree")})};
        return dn::buildDiagram(rq);
    };
    dn::DiagramStyle grammar = dn::diagramStyle();
    grammar.figureMinPx = 0;  // card 42B: the minimum size would hide the ratio
    dn::DiagramStyle trueSize = grammar;
    trueSize.personExaggerate = trueSize.treeExaggerate = 1;
    trueSize.hiddenFiguresOnTop = false;
    const dn::DiagramSheet big = make(&grammar), small = make(&trueSize);
    auto height = [](const dn::DiagramSheet& sh, const std::string& role) {
        ON_BoundingBox b;
        for (const auto& it : sh.tiles[0].items)
            if (it.layer == "figure" && it.role == role) b.Union(it.box());
        return b.IsValid() ? b.m_max.y - b.m_min.y : 0.0;
    };
    const double hp = height(big, "person"), hp1 = height(small, "person");
    std::printf("  person %.2f vs %.2f (scale %.3f vs %.3f)\n", hp, hp1, big.scale, small.scale);
    CHECK(hp1 > 0 && std::abs(hp / hp1 * small.scale / big.scale - 1.8) < 0.25);
    // The tree behind the block: drawn on top with the grammar's style, left out at true size with leave_out.
    const int treesBig = int(std::count_if(big.tiles[0].items.begin(), big.tiles[0].items.end(),
                                           [](const dn::DiagramItem& i) { return i.role == "tree" && i.kind == dn::DiagramItem::Kind::Circle; }));
    const int treesSmall = int(std::count_if(small.tiles[0].items.begin(), small.tiles[0].items.end(),
                                             [](const dn::DiagramItem& i) { return i.role == "tree" && i.kind == dn::DiagramItem::Kind::Circle; }));
    std::printf("  trees drawn: %d vs %d\n", treesBig, treesSmall);
    // Card 42B: on_top draws a figure over the mass hiding it only when it stands within that mass's plan (a courtyard
    // tree); this one stands behind a separate block, so it is left out either way.
    CHECK(treesBig == 1 && treesSmall == 1);
    {
        dn::DiagramRequest rq;
        rq.steps = {step({obj(sbox(0, 0, 0, 20, 20, 40)), obj(point(10, 19, 40), "tree")})};
        // A tree on the block's own roof, behind its parapet-less top edge: within its plan, so drawn on top.
        const dn::DiagramSheet sh = dn::buildDiagram(rq);
        int n = 0;
        for (const auto& i : sh.tiles[0].items) n += i.role == "tree" && i.kind == dn::DiagramItem::Kind::Circle;
        CHECK(n == 1);
    }
}

TEST(diagram41c_label_backing)
{
    dn::DiagramRequest rq;
    dn::DiagramObject label = obj(point(5, -2, 0), "label");
    label.text = "28 m";
    rq.steps = {step({obj(sbox(0, 0, 0, 10, 10, 10), "context"), label})};
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    const auto& items = sh.tiles[0].items;
    auto t = std::find_if(items.begin(), items.end(), [](const dn::DiagramItem& i) { return i.kind == dn::DiagramItem::Kind::Text && i.text == "28 m"; });
    CHECK(t != items.end() && t != items.begin());
    if (t != items.end() && t != items.begin()) {
        const dn::DiagramItem& halo = *(t - 1);
        const ON_BoundingBox hb = halo.box(), tb = t->box();
        CHECK(halo.role == "label" && halo.fill && halo.fillColor == dn::diagramStyle().color("paper"));
        CHECK(hb.m_min.x < tb.m_min.x && hb.m_max.x > tb.m_max.x && hb.m_min.y < tb.m_min.y && hb.m_max.y > tb.m_max.y);
    }
}

TEST(diagram41c_frames_compared)
{
    // The grammar's first steps built on a document, a checkpoint after each frame (as storyboard frame_done keeps them).
    dn::Document doc;
    std::vector<dn::FrameCheckpoint> cps;
    cps.push_back(dn::board::checkpointNow(doc));  // before the first frame
    // 1 SITE: the lot (a flat surface) and a surrounding block.
    ON_PlaneSurface lotSrf(ON_Plane::World_xy);
    lotSrf.SetExtents(0, ON_Interval(0, 28));
    lotSrf.SetExtents(1, ON_Interval(0, 24.5));
    std::unique_ptr<ON_Brep> lotBrep(lotSrf.BrepForm());
    const dn::ObjectId lot = doc.add(*lotBrep);
    const dn::ObjectId ctx = doc.add(*box(-20, -12, 0, 12, 8, 5));
    doc.setObjectUserStrings(ctx, {{dn::kDiagramRoleKey, "context"}});
    cps.push_back(dn::board::checkpointNow(doc));
    // 2 EXTRUDE: the mass, and an arrow up.
    const dn::ObjectId mass = doc.add(*box(0, 0, 0, 28, 24.5, 16.8));
    ON_LineCurve up(ON_3dPoint(14, 12, 18), ON_3dPoint(14, 12, 28));
    const dn::ObjectId arrow = doc.add(up);
    doc.setObjectUserStrings(arrow, {{dn::kDiagramRoleKey, "arrow"}});
    cps.push_back(dn::board::checkpointNow(doc));
    // 3 CARVE: the courtyard taken out (the mass replaced by its boolean difference).
    {
        const dn::Object* m = doc.find(mass);
        auto cutter = box(7, 7, -1, 14, 10.5, 20);
        dn::BooleanResult r = dn::booleanSolids(*ON_Brep::Cast(m->geometry.get()), *cutter, dn::BooleanOp::Difference, 1e-6);
        CHECK(r.error.empty() && r.breps.size() == 1);
        doc.remove(mass);
        if (!r.breps.empty()) doc.add(*r.breps.front());
    }
    cps.push_back(dn::board::checkpointNow(doc));
    // 4 PROGRAM: the U coloured as housing (no new geometry), a person in the courtyard.
    dn::ObjectId u = 0;
    for (const auto& o : doc.objects())
        if (o.id > arrow) u = o.id;
    doc.setObjectUserStrings(u, {{dn::kDiagramRoleKey, "program:res"}});
    const dn::ObjectId person = doc.add(ON_Point(ON_3dPoint(14, 12, 0)));
    doc.setObjectUserStrings(person, {{dn::kDiagramRoleKey, "person"}});
    cps.push_back(dn::board::checkpointNow(doc));

    std::vector<dn::DiagramFrame> frames;
    const char* titles[] = {"SITE  场地", "EXTRUDE  挤出", "CARVE  挖庭院", "PROGRAM  程序"};
    for (int i = 0; i < 4; ++i) frames.push_back({titles[i], "说明", &cps[size_t(i)], &cps[size_t(i) + 1]});
    std::vector<std::string> notes;
    const auto steps = dn::diagramStepsFromFrames(frames, 1e-6, &notes);
    CHECK(steps.size() == 4);
    if (steps.size() != 4) return;
    CHECK(steps[0].title == "SITE  场地" && steps[0].caption == "说明");
    for (size_t i = 0; i < steps.size(); ++i) {
        std::printf("  step %zu:", i + 1);
        for (const auto& o : steps[i].objects) std::printf(" [%s]", o.role.c_str());
        std::printf("%s\n", steps[i].changed ? " changed" : "");
    }
    CHECK(roles(steps[0], "operated") == 1 && roles(steps[0], "context") == 1 && !steps[0].changed);  // the lot is this step's
    CHECK(roles(steps[1], "operated") == 1 && roles(steps[1], "arrow") == 1 && roles(steps[1], "") == 1);  // the lot plain now
    CHECK(roles(steps[2], "previous") == 1 && roles(steps[2], "removed") >= 1 && roles(steps[2], "arrow") == 0 && steps[2].changed);
    CHECK(roles(steps[2], "operated") == 4);  // carved: the U plain, its four courtyard walls laid open (red), the courtyard red dashed
    CHECK(roles(steps[3], "program:res") == 1 && roles(steps[3], "person") == 1 && roles(steps[3], "operated") == 0 &&
          roles(steps[3], "previous") == 0 && !steps[3].changed);
    dn::DiagramRequest rq;
    rq.steps = steps;
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  problem: %s\n", p.c_str());
    CHECK(c.ok());
    CHECK(count(sh.tiles[2], "previous") > 0 && count(sh.tiles[2], "removed") > 0);
    CHECK(count(sh.tiles[3], "legend") > 0);
    // A mass that grows (pushed up in place, its id kept): what it gained is this step's, beside what stayed.
    doc.replace(u, *box(0, 0, 0, 28, 24.5, 16.8));
    const dn::FrameCheckpoint grown = dn::board::checkpointNow(doc);
    dn::Document d2;
    const dn::ObjectId low = d2.add(*box(0, 0, 0, 10, 10, 5));
    const dn::FrameCheckpoint a = dn::board::checkpointNow(d2);
    d2.replace(low, *box(0, 0, 0, 10, 10, 9));
    const dn::FrameCheckpoint b = dn::board::checkpointNow(d2);
    const auto g = dn::diagramStepsFromFrames({{"PUSH  抬高", "", &a, &b}}, 1e-6);
    // (When the boolean takes the shared faces, the gained part is red beside the rest; when it cannot, the whole new mass is.)
    CHECK(g.size() == 1 && roles(g[0], "operated") == 1 && roles(g[0], "previous") == 1 && roles(g[0], "removed") == 0 && g[0].changed);
    (void)grown;
}

TEST(diagram41c_checks_catch_wrong)
{
    auto mass = sbox(0, 0, 0, 10, 10, 10);
    // 1. Red stays on an object the step did not change (operated in the tile before, the same geometry).
    {
        dn::DiagramRequest rq;
        rq.steps = {step({obj(mass, "operated", 7)}), step({obj(mass, "operated", 7)})};
        const dn::DiagramCheck c = dn::checkDiagram(dn::buildDiagram(rq), &rq);
        CHECK(!c.redOnlyOperated && !c.ok());
        rq.steps[1].objects[0].role = "";
        CHECK(dn::checkDiagram(dn::buildDiagram(rq), &rq).redOnlyOperated);
    }
    // 2. A person floating above the ground.
    {
        dn::DiagramRequest rq;
        rq.steps = {step({obj(mass), obj(point(20, 0, 3), "person")})};
        const dn::DiagramCheck c = dn::checkDiagram(dn::buildDiagram(rq), &rq);
        CHECK(!c.figuresOnGround && !c.ok());
    }
    // 3. A step that changed the mass, drawn without the step before.
    {
        dn::DiagramRequest rq;
        rq.steps = {step({obj(mass, "", 3)}), step({obj(sbox(0, 0, 0, 10, 10, 5), "", 4)})};
        rq.steps[1].changed = true;
        const dn::DiagramCheck c = dn::checkDiagram(dn::buildDiagram(rq), &rq);
        CHECK(!c.ghostsPresent && !c.ok());
        rq.steps[1].objects.push_back(obj(mass, "previous", 3));
        CHECK(dn::checkDiagram(dn::buildDiagram(rq), &rq).ghostsPresent);
        // The same object with a new geometry counts as changed too.
        dn::DiagramRequest r2;
        r2.steps = {step({obj(mass, "", 3)}), step({obj(sbox(0, 0, 0, 10, 10, 5), "", 3)})};
        CHECK(!dn::checkDiagram(dn::buildDiagram(r2), &r2).ghostsPresent);
    }
    // 4. Hidden edges missing.
    {
        dn::DiagramRequest rq;
        rq.steps = {step({obj(mass)})};
        dn::DiagramSheet sh = dn::buildDiagram(rq);
        CHECK(dn::checkDiagram(sh, &rq).hiddenEdgesPresent);
        auto& items = sh.tiles[0].items;
        items.erase(std::remove_if(items.begin(), items.end(), [](const dn::DiagramItem& i) { return i.layer == "hidden"; }), items.end());
        const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
        CHECK(!c.hiddenEdgesPresent && !c.ok());
    }
    // 5. The grammar's own six steps pass every check.
    {
        dn::DiagramRequest rq;
        rq.steps = dn::diagramSixStepExample();
        const dn::DiagramCheck c = dn::checkDiagram(dn::buildDiagram(rq), &rq);
        for (const auto& p : c.problems) std::printf("  six steps: %s\n", p.c_str());
        CHECK(c.ok());
    }
}

TEST(diagram41c_storyboard_document)
{
    // From a document's storyboard: built frames with kept checkpoints; a frame not built is left out with a note.
    dn::Document doc;
    dn::board::Board b;
    b.frames.resize(3);
    b.frames[0].title = "MASS  体量", b.frames[0].does = "一个体量";
    b.frames[1].title = "CUT  切", b.frames[1].does = "切掉一角";
    b.frames[2].title = "LATER  以后";
    dn::board::keepCheckpoint(doc, -1);
    const dn::ObjectId m = doc.add(*box(0, 0, 0, 10, 10, 10));
    dn::board::keepCheckpoint(doc, 0);
    doc.replace(m, *box(0, 0, 0, 10, 6, 10));
    dn::board::keepCheckpoint(doc, 1);
    b.frames[0].built = b.frames[1].built = true;
    const auto s = dn::diagramStepsFromStoryboard(doc, b);
    CHECK(s.steps.size() == 2 && s.frames == std::vector<int>({0, 1}) && s.notes.size() == 1);
    if (s.steps.size() == 2) {
        CHECK(s.steps[1].title == "CUT  切" && s.steps[1].caption == "切掉一角");
        CHECK(roles(s.steps[1], "removed") == 1 && roles(s.steps[1], "previous") == 1 && roles(s.steps[1], "operated") == 1);  // the cut face
    }
    const auto only = dn::diagramStepsFromStoryboard(doc, b, {1});
    CHECK(only.steps.size() == 1 && only.frames == std::vector<int>({1}));
}
