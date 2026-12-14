// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C3 (docs/commands/batch74_design_moves_library.md, "74C3 完成"): repeat_unit. Each arrangement on a test unit
// through Building Rules (the arch.building node, as ArchStyle and apply_move run it): the units counted, each a
// building of its own, every piece a closed solid, no two units overlapping, the steps and spacings within what was
// asked, the same seed the same place and another seed another; metres and millimetres alike; a terrain followed; the
// mass's own tag; the covered walk; the measures; the words of a brief.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/Terrain.h"
#include "core/TerrainField.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/RepeatUnit.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/MassGroup.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "testing.h"

namespace at = dn::nodes::attr;
namespace rp = dn::arch::repeat;
namespace dm = dn::arch::design_moves;
namespace bld = dn::arch::building;
using Json = dn::json::Value;

namespace {

std::shared_ptr<const ON_Geometry> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

struct Piece {
    std::string part, kind;
    int unitNo = -1, building = -1, storey = 0;
    ON_BoundingBox bb;
    std::shared_ptr<const ON_Geometry> geometry;
    bool solid = false, valid = false;
};

std::string textOf(const at::AttrPtr& a, const char* name)
{
    const at::Column* c = a ? a->find(name) : nullptr;
    return c && c->domain == at::Domain::Detail && c->size() == 1 && c->type == at::AType::Text ? c->txt[0] : std::string();
}
double numberOf(const at::AttrPtr& a, const char* name, double fallback = 0)
{
    const at::Column* c = a ? a->find(name) : nullptr;
    return c && c->domain == at::Domain::Detail && c->size() == 1 ? c->numberAt(0) : fallback;
}

struct Run {
    bool ok = false;
    std::string error;
    std::vector<std::string> warnings;
    std::vector<Piece> pieces;
    std::vector<std::shared_ptr<const ON_Geometry>> masses;
    long long buildings = 0;
    double metre = 1;
};

// The masses through the arch.building node in the style (JSON text), in a model of these units; `doc` a model with
// more in it (a terrain, the masses as objects); `massAttr` the masses' repeat attribute.
Run run(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, const std::string& style, double metre = 1, dn::Document* doc = nullptr,
        const std::string& massAttr = {})
{
    Run out;
    out.masses = masses;
    out.metre = metre;
    dn::Document own;
    dn::Document& model = doc ? *doc : own;
    if (!doc) model.setUnits(metre == 1000 ? ON::LengthUnitSystem::Millimeters : ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    const dn::nodes::NodeId n = g.add("arch.building");
    dn::nodes::Data data;
    for (const auto& m : masses) {
        if (massAttr.empty()) {
            data.push_back(dn::nodes::Value::geometry(m));
            continue;
        }
        auto attrs = std::make_shared<at::Attributes>();
        const dn::nodes::Value v = dn::nodes::Value::text(massAttr);
        attrs->columns.push_back(at::makeColumn("repeat", at::Domain::Detail, at::AType::Text, 1, &v));
        data.push_back(dn::nodes::Value::geometry(at::withAttributes(m, attrs)));
    }
    g.setValue(n, "Masses", data);
    g.setValue(n, "Detail", dn::nodes::Data{dn::nodes::Value::text("simple")});
    g.setValue(n, "Unit Plans", dn::nodes::Data{dn::nodes::Value::text("off")});
    if (!style.empty()) g.setValue(n, "Style", dn::nodes::Data{dn::nodes::Value::text(style)});
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* s = g.state(n);
    if (!s) return out.error = "no state", out;
    out.error = s->error;
    out.warnings = s->warnings;
    if (!s->error.empty()) return out;
    out.ok = true;
    if (!s->outputs[9].empty())
        if (const long long* b = s->outputs[9][0].asInteger()) out.buildings = *b;
    for (const dn::nodes::Data& d : s->outputs)
        for (const dn::nodes::Value& v : d) {
            const auto* gp = v.asGeometry();
            if (!gp || !*gp) continue;
            const at::AttrPtr a = at::attributesOf(v);
            Piece p;
            p.part = textOf(a, "part");
            if (p.part.empty()) continue;
            p.kind = textOf(a, "kind");
            p.unitNo = int(numberOf(a, "unit_no", -1));
            p.building = int(numberOf(a, "building", -1));
            p.storey = int(numberOf(a, "storey", 0));
            p.geometry = at::bareGeometry(*gp);
            p.bb = p.geometry->BoundingBox();
            if (const ON_Brep* br = ON_Brep::Cast(p.geometry.get())) p.solid = br->IsSolid(), p.valid = br->IsValid();
            out.pieces.push_back(std::move(p));
        }
    return out;
}

std::string styleWith(const std::string& repeat) { return "{\"id\": \"t74c3\", \"parent\": \"neutral\", \"repeat\": " + repeat + "}"; }

bool allSolid(const Run& r)
{
    int bad = 0;
    for (const Piece& p : r.pieces)
        if (p.part != "glass" && (!p.solid || !p.valid)) {  // panes are surfaces in Building Rules, as on any building
            if (bad++ < 4) std::printf("    piece %s %s (unit %d) not a closed valid solid\n", p.part.c_str(), p.kind.c_str(), p.unitNo);
        }
    return bad == 0;
}

// Each unit's plan (its ground storey's slabs and walls, walkways left out) as a box per unit number, its foot.
struct UnitBox {
    std::vector<ON_2dPoint> pts;
    double foot = 1e300, top = -1e300;
};
std::map<int, UnitBox> unitsOf(const Run& r)
{
    std::map<int, UnitBox> u;
    for (const Piece& p : r.pieces) {
        if (p.unitNo <= 0) continue;
        UnitBox& b = u[p.unitNo];
        b.foot = std::min(b.foot, p.bb.m_min.z), b.top = std::max(b.top, p.bb.m_max.z);
        if (p.part != "slab" || p.storey != 0) continue;
        if (const ON_Brep* br = ON_Brep::Cast(p.geometry.get()))
            for (int i = 0; i < br->m_V.Count(); ++i) b.pts.push_back(ON_2dPoint(br->m_V[i].point.x, br->m_V[i].point.y));
    }
    return u;
}
bld::Ring hullOf(std::vector<ON_2dPoint> pts)
{
    std::sort(pts.begin(), pts.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    auto cr = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<ON_2dPoint> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cr(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cr(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k > 1 ? k - 1 : k);
    return h;
}
ON_2dPoint middle(const UnitBox& b)
{
    ON_2dPoint c(0, 0);
    for (const auto& p : b.pts) c = c + ON_2dVector(p.x, p.y) / double(b.pts.size());
    return c;
}
// No two units' ground slabs overlap.
bool noOverlaps(const Run& r)
{
    const auto u = unitsOf(r);
    std::vector<bld::Ring> rings;
    for (const auto& [k, b] : u) rings.push_back(hullOf(b.pts));
    for (size_t i = 0; i < rings.size(); ++i)
        for (size_t j = i + 1; j < rings.size(); ++j)
            if (rp::tooNear(rings[i], rings[j], 0.01 * r.metre)) {
                std::printf("    units %zu and %zu overlap\n", i + 1, j + 1);
                return false;
            }
    return true;
}

double measure(const Run& r, const char* m, bool* measured = nullptr)
{
    Json e = Json::object(), ck = Json::array(), c = Json::object();
    c.set("measure", Json::string(m));
    ck.push(c);
    e.set("check", ck);
    std::vector<dm::PieceView> views;
    for (const Piece& p : r.pieces) {
        dm::PieceView v;
        v.part = p.part, v.kind = p.kind, v.storey = p.storey, v.geometry = p.geometry;
        views.push_back(std::move(v));
    }
    const auto res = dm::checks(e, views, r.masses, r.metre);
    if (measured) *measured = !res.empty() && res[0].measured;
    if (!res.empty() && !res[0].measured) std::printf("    %s not measured: %s\n", m, res[0].miss.c_str());
    return res.empty() ? -1 : res[0].value;
}

std::vector<ON_2dPoint> middles(const Run& r)
{
    std::vector<ON_2dPoint> out;
    for (const auto& [k, b] : unitsOf(r)) out.push_back(middle(b));
    return out;
}

}  // namespace

TEST(repeat74c3_reads_specs_and_refuses_wrong_words)
{
    rp::Spec s;
    std::string why;
    CHECK(rp::fromText("repeat:scatter,count=5,spacing=30..50,rotate=20,seed=3", s, why));
    CHECK(s.on && s.arrange == "scatter" && s.count == 5 && s.spacing.lo == 30 && s.spacing.hi == 50 && s.rotate.lo == -20 && s.rotate.hi == 20 && s.seed == 3);
    rp::Spec t;
    CHECK(rp::fromText("step_down drop=0.4..1.4 jog=0.5..1 turn_last=30 toward=SE", t, why));
    CHECK(t.arrange == "step_down" && t.drop.hi == 1.4 && t.turnLast == 30 && t.toward == "SE");
    rp::Spec u;
    CHECK(rp::fromText("{\"arrange\": \"line\", \"path\": [[0, 0], [40, 10]], \"stretch\": [0.8, 1.3]}", u, why));
    CHECK(u.arrange == "line" && u.path.size() == 2 && u.stretch.hi == 1.3);
    rp::Spec v;
    CHECK(rp::fromText("repeat:line,path=0:0/30:0/60:20", v, why) && v.path.size() == 3);
    rp::Spec bad;
    CHECK(!rp::fromText("repeat:scatterd", bad, why) && why.find("not one of") != std::string::npos);
    CHECK(!rp::fromText("repeat:scatter,spacng=3", bad, why) && why.find("no spacng") != std::string::npos);
    CHECK(!rp::fromText("repeat:groups,shape=O", bad, why));
    CHECK(!rp::fromText("repeat:step_down,drop=9", bad, why) && why.find("out of range") != std::string::npos);
    // the tag written back reads as the same
    rp::Spec back;
    CHECK(rp::fromText(rp::tagOf(s), back, why) && back.arrange == "scatter" && back.count == 5 && back.spacing.hi == 50 && back.seed == 3);
    // the style's layer, laid over by the mass's tag
    std::vector<std::string> notes;
    const auto st = dn::json::parse("{\"repeat\": {\"arrange\": \"line\", \"count\": 3}}");
    const rp::Spec f = rp::specFor(&*st, {}, {"repeat:radial,count=6"}, {}, notes);
    CHECK(f.on && f.arrange == "radial" && f.count == 6 && f.from.size() == 2 && notes.empty());
    // the style schema takes the layer
    Json resolved;
    CHECK(dn::arch::style::resolve(styleWith("{\"arrange\": \"scatter\", \"count\": 4, \"spacing\": 20, \"spacing_max\": 30}"), resolved, why));
    CHECK(!dn::arch::style::resolve(styleWith("{\"arrange\": \"scatter\", \"count\": 99}"), resolved, why));
    CHECK(rp::text().find("stagger_line") != std::string::npos);
}

TEST(repeat74c3_step_down_rooms_down_a_slope)
{
    // a guest room 5.5 x 4.5 m, 3.6 m high
    const auto m0 = box(0, 0, 0, 5.5, 4.5, 3.6);
    const Run r = run({m0}, styleWith("{\"arrange\": \"step_down\", \"count\": 5, \"drop\": 0.4, \"drop_max\": 1.4, \"jog\": 0.5, \"jog_max\": 1.0, \"turn_last\": 30, \"seed\": 2}"));
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.error.c_str()), void();
    CHECK(r.buildings == 5);
    CHECK(unitsOf(r).size() == 5);
    CHECK(allSolid(r));
    CHECK(noOverlaps(r));
    // each room lower than the one before by 0.4 to 1.4 m, down the south
    const auto u = unitsOf(r);
    double prevFoot = 1e300, prevY = 1e300;
    for (const auto& [k, b] : u) {
        if (k > 1) {
            const double drop = prevFoot - b.foot;
            CHECK(drop >= 0.4 - 1e-6 && drop <= 1.4 + 1e-6);
            CHECK(middle(b).y < prevY);
        }
        prevFoot = b.foot, prevY = middle(b).y;
    }
    const double sd = measure(r, "step_drop");
    CHECK(sd >= 0.4 && sd <= 1.4);
    CHECK(measure(r, "unit_count") == 5);
    CHECK(measure(r, "unit_turn") > 25);  // the last one turned to the view
    // seeds: the same seed the same places, another another
    const Run r2 = run({m0}, styleWith("{\"arrange\": \"step_down\", \"count\": 5, \"drop\": 0.4, \"drop_max\": 1.4, \"jog\": 0.5, \"jog_max\": 1.0, \"turn_last\": 30, \"seed\": 2}"));
    const Run r3 = run({m0}, styleWith("{\"arrange\": \"step_down\", \"count\": 5, \"drop\": 0.4, \"drop_max\": 1.4, \"jog\": 0.5, \"jog_max\": 1.0, \"turn_last\": 30, \"seed\": 9}"));
    const auto a = middles(r), b = middles(r2), c = middles(r3);
    CHECK(a.size() == b.size() && a.size() == c.size());
    double same = 0, other = 0;
    for (size_t i = 0; i < std::min(a.size(), std::min(b.size(), c.size())); ++i) same += (a[i] - b[i]).Length(), other += (a[i] - c[i]).Length();
    CHECK(same < 1e-6 && other > 0.1);
}

TEST(repeat74c3_scatter_cabins_in_a_plot)
{
    const auto m0 = box(0, 0, 0, 6, 4.5, 4.2);
    const std::string st = styleWith("{\"arrange\": \"scatter\", \"count\": 5, \"spacing\": 24, \"spacing_max\": 36, \"rotate\": 20, \"seed\": 4}");
    const Run r = run({m0}, st);
    CHECK(r.ok && r.buildings == 5);
    CHECK(allSolid(r));
    CHECK(noOverlaps(r));
    // each cabin's nearest neighbour 24 to 36 m away (middle to middle), turned within 20 degrees
    const auto mids = middles(r);
    for (size_t i = 0; i < mids.size(); ++i) {
        double nn = 1e300;
        for (size_t j = 0; j < mids.size(); ++j)
            if (j != i) nn = std::min(nn, (mids[i] - mids[j]).Length());
        CHECK(nn >= 24 - 0.5);
        CHECK(nn <= 36 * 1.6 + 0.5);
    }
    const double sp = measure(r, "unit_spacing");
    CHECK(sp >= 23 && sp <= 40);
    CHECK(measure(r, "unit_turn") <= 40.5);
    CHECK(measure(r, "unit_spread") >= 0);
    // millimetres: the same places a thousand times over
    const Run mm = run({box(0, 0, 0, 6000, 4500, 4200)}, st, 1000);
    CHECK(mm.ok && mm.buildings == 5);
    const auto mmMid = middles(mm);
    double off = 0;
    for (size_t i = 0; i < std::min(mids.size(), mmMid.size()); ++i) off = std::max(off, (mids[i] * 1000 - mmMid[i]).Length());
    CHECK(mmMid.size() == mids.size() && off < 5);
    CHECK(std::fabs(measure(mm, "unit_spacing") - sp) < 0.05);
}

TEST(repeat74c3_groups_round_courts)
{
    // a narrow wing 16 x 7 m, two storeys
    const auto m0 = box(0, 0, 0, 16, 7, 6.5);
    for (const char* shape : {"U", "L", "ring"}) {
        const int per = std::string(shape) == "L" ? 2 : std::string(shape) == "ring" ? 4 : 3;
        const Run r = run({m0}, styleWith(std::string("{\"arrange\": \"groups\", \"shape\": \"") + shape + "\", \"count\": " + std::to_string(per * 3) +
                                          ", \"turn\": 5, \"turn_max\": 15, \"seed\": 3}"));
        CHECK(r.ok && r.buildings == per * 3);
        CHECK(allSolid(r));
        CHECK(noOverlaps(r));
        CHECK(measure(r, "unit_count") == per * 3);
        std::printf("    groups %s: %lld units\n", shape, r.buildings);
    }
}

TEST(repeat74c3_line_along_a_street_and_an_arc)
{
    // a bus shelter 7 x 2.4 m, 3 m high
    const auto m0 = box(0, 0, 0, 7, 2.4, 3);
    const Run r = run({m0}, styleWith("{\"arrange\": \"line\", \"count\": 4, \"spacing\": 10, \"stretch\": 0.8, \"stretch_max\": 1.3, \"seed\": 5}"));
    CHECK(r.ok && r.buildings == 4);
    CHECK(allSolid(r));
    CHECK(noOverlaps(r));
    // along x (the shelter's length), lengths differ (stretched)
    std::vector<double> lengths;
    for (const auto& [k, b] : unitsOf(r)) {
        double x0 = 1e300, x1 = -1e300;
        for (const auto& p : b.pts) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
        lengths.push_back(x1 - x0);
        CHECK(std::fabs(middle(b).y - 1.2) < 0.01);
    }
    CHECK(lengths.size() == 4);
    if (lengths.size() == 4) CHECK(*std::max_element(lengths.begin(), lengths.end()) - *std::min_element(lengths.begin(), lengths.end()) > 0.3);
    // along an arc and along points: turned with the path
    const Run arc = run({m0}, styleWith("{\"arrange\": \"line\", \"count\": 5, \"radius\": 30, \"spacing\": 4}"));
    CHECK(arc.ok && arc.buildings == 5 && noOverlaps(arc));
    CHECK(measure(arc, "unit_turn") > 20);
    const Run pts = run({m0}, styleWith("{\"arrange\": \"line\", \"count\": 3, \"path\": [[0, 0], [40, 0], [60, 30]], \"spacing\": 8}"));
    CHECK(pts.ok && pts.buildings == 3 && noOverlaps(pts));
}

TEST(repeat74c3_radial_classrooms_round_a_yard_with_a_walk)
{
    // a classroom 9 x 7.2 m, 4.5 m high
    const auto m0 = box(0, 0, 0, 9, 7.2, 4.5);
    const Run r = run({m0}, styleWith("{\"arrange\": \"radial\", \"count\": 6, \"link\": \"walkway\"}"));
    CHECK(r.ok && r.buildings == 6);
    CHECK(allSolid(r));
    CHECK(noOverlaps(r));
    CHECK(measure(r, "unit_count") == 6);  // the walk is not a unit
    // each room turned to the yard: their turns spread over the ring
    CHECK(measure(r, "unit_turn") > 100);
    // the walk: slabs, posts and roofs, closed, a ring of six links
    int slabs = 0, roofs = 0, posts = 0;
    for (const Piece& p : r.pieces) {
        if (p.unitNo != 0) continue;
        slabs += p.kind == "walkway", roofs += p.kind == "walkway_roof", posts += p.kind == "walkway_post";
    }
    CHECK(slabs == 6 && roofs == 6 && posts >= 12);
    // the walks stay out of the rooms (their slabs' middles outside every room)
    const auto u = unitsOf(r);
    for (const Piece& p : r.pieces)
        if (p.kind == "walkway")
            for (const auto& [k, b] : u) CHECK(!dn::urban::inRing(hullOf(b.pts), ON_2dPoint(p.bb.Center().x, p.bb.Center().y)));
}

TEST(repeat74c3_stagger_line_and_variation)
{
    const auto m0 = box(0, 0, 0, 7, 4.5, 4);
    const Run r = run({m0}, styleWith("{\"arrange\": \"stagger_line\", \"count\": 4, \"stagger\": 3, \"vary_height\": 0.15, \"seed\": 7}"));
    CHECK(r.ok && r.buildings == 4);
    CHECK(allSolid(r));
    CHECK(noOverlaps(r));
    const auto u = unitsOf(r);
    double prevX = -1e300;
    std::set<long long> tops;
    for (const auto& [k, b] : u) {
        CHECK(middle(b).x > prevX + 2.9);
        prevX = middle(b).x;
        tops.insert(std::llround(b.top * 100));
    }
    CHECK(tops.size() >= 2);  // heights varied
}

TEST(repeat74c3_follows_a_terrain_and_the_mass_tag)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    // ground falling 0.2 toward the south (rising north), 160 m square round the origin
    std::string why;
    const auto t = dn::tfield::plane(-80, -80, 160, 160, 2, 10, 0.2, 0, &why);
    CHECK(t.has_value());
    if (!t) return;
    doc.add(dn::terrainMesh(*t));
    // the cabin as a model object carrying its tag
    const auto m0 = box(0, 0, 0, 6, 4.5, 4.2);
    const dn::ObjectId id = doc.add(*m0);
    doc.setObjectTags(id, {"repeat:scatter,count=4,spacing=20..30,follow=terrain,seed=2"});
    const dn::Object* o = doc.find(id);
    CHECK(o != nullptr);
    if (!o) return;
    const Run r = run({o->geometry}, "", 1, &doc);
    CHECK(r.ok && r.buildings == 4);
    CHECK(noOverlaps(r));
    // each cabin's foot at the ground under its middle
    for (const auto& [k, b] : unitsOf(r)) {
        const ON_2dPoint c = middle(b);
        CHECK(std::fabs(b.foot - t->heightAt(c.x, c.y)) < 0.35);
    }
    CHECK(measure(r, "step_drop") > 0.5);
    // step_down on the terrain goes down its fall line (south)
    const Run s = run({m0}, styleWith("{\"arrange\": \"step_down\", \"count\": 4, \"follow\": \"terrain\"}"), 1, &doc);
    CHECK(s.ok && s.buildings == 4);
    double prevY = 1e300;
    for (const auto& [k, b] : unitsOf(s)) {
        CHECK(middle(b).y < prevY);
        prevY = middle(b).y;
    }
    // the node's own repeat attribute
    const Run at = run({m0}, "", 1, nullptr, "repeat:line,count=3,spacing=5");
    CHECK(at.ok && at.buildings == 3);
}

TEST(repeat74c3_measures_listed_and_brief_words)
{
    std::set<std::string> names;
    for (const auto& [n, w] : dm::measures()) names.insert(n);
    for (const char* m : {"unit_count", "unit_spacing", "unit_spread", "unit_turn", "step_drop"}) CHECK(names.count(m) == 1);
    // a single building: one unit
    const Run one = run({box(0, 0, 0, 12, 9, 6)}, "");
    CHECK(measure(one, "unit_count") == 1);
    bool measured = true;
    measure(one, "unit_spacing", &measured);
    CHECK(!measured);
    // the words
    struct W {
        const char* say;
        const char* arrange;
        const char* unit;
    };
    for (const W& w : {W{"山坡上散落的度假小木屋", "scatter", "a cabin"}, W{"a primary school of classroom pavilions around a yard", "radial", "a classroom"},
                       W{"顺坡一间间降下去的客房", "step_down", "a guest room"}, W{"a row of shelters along the road", "line", "a shelter"},
                       W{"classrooms around a yard", "radial", "a classroom"}, W{"几组坡顶翼围成院子的度假村", "groups", "a wing"}}) {
        const rp::Heard h = rp::heard(w.say);
        CHECK(h.on && h.spec.arrange == w.arrange && h.unit == w.unit);
        if (!h.on || h.spec.arrange != w.arrange || h.unit != w.unit) std::printf("    %s -> %s %s\n", w.say, h.spec.arrange.c_str(), h.unit.c_str());
    }
    CHECK(rp::heard("山坡上散落的度假小木屋").spec.follow == "terrain");
    CHECK(rp::heard("classrooms around a yard").spec.link == "walkway");
    CHECK(rp::heard("三座散落的小木屋").spec.count == 3);
    CHECK(!rp::heard("河边的小民宿").on);
    CHECK(!rp::heard("70 年代板楼改造").on);
    CHECK(!rp::heard("a bus stop in a small town").on);
}
