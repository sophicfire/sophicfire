// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59E-2 (docs/commands/batch59_curved_architecture.md "59E 给 AI"): curved architecture for AI clients:
//   - the form as one line (MassFlow.h parseFlowForm / flowFormText in model units), MassForm Form= and the Mass Form
//     node's Form input;
//   - masses as said (MassPhrase.h), English and Chinese, and a choice left open asked back with candidates;
//   - intent op=mass (MassIntent.cpp): the mass made, and the building on it;
//   - check curved (ModelCheckCurved.cpp): fairness, min_radius, panels, headroom, walkable_roof, pass / fail by how much.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/ModelCheck.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/MassFlow.h"
#include "core/arch/MassForm.h"
#include "core/arch/MassPhrase.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace ms = dn::arch::mass;
using Answer = dn::arch::intent::Answer;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool hasLine(const std::vector<std::string>& v, const std::string& part)
{
    for (const auto& s : v)
        if (has(s, part)) return true;
    return false;
}
std::string joined(const std::vector<std::string>& v)
{
    std::string s;
    for (const auto& x : v) s += x + "\n";
    return s;
}
bool verbose() { return std::getenv("DN59E_VERBOSE") != nullptr; }

dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    CHECK(v.has_value());
    return v ? *v : dn::json::Value::object();
}

Answer intent(dn::Document& doc, const std::string& args)
{
    doc.beginUndo("intent mass");
    Answer a = dn::arch::intent::run(doc, "mass", J(args));
    doc.endUndo();
    if (verbose()) std::printf("> %s\n%s%s%s\n", args.c_str(), a.error.empty() ? "" : ("error: " + a.error + "\n").c_str(), joined(a.lines).c_str(), joined(a.notes).c_str());
    return a;
}

dn::ObjectId addRect(dn::Document& doc, double x0, double y0, double x1, double y1)
{
    ON_Polyline pl;
    for (const auto& p : {ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y0, 0), ON_3dPoint(x1, y1, 0), ON_3dPoint(x0, y1, 0), ON_3dPoint(x0, y0, 0)}) pl.Append(p);
    doc.beginUndo("add");
    const dn::ObjectId id = doc.add(ON_PolylineCurve(pl));
    doc.endUndo();
    return id;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (verbose()) std::printf("> %s\n%s", text.c_str(), out.c_str());
        return out;
    }
};

// The curved check's row for one item (first one found).
const dn::Info* item(const dn::Info& r, const std::string& name, dn::ObjectId id = 0)
{
    const dn::Info* rs = r.get("results");
    if (!rs) return nullptr;
    for (const auto& x : rs->list) {
        const dn::Info* it = x.get("item");
        const dn::Info* i = x.get("id");
        if (it && it->text == name && (!id || (i && dn::ObjectId(i->number) == id))) return &x;
    }
    return nullptr;
}
bool passOf(const dn::Info* row) { return row && row->get("pass") && row->get("pass")->flag; }
std::string summaryOf(const dn::Info* row) { return row && row->get("summary") ? row->get("summary")->text : std::string("(no row)"); }

}  // namespace

TEST(curved_59e_form_text)
{
    ms::FormSpec f;
    std::string why;
    // The kind first, lengths in model units (a millimetre model: 6000 is 6 m).
    CHECK(ms::parseFlowForm("flow swell=0.15 round=6000 sway=5000 top=0.6 toward=E", 1000, f, why));
    CHECK(f.kind == "flow" && std::abs(f.swell - 0.15) < 1e-12 && std::abs(f.round - 6) < 1e-12 && std::abs(f.sway - 5) < 1e-12 && f.toward == "E");
    // Written back in model units and read again: the same; in metres as the style writes it.
    const std::string line = ms::flowFormText(f, 1000);
    CHECK(has(line, "round=6000") && has(line, "sway=5000") && has(line, "swell=0.15") && has(line, "toward=E"));
    ms::FormSpec g;
    CHECK(ms::parseFlowForm(line, 1000, g, why) && ms::flowFormText(g, 1) == ms::flowFormText(f, 1));
    CHECK(has(ms::flowFormText(f, 1), "round=6"));
    // No spaces: commas part the values (as MassForm's options are typed).
    CHECK(ms::parseFlowForm("crumple,fold=0.45,billow=0.5,blocks=3,panel=3", 1, f, why) && f.kind == "crumple" && f.blocks == 3 && std::abs(f.panel - 3) < 1e-12);
    // A style's JSON (metres).
    CHECK(ms::parseFlowForm(R"({"kind": "ribbon", "rise": 1, "thickness": 0.9})", 1000, f, why) && f.kind == "ribbon" && std::abs(f.thickness - 0.9) < 1e-12);
    // none and empty: no form.
    CHECK(ms::parseFlowForm("none", 1, f, why) && f.kind.empty());
    CHECK(ms::parseFlowForm("", 1, f, why) && f.kind.empty());
    // Wrong words are named.
    CHECK(!ms::parseFlowForm("wobble", 1, f, why) && has(why, "not a form"));
    CHECK(!ms::parseFlowForm("flow colour=2", 1, f, why) && has(why, "no \"colour\""));
    CHECK(!ms::parseFlowForm("flow swell=lots", 1, f, why) && has(why, "takes a number"));
    CHECK(!ms::parseFlowForm("flow toward=up", 1, f, why) && has(why, "compass"));
}

TEST(curved_59e_phrases)
{
    auto R = [](const std::string& s, double M = 1) { return ms::say::read(s, M); };
    auto ops = [](const ms::say::Reading& r) { return joined(r.ops); };
    // The card's phrases, English and Chinese.
    {
        auto r = R("a tower twisted 30 degrees, 40 x 40 m, 120 m tall", 1000);
        CHECK(r.ask.empty() && has(ops(r), "twist 30") && r.tower && r.width && std::abs(*r.width - 40000) < 1e-6 && r.height && std::abs(*r.height - 120000) < 1e-6);
        auto z = R("扭转 30 度的塔，高 120 米");
        CHECK(z.ask.empty() && has(ops(z), "twist 30") && z.tower && z.height && std::abs(*z.height - 120) < 1e-9);
    }
    {
        auto r = R("lean 10 degrees north from the 5th floor");
        CHECK(r.ask.empty() && has(ops(r), "lean 10 toward=N from=5"));
        auto z = R("从第 5 层起向北倾斜 10 度");
        CHECK(z.ask.empty() && has(ops(z), "lean 10 toward=N from=5"));
        // Twist and lean together: each takes its own angle.
        auto both = R("twisted 45 degrees and leaning 8 degrees east");
        CHECK(has(ops(both), "twist 45") && has(ops(both), "lean 8 toward=E"));
    }
    {
        auto r = R("a walkable sloped roof rising east");
        CHECK(r.ask.empty() && has(ops(r), "ramp 1:12 toward=E"));
        auto z = R("能走上去的斜屋面");
        CHECK(z.ask.empty() && has(ops(z), "ramp 1:12 toward=N") && hasLine(z.notes, "north"));
        auto w = R("a warped roof");
        CHECK(w.ask.empty() && has(ops(w), "pull heights="));
    }
    {
        // Card 59G: Hadid's flowing volumes are 59D2's sweep (one swept volume), as her style's own form.
        auto r = R("flowing like Hadid");
        CHECK(r.ask.empty() && r.form.rfind("sweep", 0) == 0 && r.style == "zaha-hadid");
        auto z = R("像哈迪德那样流动的塔");
        CHECK(z.ask.empty() && z.form.rfind("sweep", 0) == 0 && z.style == "zaha-hadid");
        auto fm = R("a flowing tower");
        CHECK(fm.ask.empty() && fm.form.rfind("flow ", 0) == 0);
        auto rib = R("a ribbon from the ground over the roof");
        CHECK(rib.form.rfind("ribbon", 0) == 0);
    }
    {
        auto r = R("a crumpled metal roof like Gehry", 1000);
        CHECK(r.ask.empty() && r.form.rfind("crumple", 0) == 0 && has(r.form, "panel=3000") && r.style == "frank-gehry");
        auto z = R("盖里那样的皱板屋面");
        CHECK(z.ask.empty() && z.form.rfind("crumple", 0) == 0);
    }
    {
        auto r = R("pixel-stacked housing", 1000);
        CHECK(r.ask.empty() && has(ops(r), "pixel 5000") && has(ops(r), "by=void") && r.function == "residential" && r.ops.size() == 1);
        auto z = R("像素堆叠的住宅");
        CHECK(z.ask.empty() && has(ops(z), "pixel 5") && z.function == "residential");
        auto st = R("leaning stacked boxes");
        CHECK(st.ask.empty() && has(ops(st), "stack 3") && has(ops(st), "tilt=14") && !has(ops(st), "lean "));
    }
    {
        auto r = R("make this mass a building");
        CHECK(r.building && r.ops.empty() && r.form.empty() && r.ask.empty());
        auto z = R("把这个体块变成楼");
        CHECK(z.building);
    }
    // Asked back, with candidates (nothing guessed).
    {
        auto a = R("a twisted tower");
        CHECK(!a.ask.empty() && a.candidates.size() == 3 && has(a.candidates[0], "twisted 30 degrees"));
        auto b = R("leaning 10 degrees");
        CHECK(has(b.ask, "which way") && b.candidates.size() == 4);
        auto c = R("a sloped roof");
        CHECK(has(c.ask, "sloped roof") && c.candidates.size() == 3);
        auto d = R("a flowing cultural centre");
        CHECK(has(d.ask, "ribbon") && d.candidates.size() == 4 && d.function == "public");  // card 59G: ends= and sweep among them; 59F's public
        auto e = R("a crumpled blob");
        CHECK(has(e.ask, "one form at a time") && e.candidates.size() == 2);
    }
    // Read wrong in the scoring run (59E-2), now read: corners a little rounded; a height at the roof's low end; not random.
    CHECK(has(ops(R("方形平面（角稍圆），扭转 45 度")), "round"));
    {
        auto r = R("屋面向北升起，人能走上去，南端大约 4 米高", 1000);
        CHECK(has(ops(r), "ramp 1:12 toward=N low=4000") && !r.height);
        auto p = R("像素堆叠的住宅，按怎么挖的上色（不是随机色）");
        CHECK(has(ops(p), "rule=view/sun/push ") && !has(ops(p), "random") && p.pixelCell && std::abs(*p.pixelCell - 5) < 1e-9);
    }
    // Nothing read.
    CHECK(R("a nice building please").empty());
}

TEST(curved_59e_massform_form)
{
    // MassForm Form=: a flowing form on a footprint, no ops needed; the same in metres and millimetres.
    for (const double M : {1.0, 1000.0}) {
        Session s;
        s.doc.setUnits(M == 1 ? ON::LengthUnitSystem::Meters : ON::LengthUnitSystem::Millimeters);
        const dn::ObjectId id = addRect(s.doc, 0, 0, 30 * M, 20 * M);
        s.doc.setSelection({id});
        const std::string h = std::to_string(int(36 * M)), sw = std::to_string(int(4 * M));
        std::string said = s.line("MassForm Form=flow,swell=0.12,top=0.7,sway=" + sw + " Height=" + h + " Enter");
        CHECK(has(said, "MassForm: 1 pieces"));
        if (!has(said, "MassForm: 1 pieces")) std::printf("    %s\n", said.c_str());
        ON_BoundingBox bb;
        for (const auto& o : s.doc.objects())
            if (o.name.rfind("Mass /", 0) == 0) bb.Union(o.geometry->BoundingBox());
        CHECK(bb.IsValid() && std::abs(bb.m_max.z - 36 * M) < 0.05 * M);
        // A wrong form is named; Ops and Form both empty is said.
        s.doc.setSelection({id});
        said = s.line("MassForm Form=wobble Enter");
        CHECK(has(said, "Form: \"wobble\" is not a form"));
        s.doc.setSelection({id});
        said = s.line("MassForm Enter");
        CHECK(has(said, "or a form: Form="));
    }
    // The node's Form input.
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    const dn::nodes::NodeId n = g.add("arch.mass");
    ON_Polyline pl;
    for (const auto& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0), ON_3dPoint(30, 20, 0), ON_3dPoint(0, 20, 0), ON_3dPoint(0, 0, 0)}) pl.Append(p);
    std::shared_ptr<const ON_Geometry> c(new ON_PolylineCurve(pl));
    CHECK(g.setValue(n, "Footprint", dn::nodes::Data{dn::nodes::Value::geometry(c)}));
    CHECK(g.setValue(n, "Ops", dn::nodes::Data{dn::nodes::Value::text("twist 20")}));
    CHECK(g.setValue(n, "Height", dn::nodes::Data{dn::nodes::Value::number(30)}));
    CHECK(g.setValue(n, "Form", dn::nodes::Data{dn::nodes::Value::text("ribbon rise=1 width=1.1 thickness=0.9")}));
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* st = g.state(n);
    CHECK(st && st->error.empty());
    if (st && !st->error.empty()) std::printf("    %s\n", st->error.c_str());
    if (st && st->error.empty()) {
        bool glass = false, skin = false;
        for (const auto& k : st->outputs[1]) {
            if (const std::string* t = k.asText()) glass = glass || *t == "glass", skin = skin || *t == "skin";
        }
        CHECK(glass && skin);
    }
    CHECK(g.setValue(n, "Form", dn::nodes::Data{dn::nodes::Value::text("ribbon colour=1")}));
    dn::nodes::Evaluator ev2(g);
    ev2.runAll(ctx);
    st = g.state(n);
    CHECK(st && has(st->error, "Form: the form has no \"colour\""));
}

TEST(curved_59e_intent_mass)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    // As said, on a size from the words: a twisted tower.
    Answer a = intent(doc, R"({"say": "a tower twisted 30 degrees, 30 x 30 m, 60 m tall"})");
    CHECK(a.ok());
    CHECK(hasLine(a.lines, "twist 30 degrees") &&hasLine(a.lines, "MassForm Ops=\"twist 30\"") && hasLine(a.lines, "60000 high"));
    CHECK(!a.made.empty());
    int masses = 0;
    for (const auto& o : doc.objects()) masses += o.name.rfind("Mass / mass", 0) == 0 ? 1 : 0;
    CHECK(masses == 1);
    CHECK(hasLine(a.notes, "building=true"));
    // Asked back: nothing made.
    const size_t before = doc.objects().size();
    a = intent(doc, R"({"say": "a sloped roof", "size": [20000, 12000]})");
    CHECK(!a.ok() && has(a.error, "ask: what kind of sloped roof") && has(a.error, "candidates") && doc.objects().size() == before);
    // The candidate's arguments win: ops= given.
    a = intent(doc, R"({"say": "a sloped roof", "ops": "ramp 1:6 toward=N", "size": [20000, 12000], "at": [50000, 0], "height": 9000})");
    CHECK(a.ok() && hasLine(a.lines, "not walkable"));
    // No footprint selected, no size: asked which (the masses just made are left selected: a footprint too).
    doc.setSelection({});
    a = intent(doc, R"({"say": "lean 10 degrees north"})");
    CHECK(!a.ok() && has(a.error, "on which footprint"));
    // Nothing read: the phrases known are listed.
    a = intent(doc, R"({"say": "something nice"})");
    CHECK(!a.ok() && has(a.error, "Say it like") && has(a.error, "twisted 30 degrees"));

    // A walkable sloped roof made a building in one call; the building's railings on the slope.
    dn::Document d2;
    d2.setUnits(ON::LengthUnitSystem::Millimeters);
    a = intent(d2, R"({"say": "housing with a walkable sloped roof rising north, 30 x 16 m, 2 storeys", "building": true, "floors": false})");
    CHECK(a.ok());
    CHECK(hasLine(a.lines, "(walkable)") && hasLine(a.lines, "building (BuildingFromMass"));
    int walls = 0, rails = 0;
    for (const auto& o : d2.objects()) {
        walls += o.name.find("/ wall") != std::string::npos ? 1 : 0;
        rails += o.name.find("railing") != std::string::npos ? 1 : 0;
    }
    CHECK(walls > 0 && rails > 0);
    // The building alone on the only mass there.
    dn::Document d3;
    d3.setUnits(ON::LengthUnitSystem::Meters);
    a = intent(d3, R"({"say": "a mass leaning 12 degrees east", "size": [24, 16], "height": 18, "storeys": 5})");
    CHECK(a.ok());
    a = intent(d3, R"({"say": "make this mass a building", "floors": false})");
    CHECK(a.ok() && hasLine(a.lines, "building (BuildingFromMass"));
}

TEST(curved_59e_check)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    // A twisted tower: fair, no tight radius, panels cold-bent or flat; no sloped roof.
    Answer a = intent(doc, R"({"ops": "twist 30", "size": [24, 24], "height": 48, "storeys": 12})");
    CHECK(a.ok() && !a.made.empty());
    const dn::ObjectId tower = a.made.empty() ? 0 : a.made[0];
    dn::CheckRequest q;
    q.ids = {tower};
    q.checks = {"curved"};
    dn::Info r = dn::runChecks(doc, q);
    for (const char* k : {"fairness", "min_radius", "panels", "headroom", "walkable_roof"}) {
        CHECK(item(r, k) != nullptr);
        if (verbose() || !item(r, k)) std::printf("    %s: %s %s\n", k, passOf(item(r, k)) ? "pass" : "FAIL", summaryOf(item(r, k)).c_str());
    }
    CHECK(passOf(item(r, "fairness")) && passOf(item(r, "min_radius")) && passOf(item(r, "headroom")));
    CHECK(passOf(item(r, "walkable_roof")) && has(summaryOf(item(r, "walkable_roof")), "no sloped roof"));
    const dn::Info* p = item(r, "panels");
    CHECK(p && p->get("cold_bent") && p->get("cold_bent")->number > 0);
    // A tighter bend limit makes the twisted panels folded: failed, and by how much.
    dn::CurvedLimits L;
    L.bendLimit = 0.01;
    q.curved = L;
    r = dn::runChecks(doc, q);
    CHECK(!passOf(item(r, "panels")) && has(summaryOf(item(r, "panels")), "over the 0 % allowed by"));
    // A walkable ramp with no building: no railing (fails); a steep one is not walkable (passes, said), unless asked.
    a = intent(doc, R"({"ops": "ramp 1:14 toward=N", "size": [30, 16], "at": [60, 0], "height": 8})");
    CHECK(a.ok());
    const dn::ObjectId ramp = a.made.empty() ? 0 : a.made[0];
    q = dn::CheckRequest{};
    q.ids = {ramp};
    q.checks = {"curved"};
    r = dn::runChecks(doc, q);
    CHECK(!passOf(item(r, "walkable_roof")) && has(summaryOf(item(r, "walkable_roof")), "walkable") && has(summaryOf(item(r, "walkable_roof")), "no railing"));
    a = intent(doc, R"({"ops": "ramp 1:4 toward=N", "size": [30, 16], "at": [120, 0], "height": 10})");
    const dn::ObjectId steep = a.made.empty() ? 0 : a.made[0];
    q.ids = {steep};
    r = dn::runChecks(doc, q);
    CHECK(passOf(item(r, "walkable_roof")) && has(summaryOf(item(r, "walkable_roof")), "not walkable: steeper than 1:12 by"));
    L = dn::CurvedLimits{};
    L.walkable = true;
    L.storeyHeight = 3.5;  // card 59G: with no building the storeys are measured only when asked for
    q.curved = L;
    r = dn::runChecks(doc, q);
    CHECK(!passOf(item(r, "walkable_roof")));
    // Low headroom under the steep roof: the low share said against the limit.
    CHECK(item(r, "headroom") && has(summaryOf(item(r, "headroom")), "under 2.2 clear"));
    // The building on the walkable ramp: the railings found; checked by a building piece's id.
    dn::Document d2;
    d2.setUnits(ON::LengthUnitSystem::Meters);
    a = intent(d2, R"({"ops": "ramp 1:14 toward=N", "size": [30, 16], "height": 8, "building": true, "floors": false})");
    CHECK(a.ok());
    dn::ObjectId piece = 0;
    for (const auto& o : d2.objects())
        if (o.name.rfind("Building /", 0) == 0 && !piece) piece = o.id;
    q = dn::CheckRequest{};
    q.ids = {piece};
    q.checks = {"curved"};
    r = dn::runChecks(d2, q);
    CHECK(passOf(item(r, "walkable_roof")) && has(summaryOf(item(r, "walkable_roof")), "railings (") && has(summaryOf(item(r, "walkable_roof")), "open edge (100 %)"));
    if (!passOf(item(r, "walkable_roof"))) std::printf("    %s\n", summaryOf(item(r, "walkable_roof")).c_str());
    CHECK(has(summaryOf(item(r, "headroom")), "(the building's storeys)"));
    // The whole model: the hidden mass found through its building.
    q.ids.clear();
    r = dn::runChecks(d2, q);
    CHECK(item(r, "walkable_roof") != nullptr);
}
