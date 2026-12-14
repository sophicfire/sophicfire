// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50D (docs/commands/batch50_components.md "50D", docs/commands/components.md section 9): doors and windows said the
// way an architect says them (intent op=openings, English and Chinese), turned into placements; what is not clear asked
// back with the candidates; refusals with the nearest that fits; read_building's components (type, host, placement,
// each type's window-to-wall ratio); get_object's type name; describe_component with the document.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/BoundingBox.h"
#include "core/DirectEdit.h"
#include "core/History.h"
#include "core/PartsByIndex.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Placement.h"
#include "core/arch/PlacementIntent.h"
#include "core/arch/PlacementModel.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace pl = dn::place;
namespace pd = dn::place::detail;
namespace say = dn::place::say;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t = 1e-3) { return std::abs(a - b) <= t; }

dn::json::Value J(const std::string& text)
{
    std::string why;
    auto v = dn::json::parse(text, &why);
    if (!v) std::printf("  bad JSON in the test: %s\n", why.c_str());
    return v ? *v : dn::json::Value::object();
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
        player.play(dn::commandFileLines("PlaceComponent Type=arch-window Mode=Facade From=Corner Panel=Flat Escape"), "reset");
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        return out;
    }
    // intent op=openings, one undo step as the window runs it.
    dn::arch::intent::Answer place(const std::string& args)
    {
        doc.beginUndo("[AI] intent openings");
        dn::arch::intent::Answer a = dn::arch::intent::run(doc, "openings", J(args));
        doc.endUndo();
        if (std::getenv("DN50D_VERBOSE")) {
            std::printf("> place %s\n", args.c_str());
            if (!a.ok()) std::printf("  error: %s\n", a.error.c_str());
            for (const auto& l : a.lines) std::printf("  %s\n", l.c_str());
            for (const auto& l : a.notes) std::printf("  note: %s\n", l.c_str());
        }
        return a;
    }
};

dn::ObjectId addBox(dn::Document& doc, double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    doc.beginUndo("box");
    const dn::ObjectId id = doc.add(*b);
    doc.endUndo();
    return id;
}

// A "D" in plan: a straight south side from (0, 0) to (2r, 0), a half circle round the north; h high.
dn::ObjectId addD(dn::Document& doc, double r, double h)
{
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 0), P(2 * r, 0)));
    ON_Arc arc(P(2 * r, 0), P(r, r), P(0, 0));
    pc.Append(new ON_ArcCurve(arc));
    std::unique_ptr<ON_Extrusion> e(ON_Extrusion::CreateFrom3dCurve(pc, &ON_xy_plane, h, true));
    doc.beginUndo("D");
    const dn::ObjectId id = e ? doc.add(*e) : 0;
    doc.endUndo();
    return id;
}

// A round tower (no corners).
dn::ObjectId addTower(dn::Document& doc, double r, double h)
{
    ON_ArcCurve c(ON_Circle(ON_xy_plane, r));
    std::unique_ptr<ON_Extrusion> e(ON_Extrusion::CreateFrom3dCurve(c, &ON_xy_plane, h, true));
    doc.beginUndo("tower");
    const dn::ObjectId id = e ? doc.add(*e) : 0;
    doc.endUndo();
    return id;
}

pd::Instance inst(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o && o->geometry ? pd::instanceOf(*o->geometry).value_or(pd::Instance()) : pd::Instance();
}

std::string all(const dn::arch::intent::Answer& a)
{
    std::string s = a.error;
    for (const auto& l : a.lines) s += "\n" + l;
    for (const auto& l : a.notes) s += "\nnote: " + l;
    return s;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------- reading words

TEST(components_50d_parse_english)
{
    const say::Phrase p = say::parse(nullptr, "Third floor, south facade, 1.2 m from the left corner, full-height window A", 1);
    CHECK(p.storey && *p.storey == 3);
    CHECK(p.side == "S");
    CHECK(p.fromCorner && near(*p.fromCorner, 1200) && !p.fromRight);
    CHECK(p.fullHeight && p.window && !p.roof);
    CHECK(p.tag == "A");
    CHECK(p.typeWord == "facade-french");
    const say::Phrase q = say::parse(nullptr, "one every 3.6 m along this curved wall", 1);
    CHECK(q.spacing && near(*q.spacing, 3600) && q.curved && !q.count);
    const say::Phrase r = say::parse(nullptr, "two skylights on the roof", 1);
    CHECK(r.roof && r.count && *r.count == 2);
    const say::Phrase s = say::parse(nullptr, "2nd floor east side, 900 mm from the right end, 1500 x 1800 door", 1);
    CHECK(s.storey && *s.storey == 2 && s.side == "E" && s.fromCorner && near(*s.fromCorner, 900) && s.fromRight);
    CHECK(s.width && near(*s.width, 1500) && s.height && near(*s.height, 1800) && s.door && s.typeWord == "arch-door");
    const say::Phrase t = say::parse(nullptr, "top floor, north-west elevation, sill 600, storey height 3.3 m, ribbon windows", 1);
    CHECK(t.top && t.side == "NW" && t.sill && near(*t.sill, 600) && t.storeyHeight && near(*t.storeyHeight, 3300) && t.typeWord == "facade-ribbon");
    // A model in metres: 1.2 m is 1.2.
    const say::Phrase u = say::parse(nullptr, "1.2 m from the left corner", 0.001);
    CHECK(u.fromCorner && near(*u.fromCorner, 1.2, 1e-9));
    // A bare small number in a millimetre model is read as metres, and said.
    const say::Phrase v = say::parse(nullptr, "1.5 from the left corner", 1);
    CHECK(v.fromCorner && near(*v.fromCorner, 1500) && !v.notes.empty());
}

TEST(components_50d_parse_chinese)
{
    const say::Phrase p = say::parse(nullptr, "三层南立面，离左角 1.2 米，落地窗 A", 1);
    CHECK(p.storey && *p.storey == 3);
    CHECK(p.side == "S");
    CHECK(p.fromCorner && near(*p.fromCorner, 1200) && !p.fromRight);
    CHECK(p.fullHeight && p.tag == "A" && p.typeWord == "facade-french");
    const say::Phrase q = say::parse(nullptr, "这面曲墙每 3.6 米一扇", 1);
    CHECK(q.spacing && near(*q.spacing, 3600) && q.curved && !q.count);
    // A count with the size between it and the noun (a scoring run's words).
    const say::Phrase c4 = say::parse(nullptr, "南立面二层开 4 扇 1.5 × 1.8 米的窗，窗台 0.9 米，第一扇的左边离左角 2 米，中到中间距 5 米", 1);
    CHECK(c4.count && *c4.count == 4 && c4.spacing && near(*c4.spacing, 5000) && c4.fromCorner && near(*c4.fromCorner, 2000));
    CHECK(c4.storey && *c4.storey == 2 && c4.sill && near(*c4.sill, 900) && c4.width && near(*c4.width, 1500));
    const say::Phrase r = say::parse(nullptr, "屋顶上两个天窗", 1);
    CHECK(r.roof && r.count && *r.count == 2);
    const say::Phrase s = say::parse(nullptr, "第十二层东立面，距右端900毫米，宽1500，高2100的门", 1);
    CHECK(s.storey && *s.storey == 12 && s.side == "E" && s.fromCorner && near(*s.fromCorner, 900) && s.fromRight);
    CHECK(s.width && near(*s.width, 1500) && s.height && near(*s.height, 2100) && s.door);
    const say::Phrase t = say::parse(nullptr, "首层北面，窗台高 600，层高 3.3 米，带形窗", 1);
    CHECK(t.storey && *t.storey == 1 && t.side == "N" && t.sill && near(*t.sill, 600) && t.storeyHeight && near(*t.storeyHeight, 3300));
    CHECK(t.typeWord == "facade-ribbon");
    // A 49B alias in the words names its type.
    dn::Document gdoc;
    const say::Phrase g = say::parse(&gdoc,"二层南立面一扇尖拱窗", 1);
    CHECK(g.storey && *g.storey == 2 && !g.named.empty());
}

// ---------------------------------------------------------------------------------------------------- placing

TEST(components_50d_box_third_floor_window_a)
{
    for (const bool chinese : {false, true}) {
        Session s;
        const dn::ObjectId box = addBox(s.doc, 0, 0, 0, 12000, 8000, 9000);
        CHECK(has(s.line("ComponentType Duplicate=facade-french As=window-a Name=Window_A"), "window-a"));
        const std::string words = chinese ? "三层南立面，离左角 1.2 米，落地窗 A" : "third floor, south facade, 1.2 m from the left corner, full-height window A";
        const auto a = s.place("{\"say\": \"" + words + "\"}");
        CHECK(a.ok());
        if (!a.ok()) std::printf("  %s\n", all(a).c_str());
        CHECK(a.made.size() == 1);
        if (a.made.empty()) continue;
        const pd::Instance i = inst(s.doc, a.made[0]);
        CHECK(i.type == "window-a");
        CHECK(i.at.mode == pl::Mode::Facade && i.at.corner == 0 && i.at.piece == 0);
        CHECK(near(i.at.s, 1200 + 600));  // the near edge 1.2 m from the corner: its middle half its width further
        CHECK(near(i.at.z, 6000));        // storey 3 of 3000 (said: no levels), full height from the floor
        CHECK(near(i.h, 2500) && near(i.w, 1200));
        CHECK(i.state == "cut");
        // It faces south, near the south-west corner.
        CHECK(near(i.frame.origin.y, 0, 1) && near(i.frame.origin.x, 1800, 1) && i.frame.zaxis.y < -0.99);
        CHECK(has(all(a), "storeys of 3000 were taken"));
        CHECK(has(all(a), "read: "));
        // get_object's placement names the type.
        const dn::Info d = pl::details(s.doc, *s.doc.find(a.made[0]));
        CHECK(d.get("type_name") && d.get("type_name")->text == "Window A");
        CHECK(d.get("facing") && d.get("facing")->text == "S");
        CHECK(d.get("host") && d.get("host")->get("id") && near(d.get("host")->get("id")->number, double(box)));
    }
}

TEST(components_50d_levels_and_right_corner)
{
    Session s;
    s.doc.beginUndo("levels");
    dn::arch::addLevels(s.doc, 3, 0, 3300);
    s.doc.endUndo();
    addBox(s.doc, 0, 0, 0, 12000, 8000, 9900);
    // Storey 2 on the 35A levels: Z above Level 2, measured from the east facade's right end.
    const auto a = s.place(R"({"say": "2nd floor, east facade, 1 m from the right corner", "width": 1000, "height": 1400})");
    CHECK(a.ok());
    if (a.made.empty()) {
        std::printf("  %s\n", all(a).c_str());
        return;
    }
    const pd::Instance i = inst(s.doc, a.made[0]);
    CHECK(!i.at.level.empty() && near(i.at.z, 900));  // the type's sill above Level 2
    CHECK(i.at.corner == 1);                          // the east face starts at the south-east corner
    CHECK(near(i.at.s, 8000 - 1000 - 500));
    CHECK(near(i.frame.origin.z, 3300 + 900, 1) && i.frame.zaxis.x > 0.99);
    // Too many storeys: asked back with the levels.
    const auto b = s.place(R"({"say": "fifth floor, north facade"})");
    CHECK(!b.ok() && has(b.error, "ask:") && has(b.error, "3 levels"));
}

TEST(components_50d_curved_wall_every_3600)
{
    Session s;
    const dn::ObjectId d = addD(s.doc, 10000, 6000);
    CHECK(d != 0);
    const auto a = s.place(R"({"say": "one every 3.6 m along this curved wall"})");
    CHECK(a.ok());
    if (!a.ok()) std::printf("  %s\n", all(a).c_str());
    // The half circle is 31416 long: 9 windows 3600 apart, centred, each 900 clear of the corners at least.
    CHECK(a.made.size() == 9);
    double lastS = -1;
    bool apart = true, curvedSide = true;
    for (dn::ObjectId id : a.made) {
        const pd::Instance i = inst(s.doc, id);
        curvedSide = curvedSide && i.at.corner == 1 && i.frame.zaxis.y > -0.5;
        if (lastS >= 0) apart = apart && near(i.at.s - lastS, 3600, 1e-6);
        lastS = i.at.s;
    }
    CHECK(curvedSide && apart);
    // Chinese, on a fresh one.
    Session c;
    addD(c.doc, 10000, 6000);
    const auto b = c.place(R"({"say": "这面曲墙每 3.6 米一扇"})");
    CHECK(b.ok() && b.made.size() == 9);
}

TEST(components_50d_skylights)
{
    Session s;
    addBox(s.doc, 0, 0, 0, 12000, 8000, 6000);
    const auto a = s.place(R"({"say": "two skylights on the roof", "width": 1000, "height": 1000})");
    CHECK(a.ok() && a.made.size() == 2);
    if (a.made.size() == 2) {
        const pd::Instance i = inst(s.doc, a.made[0]), j = inst(s.doc, a.made[1]);
        CHECK(i.at.mode == pl::Mode::Plan && j.at.mode == pl::Mode::Plan);
        CHECK(near(i.at.x, 3000) && near(j.at.x, 9000) && near(i.at.y, 4000));
        CHECK(i.frame.zaxis.z > 0.99);
    }
    Session c;
    addBox(c.doc, 0, 0, 0, 12000, 8000, 6000);
    const auto b = c.place(R"({"say": "屋顶上两个天窗"})");
    CHECK(b.ok() && b.made.size() == 2);
}

TEST(components_50d_asks_back)
{
    Session s;
    addBox(s.doc, 0, 0, 0, 12000, 8000, 9000);
    addBox(s.doc, 20000, 0, 0, 30000, 8000, 9000);
    // Two hosts, none selected: which one?
    auto a = s.place(R"({"say": "south facade, 1.2 m from the left corner"})");
    CHECK(!a.ok() && has(a.error, "ask: which host?") && has(a.error, "host=1") && has(a.error, "host=2"));
    CHECK(s.doc.objects().size() == 2);
    // A tag no type has: the document's types and how to make one.
    a = s.place(R"({"host": 1, "say": "south facade, window B"})");
    CHECK(!a.ok() && has(a.error, "no component type is called B") && has(a.error, "Duplicate="));
    // Two types tagged A: which one?
    s.line("ComponentType Duplicate=facade-french As=tall-a Name=Tall_A");
    s.line("ComponentType Duplicate=arch-window As=small-a Name=Small_A");
    a = s.place(R"({"host": 1, "say": "south facade, window A"})");
    CHECK(!a.ok() && has(a.error, "which type is A") && has(a.error, "tall-a") && has(a.error, "small-a"));
    // A side with no words for where on a many-sided section: which facade?
    a = s.place(R"({"host": 1, "say": "a window"})");
    CHECK(!a.ok() && has(a.error, "which facade?") && has(a.error, "corner=0"));
    // A round tower has no corner to measure from.
    Session t;
    addTower(t.doc, 8000, 12000);
    a = t.place(R"({"say": "south side, 1.2 m from the left corner"})");
    CHECK(!a.ok() && has(a.error, "round, with no corner"));
    // Without the distance it goes where the tower looks south.
    a = t.place(R"({"say": "south side"})");
    CHECK(a.ok() && a.made.size() == 1);
    if (!a.made.empty()) CHECK(inst(t.doc, a.made[0]).frame.zaxis.y < -0.99);
    // An L-shaped host has two runs looking south: which one?
    Session l;
    {
        ON_3dPointArray pl0;
        for (const ON_3dPoint& q : {P(0, 0), P(20000, 0), P(20000, 8000), P(8000, 8000), P(8000, 20000), P(0, 20000), P(0, 0)}) pl0.Append(q);
        ON_PolylineCurve c(pl0);
        std::unique_ptr<ON_Extrusion> e(ON_Extrusion::CreateFrom3dCurve(c, &ON_xy_plane, 9000, true));
        l.doc.beginUndo("L");
        l.doc.add(*e);
        l.doc.endUndo();
    }
    a = l.place(R"({"say": "north facade, 1 m from the left corner"})");
    CHECK(!a.ok() && has(a.error, "2 runs looking N"));
}

TEST(components_50d_refused_with_nearest)
{
    Session s;
    addBox(s.doc, 0, 0, 0, 12000, 8000, 9000);
    // 0.1 m from the corner is nearer than 300: refused, with the nearest that fits as options to type.
    const auto a = s.place(R"({"say": "south facade, 0.1 m from the left corner", "width": 1200, "height": 1500})");
    CHECK(!a.ok() && has(a.error, "nothing was placed") && has(a.error, "corner") && has(a.error, "nearest that fits: S="));
    CHECK(s.doc.objects().size() == 1);
    // In a row, the ones that fit are placed and the rest said.
    const auto b = s.place(R"({"say": "south facade, 1 m from the left corner, five windows 3 m apart", "width": 2000, "height": 1500})");
    CHECK(b.ok() && b.made.size() == 4);
    CHECK(has(all(b), "refused at S="));
}

TEST(components_50d_reading_and_wwr)
{
    Session s;
    addBox(s.doc, 0, 0, 0, 12000, 8000, 9000);
    s.line("ComponentType Duplicate=facade-french As=window-a Name=Window_A");
    CHECK(s.place(R"({"say": "ground floor, south facade, three windows 3 m apart, 1 m from the left corner", "width": 1200, "height": 1500})").ok());
    CHECK(s.place(R"({"say": "second floor, south facade, 1 m from the left corner, window A", "width": 1200, "height": 2500})").ok());
    CHECK(s.place(R"({"say": "two skylights on the roof", "width": 1000, "height": 1000})").ok());
    CHECK(say::anyPlaced(s.doc));
    const dn::Info r = say::reading(s.doc);
    CHECK(r.kind == dn::Info::Kind::Map);
    if (r.kind != dn::Info::Kind::Map) return;
    CHECK(r.get("count") && near(r.get("count")->number, 6));
    CHECK(r.get("facade_m2") && near(r.get("facade_m2")->number, 2 * (12 + 8) * 9, 0.5));
    const dn::Info* bt = r.get("by_type");
    CHECK(bt && bt->list.size() == 2);
    bool sawA = false, sawW = false;
    for (const dn::Info& e : bt ? bt->list : std::vector<dn::Info>{}) {
        const std::string t = e.get("type")->text;
        if (t == "window-a") {
            sawA = true;
            CHECK(near(e.get("count")->number, 1) && near(e.get("wwr")->number, 1.2 * 2.5 / 360, 1e-4));
            CHECK(e.get("type_name")->text == "Window A");
            const dn::Info& side = e.get("sides")->list.at(0);
            CHECK(side.get("side")->text == "S" && near(side.get("wwr")->number, 1.2 * 2.5 / (12 * 9), 1e-3));
        }
        if (t == "arch-window") {
            sawW = true;
            CHECK(near(e.get("count")->number, 5) && e.get("on_roof") && near(e.get("on_roof")->number, 2));
            CHECK(near(e.get("wwr")->number, 3 * 1.2 * 1.5 / 360, 1e-4));
        }
    }
    CHECK(sawA && sawW);
    const dn::Info* rows = r.get("rows");
    CHECK(rows && rows->list.size() == 6 && rows->list[0].get("s") && rows->list[0].get("host"));
}

TEST(components_50d_type_change_and_host_change)
{
    Session s;
    const dn::ObjectId box = addBox(s.doc, 0, 0, 0, 12000, 8000, 9000);
    s.line("ComponentType Duplicate=facade-french As=window-a Name=Window_A");
    const auto a = s.place(R"({"say": "south facade, every 3 m, window A", "width": 1200, "height": 2000})");
    CHECK(a.ok() && a.made.size() >= 3);
    // The type changed: every one made again.
    const std::string said = s.line("ComponentType Edit=window-a FrameWidth=120");
    if (!has(said, std::to_string(a.made.size()) + " objects using it made again")) std::printf("  said: %s\n", said.c_str());
    CHECK(has(said, std::to_string(a.made.size()) + " objects using it made again"));
    // The host made deeper (moved north side): the windows stay at their S, Z on the south face.
    std::vector<double> before;
    for (dn::ObjectId id : a.made) before.push_back(inst(s.doc, id).at.s);
    s.doc.beginUndo("scale");
    ON_Xform xf = ON_Xform::ScaleTransformation(ON_Plane::World_xy, 1.0, 1.5, 1.0);
    dn::Object o = *s.doc.find(box);
    std::unique_ptr<ON_Geometry> g(o.geometry->Duplicate());
    g->Transform(xf);
    s.doc.replace(box, *g);
    s.doc.endUndo();
    for (size_t k = 0; k < a.made.size(); ++k) {
        const pd::Instance i = inst(s.doc, a.made[k]);
        CHECK(i.state == "cut" && near(i.at.s, before[k]) && near(i.frame.origin.y, 0, 1));
    }
}

TEST(components_50d_describe_with_document)
{
    Session s;
    s.line("ComponentType Duplicate=facade-french As=window-a Name=Window_A");
    bool err = false;
    std::string t = say::describe(s.doc, "window-a", "", false, err);
    CHECK(!err && has(t, "duplicated from facade-french") && has(t, "can be placed: yes") && has(t, "in the library: kind window"));
    t = say::describe(s.doc, "Window_A", "", false, err);  // by its name
    CHECK(!err && has(t, "window-a: Window A"));
    t = say::describe(s.doc, "", "window", false, err);
    CHECK(!err && has(t, "* window-a") && has(t, "facade-french"));
    t = say::describe(s.doc, "stair-straight", "", false, err);
    CHECK(!err && has(t, "can be placed: no"));
    t = say::describe(s.doc, "arch-windw", "", false, err);
    CHECK(err && has(t, "did you mean"));
    // A 49B style window by an alias: its family and the others in it.
    t = say::describe(s.doc, "gothic-window", "", false, err);
    CHECK(!err && has(t, "family") && has(t, "others"));
}

TEST(components_50d_options_per_run)
{
    // intent op=openings keeps nothing between calls: a second call with fewer words does not take the first one's.
    Session s;
    addBox(s.doc, 0, 0, 0, 12000, 8000, 9000);
    const auto a = s.place(R"({"say": "third floor, south facade, 1.2 m from the left corner", "width": 1200, "height": 1500})");
    CHECK(a.ok());
    const auto b = s.place(R"({"say": "north facade, 1.2 m from the left corner", "width": 1200, "height": 1500})");
    CHECK(b.ok() && !b.made.empty());
    if (!b.made.empty()) CHECK(near(inst(s.doc, b.made[0]).at.z, 900));  // the ground floor, the type's sill
}

TEST(components_50d_host_pushed_with_openings)
{
    // A host with three windows cut in it, its back pushed 6 m and its roof 3 m (push_face: the cut geometry edited):
    // its openings are filled before it is read again, so every window keeps its S and Z (before, all but the first
    // were "round a corner": the section walked round the reveals).
    Session s;
    const dn::ObjectId box = addBox(s.doc, 0, 0, 0, 20000, 10000, 9000);
    for (const char* sv : {"3000", "9000", "15000"})
        s.line(std::string("PlaceComponent Type=arch-window Host=1 Mode=Facade Corner=0 S=") + sv + " Z=3900 Width=1500 Height=1600");
    std::vector<dn::ObjectId> wins;
    for (const auto& o : s.doc.objects())
        if (pl::isPlaced(o)) wins.push_back(o.id);
    CHECK(wins.size() == 3);
    auto faceLooking = [&](const ON_3dVector& n) {
        const ON_Brep* b = ON_Brep::Cast(s.doc.find(box)->geometry.get());
        int best = -1;
        double size = 0;
        for (int i = 0; b && i < b->m_F.Count(); ++i) {
            ON_3dPoint p;
            ON_3dVector du, dv, fn;
            const ON_BrepFace& f = b->m_F[i];
            if (!f.EvNormal(f.Domain(0).Mid(), f.Domain(1).Mid(), p, du, dv, fn)) continue;
            if (f.m_bRev) fn = -fn;
            const ON_BoundingBox bb = f.BoundingBox();
            const double d = (bb.m_max - bb.m_min).Length();
            if (fn * n > 0.99 && d > size) size = d, best = i;
        }
        return best;
    };
    const std::vector<std::pair<ON_3dVector, double>> pushes = {{ON_3dVector(0, 1, 0), 6000}, {ON_3dVector(0, 0, 1), 3000}};
    for (const auto& [n, d] : pushes) {
        const int f = faceLooking(n);
        CHECK(f >= 0);
        s.doc.beginUndo("push");
        const dn::FaceDragApplied r = dn::pushFaces(s.doc, box, {f}, d, dn::PushBoolean::None);
        s.doc.endUndo();
        CHECK(r.changed == 1);
        for (size_t k = 0; k < wins.size(); ++k) {
            const pd::Instance i = inst(s.doc, wins[k]);
            if (i.state != "cut") std::printf("  window %zu: %s %s\n", k, i.state.c_str(), i.why.c_str());
            CHECK(i.state == "cut" && near(i.frame.origin.y, 0, 1) && near(i.frame.origin.z, 3900, 1));
        }
    }
    const ON_BoundingBox bb = dn::objectBox(s.doc, *s.doc.find(box));
    if (!near(bb.m_max.y, 16000, 1) || !near(bb.m_max.z, 12000, 1)) std::printf("  box to %g %g %g\n", bb.m_max.x, bb.m_max.y, bb.m_max.z);
    CHECK(near(bb.m_max.y, 16000, 1) && near(bb.m_max.z, 12000, 1));
}
