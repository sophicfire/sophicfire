// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 55 (docs/commands/batch55_plan.md): the AI's design loop, the core part (core/DesignLoop.h): values and
// variants, the calls with a variant's values put in, the numbers measured on the objects a variant made, its tile.
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/DesignLoop.h"
#include "core/Document.h"
#include "testing.h"

namespace {

namespace dl = dn::designloop;
using dn::json::Value;

Value parsed(const std::string& text) { return dn::json::parse(text).value_or(Value{}); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }

dn::ObjectId box(dn::Document& doc, double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0), ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    doc.beginUndo("add");
    const dn::ObjectId id = doc.add(*b);
    doc.endUndo();
    return id;
}

}  // namespace

TEST(design_loop_55a_params_and_grid)
{
    std::vector<dl::Param> ps;
    std::string why;
    CHECK(dl::parseParams(parsed(R"({"w": [20, 30], "h": {"from": 10, "to": 40, "steps": 4}, "roof": ["flat", "sloped"]})"), ps, &why));
    CHECK(ps.size() == 3);
    CHECK(ps[1].values.size() == 4 && near(ps[1].values[2].number, 30, 1e-9));
    CHECK(!ps[2].values[1].isNumber && ps[2].values[1].text == "sloped");
    std::vector<dl::Variant> vs;
    int total = 0;
    CHECK(dl::variants(ps, "grid", 0, 1, nullptr, 60, vs, &total, &why));
    CHECK(total == 16 && vs.size() == 16);
    // the first parameter changes slowest, the last fastest
    CHECK(vs[0].label() == "w=20 h=10 roof=flat");
    CHECK(vs[1].label() == "w=20 h=10 roof=sloped");
    CHECK(vs[15].label() == "w=30 h=40 roof=sloped");
    CHECK(vs[15].id == 16);
    // the cap
    CHECK(dl::variants(ps, "grid", 0, 1, nullptr, 5, vs, &total, &why) && vs.size() == 5 && total == 16);
    // a step instead of steps
    CHECK(dl::parseParams(parsed(R"({"a": {"from": 0, "to": 1, "step": 0.25}})"), ps, &why) && ps[0].values.size() == 5);
    // bad ones say why
    CHECK(!dl::parseParams(parsed(R"({"a b": [1]})"), ps, &why) && has(why, "no name"));
    CHECK(!dl::parseParams(parsed(R"([1, 2])"), ps, &why) && has(why, "params is an object"));
    CHECK(!dl::parseParams(parsed(R"({"a": {"from": 1}})"), ps, &why) && has(why, "range"));
}

TEST(design_loop_55a_random_and_list)
{
    std::vector<dl::Param> ps;
    std::string why;
    CHECK(dl::parseParams(parsed(R"({"a": [1, 2, 3, 4, 5], "b": [1, 2, 3, 4, 5]})"), ps, &why));
    std::vector<dl::Variant> r1, r2, r3;
    int total = 0;
    CHECK(dl::variants(ps, "random", 12, 7, nullptr, 60, r1, &total, &why) && r1.size() == 12 && total == 25);
    std::set<std::string> seen;
    for (const auto& v : r1) seen.insert(v.label());
    CHECK(seen.size() == 12);  // no repeats
    CHECK(dl::variants(ps, "random", 12, 7, nullptr, 60, r2, &total, &why));
    CHECK(r2[3].label() == r1[3].label());  // the same seed, the same draw
    CHECK(dl::variants(ps, "random", 12, 8, nullptr, 60, r3, &total, &why));
    bool differs = false;
    for (size_t i = 0; i < r1.size(); ++i) differs = differs || r1[i].label() != r3[i].label();
    CHECK(differs);
    const Value list = parsed(R"([{"w": 20, "h": 30}, {"w": 25, "style": "brick"}])");
    std::vector<dl::Variant> vs;
    CHECK(dl::variants({}, "list", 0, 1, &list, 60, vs, &total, &why) && vs.size() == 2);
    CHECK(vs[1].label() == "w=25 style=brick");
    CHECK(!dl::variants({}, "list", 0, 1, nullptr, 60, vs, &total, &why) && has(why, "variants="));
    CHECK(!dl::variants(ps, "spiral", 0, 1, nullptr, 60, vs, &total, &why) && has(why, "mode is"));
}

TEST(design_loop_55a_substitute)
{
    dl::Variant v;
    dl::Value w, h, roof;
    w.number = 30, h.number = 12.5, roof.isNumber = false, roof.text = "sloped";
    v.values = {{"w", w}, {"h", h}, {"roof", roof}};
    const Value calls = parsed(R"([{"tool": "run_command", "command": "Box 0,0,0 {w},{w/2},0 {h}"},
                                   {"tool": "intent", "op": "mass", "size": ["{w}", "{w*0.6}"], "height": "{h*2}", "say": "a {roof} roof"},
                                   {"tool": "run_command", "command": "Note {{literal}}"}])");
    Value out;
    std::string why;
    CHECK(dl::substitute(calls, v, out, &why));
    CHECK(out.items[0].str("command") == "Box 0,0,0 30,15,0 12.5");
    const Value* size = out.items[1].get("size");
    CHECK(size && size->items[0].isNumber() && near(size->items[0].n, 30, 1e-9) && near(size->items[1].n, 18, 1e-9));
    CHECK(out.items[1].get("height")->isNumber() && near(out.items[1].num("height"), 25, 1e-9));
    CHECK(out.items[1].str("say") == "a sloped roof");
    CHECK(out.items[2].str("command") == "Note {literal}");
    // a whole-string word stays a word
    CHECK(dl::substitute(parsed(R"({"style": "{roof}"})"), v, out, &why) && out.str("style") == "sloped");
    // errors name the place
    CHECK(!dl::substitute(parsed(R"([{"command": "Box {x}"}])"), v, out, &why) && has(why, "calls[0].command"));
    CHECK(!dl::substitute(parsed(R"([{"height": "{roof*2}"}])"), v, out, &why) && has(why, "roof is a word"));
    CHECK(!dl::substitute(parsed(R"(["Box {w"])"), v, out, &why) && has(why, "without its"));
}

TEST(design_loop_55a_measure_and_capture)
{
    dn::Document doc;  // millimetres
    const dn::ObjectId site = box(doc, -50000, -50000, -100, 50000, 50000, 0);
    const dn::ObjectId a = box(doc, 0, 0, 0, 30000, 20000, 36000);
    const dn::ObjectId b = box(doc, 40000, 0, 0, 50000, 10000, 12000);
    const auto n = dl::basicNumbers(doc, {a, b});
    CHECK(near(n.at("volume"), 30 * 20 * 36 + 10 * 10 * 12, 1e-3));
    CHECK(near(n.at("height"), 36, 1e-6));
    CHECK(n.at("masses") == 2 && n.at("objects") == 2);
    // a building's piece is no mass
    doc.beginUndo("tag");
    doc.setObjectUserStrings(b, {{"mass.building.run", "r1"}});
    doc.endUndo();
    CHECK(dl::madeMasses(doc, {a, b}) == std::vector<dn::ObjectId>{a});
    // the tile: the variant's objects as masses, the rest as context
    const dn::DiagramStep step = dl::capture(doc, {a, b}, "building");
    int context = 0, own = 0;
    for (const auto& o : step.objects) (o.role == "context" ? context : own) += 1;
    CHECK(own == 2 && context == 1);
    const dn::DiagramStep masses = dl::capture(doc, {a, b}, "masses");
    CHECK(masses.objects.size() == 2);  // a and the site
    (void)site;
    CHECK(dl::numberText(12480) == "12 480" && dl::numberText(3.5) == "3.5" && dl::numberText(0.0321) == "0.0321");
}

namespace {

dl::Result result(int id, std::map<std::string, double> m, bool ok = true)
{
    dl::Result r;
    r.variant.id = id;
    dl::Value w;
    w.number = id * 10;
    r.variant.values = {{"w", w}};
    r.metrics = std::move(m);
    r.ok = ok;
    if (!ok) r.error = "call 1: no";
    return r;
}

}  // namespace

TEST(design_loop_55b_metrics)
{
    dn::Document doc;  // millimetres
    const dn::ObjectId a = box(doc, 0, 0, 0, 30000, 20000, 36000);
    std::vector<std::string> notes;
    const auto m = dl::measure(doc, {a}, {"gfa", "floors", "envelope", "compactness", "far", "sun", "sun_ok"}, {}, &notes);
    // no floors made: estimated at 3.2 m a storey (36 m: 11 storeys of the 600 m2 plan)
    CHECK(near(m.at("floors"), 11, 1e-9) && near(m.at("footprint"), 600, 1e-6) && near(m.at("gfa"), 6600, 1e-6));
    // the envelope: four walls and the roof, not the bottom
    CHECK(near(m.at("envelope"), 2 * (30 + 20) * 36 + 600, 1));
    CHECK(near(m.at("compactness"), m.at("envelope") / (30 * 20 * 36), 1e-9));
    // nothing in the way: a south wall gets the whole winter day, east and west half, north none (2 h wanted)
    CHECK(m.at("sun") > 2 && m.at("sun") < 5);
    CHECK(m.at("sun_ok") > 40 && m.at("sun_ok") < 80);
    CHECK(m.find("far") == m.end());  // no site
    bool estimated = false, noSite = false;
    for (const auto& n : notes) estimated = estimated || has(n, "estimated"), noSite = noSite || has(n, "need a site");
    CHECK(estimated && noSite);
    // a tall block close to the south shades the north one's south wall
    const dn::ObjectId wall = box(doc, -10000, -30000, 0, 40000, -25000, 60000);
    const auto shaded = dl::measure(doc, {a}, {"sun"}, {});
    CHECK(shaded.at("sun") < m.at("sun") - 0.3);
    (void)wall;
    dl::SunOptions so;
    std::string why;
    CHECK(dl::parseSun(parsed(R"({"latitude": 40, "required": 3})"), so, &why) && near(so.latitude, 40, 1e-9) && near(so.required, 3, 1e-9));
    CHECK(!dl::parseSun(parsed(R"({"lat": 40})"), so, &why) && has(why, "no lat"));
}

TEST(design_loop_55b_score_and_rank)
{
    std::vector<dl::ScoreItem> items;
    std::string why;
    CHECK(dl::parseScore(parsed(R"([{"metric": "gfa", "goal": "max", "weight": 2}, {"metric": "height", "goal": "target", "target": 40},
                                   {"metric": "height", "limit": [null, 45]}])"),
                         items, &why));
    CHECK(items.size() == 3 && items[2].weight == 0 && items[2].limitHi && !items[2].limitLo);
    CHECK(items[0].text() == "gfa max x2" && items[1].text() == "height near 40" && items[2].text() == "height at most 45");
    std::vector<dl::Result> rs = {result(1, {{"gfa", 5000}, {"height", 24}}), result(2, {{"gfa", 8000}, {"height", 40}}),
                                  result(3, {{"gfa", 9000}, {"height", 48}}), result(4, {}, false), result(5, {{"gfa", 6000}, {"height", 36}})};
    const auto ranked = dl::rank(rs, items);
    CHECK(ranked.size() == 5);
    // V02: gfa 0.75 x2 + height spot on = (1.5 + 1) / 3 = 83.3; V03 has the most area but is over the limit: after the rest
    CHECK(rs[size_t(ranked[0].index)].variant.id == 2 && near(ranked[0].score, 100 * 2.5 / 3, 1e-6) && ranked[0].rank == 1);
    CHECK(rs[size_t(ranked[3].index)].variant.id == 3 && !ranked[3].within && ranked[3].rank == 4 && has(ranked[3].over[0], "over 45 by 3"));
    CHECK(rs[size_t(ranked[4].index)].variant.id == 4 && ranked[4].rank == 0);
    const std::string w = dl::whyFirst(rs, ranked, items);
    CHECK(has(w, "V02 (w=20) is first") && has(w, "gfa 8 000 m2") && has(w, "1 over a limit"));
    // bad items say why
    CHECK(!dl::parseScore(parsed(R"([{"metric": "gfa", "goal": "most"}])"), items, &why) && has(why, "goal is"));
    CHECK(!dl::parseScore(parsed(R"([{"metric": "h", "goal": "target"}])"), items, &why) && has(why, "target="));
    CHECK(!dl::parseScore(parsed(R"([{"metric": "h", "limt": [1, 2]}])"), items, &why) && has(why, "no limt"));
    CHECK(dl::metricsNeeded({"height", "gfa"}, {items.empty() ? dl::ScoreItem{} : items[0]}).front() == "height");
}

TEST(design_loop_55c_table_and_sheet)
{
    std::vector<dl::ScoreItem> items;
    std::string why;
    CHECK(dl::parseScore(parsed(R"([{"metric": "gfa"}])"), items, &why));
    std::vector<dl::Result> rs = {result(1, {{"gfa", 5000}}), result(2, {{"gfa", 8000}}), result(3, {}, false)};
    std::vector<dl::Param> ps(1);
    ps[0].name = "w";
    const auto ranked = dl::rank(rs, items);
    const dl::Table t = dl::table(ps, rs, ranked, {"gfa"});
    CHECK(t.head == (std::vector<std::string>{"rank", "variant", "w", "gfa (m2)", "score", "limits", "build s"}));
    CHECK(t.rows.size() == 3 && t.rows[0][1] == "V02" && t.rows[0][3] == "8 000" && t.rows[0][4] == "100" && t.rows[2][5] == "failed: call 1: no");
    const std::string md = dl::tableMarkdown(t);
    CHECK(has(md, "| rank | variant |") && has(md, "| --- | --- | ---: |"));
    CHECK(has(dl::tableCsv(t), "1,V02,20,8 000,100,ok,0.00"));
    CHECK(has(dl::tableText(t), "rank | variant | w"));
    // the sheet: tiles numbered in order, one view, ground at the lowest non-context object, about square
    dn::Document doc;
    const dn::ObjectId a = box(doc, 0, 0, 500, 10000, 10000, 9000);
    std::vector<dn::DiagramStep> tiles(5, dl::capture(doc, {a}, "building"));
    const dn::DiagramRequest rq = dl::sheetRequest(tiles, 0.001, false, 0);
    CHECK(rq.columns == 3 && rq.steps.size() == 5 && rq.steps[4].number == 5 && near(rq.ground, 500, 1e-9));
    CHECK(dl::sheetRequest(tiles, 0.001, true, 2).view.kind == dn::DiagramViewKind::Plan);
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.tiles.size() == 5);
}

TEST(design_loop_55d_record_and_report)
{
    dn::Document doc;
    CHECK(dl::records(doc).empty());
    Value rec = parsed(R"({"name": "Tower", "brief": "an office tower by the river", "params": "w = 30, 40",
                           "table": {"head": ["rank", "variant"], "rows": [["1", "V02"], ["2", "V01"]]}})");
    std::string text = dl::withRecord("", rec);
    doc.changeDocumentText(dl::kRecordKey, text, "record");
    CHECK(dl::records(doc).size() == 1);
    // the reasons merged over it, another sweep beside it
    const Value why = parsed(R"({"name": "Tower", "chosen": 2, "why": "the most area under the limit", "against": {"V01": "too squat"},
                                 "next": "facade moves", "kept": [{"variant": 2, "group": "Tower", "option": "V02"}]})");
    text = dl::withRecord(text, why);
    text = dl::withRecord(text, parsed(R"({"name": "Podium"})"));
    doc.changeDocumentText(dl::kRecordKey, text, "record");
    const auto recs = dl::records(doc);
    CHECK(recs.size() == 2 && recs[0].str("brief") == "an office tower by the river" && recs[0].num("chosen") == 2);
    const std::string md = dl::reportMarkdown(recs[0]);
    CHECK(has(md, "# Tower") && has(md, "**Brief.** an office tower by the river") && has(md, "| 1 | V02 |"));
    CHECK(has(md, "## Chosen: V02") && has(md, "the most area under the limit") && has(md, "- **V01**: too squat"));
    CHECK(has(md, "V02 in Tower / V02") && has(md, "## Next\n\nfacade moves"));
    // undoable
    doc.undo();
    CHECK(dl::records(doc).size() == 1 && !dl::records(doc)[0].get("chosen"));
}
