// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49A (docs/commands/arch_styles.md): architectural styles as data. The library and its format (checking, with
// messages naming the field and what may go there), inheritance, mixing, finding; the facade composition layer (odd
// bays, symmetry, the entrance in the middle, stronger ends, aligned windows, corners, base / body / cornice); the mass
// operations (pilotis, cantilever, carve, stagger, courtyard) and the plinth and colonnades; the Style input as
// defaults with values set on the node winning; millimetre and metre models alike (46A).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "core/Document.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace st = dn::arch::style;
using bld::Pt;
using bld::Region;

namespace {

Region rect(double x0, double y0, double x1, double y1) { return Region{{Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}, {}}; }
bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

bool contains(const std::vector<std::string>& v, const std::string& part)
{
    for (const auto& s : v)
        if (s.find(part) != std::string::npos) return true;
    return false;
}

std::vector<std::string> problems(const char* text)
{
    const auto v = dn::json::parse(text);
    return v ? st::validate(*v) : std::vector<std::string>{"not json"};
}

const bld::Piece* piece(const bld::Building& B, bld::Part p, int storey, const char* kind = nullptr)
{
    for (const auto& x : B.pieces)
        if (x.part == p && x.storey == storey && (!kind || x.kind == kind)) return &x;
    return nullptr;
}

int count(const bld::Building& B, bld::Part p, const char* kind)
{
    int n = 0;
    for (const auto& x : B.pieces)
        if (x.part == p && x.kind == kind) ++n;
    return n;
}

bool allValid(const bld::Building& B)
{
    for (const auto& p : B.pieces) {
        if (!p.brep || !p.brep->IsValid()) {
            std::printf("    not valid: %s %s storey %d\n", bld::partName(p.part), p.kind.c_str(), p.storey);
            return false;
        }
        if (p.part == bld::Part::Glass) continue;  // panes: one face each
        for (int i = 0; i < p.brep->m_E.Count(); ++i)
            if (p.brep->m_E[i].m_ti.Count() != 2) {
                std::printf("    not closed: %s %s storey %d\n", bld::partName(p.part), p.kind.c_str(), p.storey);
                return false;
            }
    }
    return true;
}

// Each glass pane of a storey on one facade: (bay, x0, x1, z0) in the facade's own frame for the south facade of a
// rectangle starting at the origin (x along it, z up).
struct Pane {
    int bay;
    double x0, x1, z0;
};
std::vector<Pane> panes(const bld::Building& B, int storey, int facade)
{
    std::vector<Pane> out;
    const auto* g = piece(B, bld::Part::Glass, storey);
    if (!g) return out;
    for (int i = 0; i < g->brep->m_F.Count(); ++i) {
        if (size_t(i) >= g->faces.size() || g->faces[size_t(i)].facade != facade) continue;
        const ON_BoundingBox bb = g->brep->m_F[i].BoundingBox();
        out.push_back({g->faces[size_t(i)].bay, bb.m_min.x, bb.m_max.x, bb.m_min.z});
    }
    return out;
}

std::set<int> bays(const std::vector<Pane>& ps)
{
    std::set<int> s;
    for (const auto& p : ps) s.insert(p.bay);
    return s;
}

// The node graph helpers.
struct Run {
    dn::Document model;
    dn::nodes::Graph g;
    dn::nodes::EvalContext ctx;
    bool ok = false;
    explicit Run(const char* request, ON::LengthUnitSystem units = ON::LengthUnitSystem::Meters)
    {
        model.setUnits(units);
        ctx.model = &model;
        std::string why;
        const auto req = dn::json::parse(request, &why);
        if (!req) {
            std::printf("    not json: %s\n", why.c_str());
            return;
        }
        const auto built = dn::nodes::buildGraph(g, *req);
        if (!built.ok) {
            std::printf("    %s\n", built.error.c_str());
            return;
        }
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
        ok = true;
    }
    void again()
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
    }
    const dn::nodes::Data& out(const char* name, const char* port)
    {
        static const dn::nodes::Data none;
        const auto id = dn::nodes::findNamedNode(g, name);
        const auto* s = g.state(id);
        const auto* k = g.kindOf(id);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    %s: %s\n", name, s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error(const char* name)
    {
        const auto* s = g.state(dn::nodes::findNamedNode(g, name));
        return s ? s->error : std::string("no node");
    }
    std::vector<std::string> warnings(const char* name)
    {
        const auto* s = g.state(dn::nodes::findNamedNode(g, name));
        return s ? s->warnings : std::vector<std::string>{};
    }
    double num(const char* name, const char* port, size_t i = 0)
    {
        const auto& d = out(name, port);
        if (d.size() <= i) return -1;
        if (const double* x = d[i].asNumber()) return *x;
        if (const long long* n = d[i].asInteger()) return double(*n);
        return -1;
    }
    int kinds(const char* name, const char* port, const char* kind)
    {
        int n = 0;
        for (const auto& v : out(name, port)) {
            const auto a = dn::nodes::attr::attributesOf(v);
            const auto* c = a ? a->find("kind") : nullptr;
            if (c && !c->txt.empty() && c->txt[0] == kind) ++n;
        }
        return n;
    }
};

}  // namespace

TEST(arch_styles_49a_library_and_format)
{
    CHECK(st::schema().get("layers") != nullptr);
    const auto ids = st::libraryIds();
    for (const char* id : {"neutral", "classical", "beaux-arts", "modernist", "chinese-courtyard"}) CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "schema") == ids.end());
    for (const auto& id : ids) {
        const auto v = dn::json::parse(st::libraryText(id));
        CHECK(v.has_value());
        if (!v) continue;
        const auto p = st::validate(*v);
        if (!p.empty()) std::printf("    %s: %s\n", id.c_str(), p.front().c_str());
        CHECK(p.empty());
        dn::json::Value s;
        std::string why;
        CHECK(st::resolve(id, s, why));
    }
    CHECK(st::layers().size() == 14);  // card 65A: recognition; card 65C: typology; card 65B: moves; card 74C3: repeat; card 74C7: column
    // Messages name the field and what may go there.
    auto p = problems(R"({"id": "x", "composition": {"ends": "strong"}})");
    CHECK(contains(p, "composition.ends: \"strong\" is not one of none, solid, piers"));
    p = problems(R"({"id": "x", "proportion": {"bay": 0.5}})");
    CHECK(contains(p, "proportion.bay: 0.5 is out of range (1.2 to 40)"));
    p = problems(R"({"id": "x", "composition": {"symetry": true}})");
    CHECK(contains(p, "composition.symetry: no such field (did you mean symmetry?)"));
    p = problems(R"({"id": "x", "roofs": {"type": "hip"}})");
    CHECK(contains(p, "roofs: no such field (did you mean roof?)"));
    p = problems(R"({"id": "x", "materials": {"wall": {"colour": "red"}}})");
    CHECK(contains(p, "materials.wall.colour: a colour \"#rrggbb\" (not \"red\")"));
    p = problems(R"({"id": "x", "massing": {"ops": [{"op": "explode"}]}})");
    CHECK(contains(p, "massing.ops[0].op: \"explode\" is not one of pilotis"));
    p = problems(R"({"id": "x", "roof": {"pitch": "steep"}})");
    CHECK(contains(p, "roof.pitch: a number from 5 to 75 (not \"steep\")"));
    p = problems(R"({"id": "x", "_note": "notes are fine", "about": {"_why": "here too"}})");
    CHECK(p.empty());
    dn::json::Value s;
    std::string why;
    CHECK(!st::resolve("gothik-x", s, why) && why.find("no style \"gothik-x\"") != std::string::npos && why.find("classical") != std::string::npos);
    CHECK(!st::resolve(R"({"id": "mine", "parent": "nope"})", s, why) && why.find("parent: no style \"nope\"") != std::string::npos);
    CHECK(!st::resolve(R"({"id": "mine", "roof": {"type": "dome"}})", s, why) && why.find("roof.type") != std::string::npos);
    // By name in either language, any case.
    CHECK(st::resolve("Modernist (pilotis and ribbon windows)", s, why) && s.str("id") == "modernist");
    CHECK(st::resolve("中式合院（歇山顶）", s, why) && s.str("id") == "chinese-courtyard");
    CHECK(st::resolve("Beaux Arts", s, why) && s.str("id") == "beaux-arts");
}

TEST(arch_styles_49a_inheritance_mix_find)
{
    dn::json::Value s;
    std::string why;
    CHECK(st::resolve("beaux-arts", s, why));
    CHECK(near(st::number(s, "composition", "base_storeys", 0), 2, 0));       // its own
    CHECK(near(st::number(s, "proportion", "window_shape", 0), 2.0, 1e-12));  // from classical
    CHECK(st::text(s, "roof", "type") == "mansard");
    CHECK(near(st::number(s, "roof", "parapet", 0), 0.9, 1e-12));             // classical's, kept
    CHECK(st::text(s, "about", "name") == "Beaux-Arts (mansard)");
    CHECK(st::text(s, "composition", "ends") == "piers");
    const auto* chain = s.get("_chain");
    CHECK(chain && chain->items.size() == 3 && chain->items[1].s == "classical" && chain->items[2].s == "neutral");
    unsigned char rgb[3];
    CHECK(st::materialColour(s, "roof", rgb) && rgb[0] == 0x5f && rgb[1] == 0x6a && rgb[2] == 0x73);
    CHECK(st::materialColour(s, "wall", rgb) && rgb[0] == 0xe4);
    // A style an AI writes: only its differences.
    CHECK(st::resolve(R"({"id": "red-brick-classical", "parent": "classical", "materials": {"wall": {"name": "red brick", "colour": "#9a4a32"}}})", s, why));
    CHECK(st::materialColour(s, "wall", rgb) && rgb[0] == 0x9a && near(st::number(s, "composition", "cornice", 0), 0.9, 1e-12));
    // Mixing: numbers by weight, words from the heaviest; a layer whole from another style.
    st::Mix m;
    CHECK(st::readMix("classical 0.5, modernist 0.5", m, why) && m.parts.size() == 2);
    dn::json::Value mixed;
    CHECK(st::mix(dn::json::Value::object(), m, mixed, why));
    CHECK(near(st::number(mixed, "proportion", "bay", 0), (3.9 + 6.0) / 2, 1e-9));
    CHECK(st::text(mixed, "about", "name").find("50% Classical") != std::string::npos);
    CHECK(st::readMix("classical 70%, modernist 30%; roof=chinese-courtyard", m, why));
    CHECK(st::mix(dn::json::Value::object(), m, mixed, why));
    CHECK(near(st::number(mixed, "proportion", "bay", 0), 0.7 * 3.9 + 0.3 * 6.0, 1e-9));
    CHECK(st::text(mixed, "composition", "window") == "punched");
    CHECK(st::text(mixed, "roof", "type") == "hip-and-gable" && near(st::number(mixed, "roof", "overhang", 0), 2.4, 1e-12));
    CHECK(st::validate(mixed).empty());
    CHECK(st::readMix(R"({"styles": [{"style": "classical", "weight": 0.7}, {"style": "modernist", "weight": 0.3}], "layers": {"roof": "chinese-courtyard"}})", m, why));
    dn::json::Value mixed2;
    CHECK(st::mix(dn::json::Value::object(), m, mixed2, why) && dn::json::write(mixed2) == dn::json::write(mixed));
    {
        // The base keeps what the weights leave of 1: classical with modernist 0.3 is 70 / 30.
        dn::json::Value base, mixed3;
        CHECK(st::resolve("classical", base, why) && st::readMix("modernist 0.3", m, why) && st::mix(base, m, mixed3, why));
        CHECK(near(st::number(mixed3, "proportion", "bay", 0), 0.7 * 3.9 + 0.3 * 6.0, 1e-9) && st::text(mixed3, "composition", "window") == "punched");
        CHECK(st::text(mixed3, "about", "name").find("70% Classical") != std::string::npos);
    }
    CHECK(!st::readMix("classical; roofs=modernist", m, why) && why.find("layers: about") != std::string::npos);
    CHECK(st::readMix("classical; 屋顶=chinese-courtyard", m, why));
    CHECK(!st::readMix("classical -1", m, why));
    // Finding: by words, period, region, architect.
    auto f = st::find("pilotis ribbon");
    CHECK(!f.empty() && f[0].id == "modernist");
    f = st::find("mansard");
    CHECK(!f.empty() && f[0].id == "beaux-arts");
    f = st::find("中式 合院");
    CHECK(!f.empty() && f[0].id == "chinese-courtyard");
    // card 49C: the library grew, so these look for the seed among the matches
    auto has = [](const std::vector<st::Found>& v, const char* id) { return std::any_of(v.begin(), v.end(), [&](const st::Found& x) { return x.id == id; }); };
    f = st::find("", "", "", "Palladio");
    CHECK(has(f, "classical"));
    f = st::find("", "1960");
    CHECK(has(f, "modernist"));
    f = st::find("", "", "China", "", 0);
    CHECK(has(f, "chinese-courtyard"));
    CHECK(st::find("zzzz").empty());
    CHECK(st::resolve("beaux-arts", s, why));
    const std::string d = st::describe(s);
    CHECK(d.find("composition (立面构图):") != std::string::npos && d.find("inherits: classical < neutral") != std::string::npos);
    CHECK(st::resolve("classical", s, why) && st::describe(s).find("children: ") != std::string::npos && st::describe(s).find("beaux-arts") != std::string::npos);
}

TEST(arch_styles_49a_composition)
{
    bld::Input in;
    in.footprint = rect(0, 0, 20, 14);
    in.storeys = 5;
    bld::Rules r;
    r.function = "residential";
    r.window = "punched";
    r.balconies = "none";
    r.units = "off";
    r.windowRatio = 0.2;  // windows narrower than the cap (0.62 of a bay), so their widths follow the storey heights
    // Without composition: 20 / 3.6 -> 6 bays, 14 / 3.6 -> 4.
    bld::Building B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(bays(panes(B, 2, 0)).size() == 6 && bays(panes(B, 2, 1)).size() == 4);
    // Symmetry: odd bay counts (5 and 3), mirror-symmetric panes, the door in the middle bay of the entrance (south) facade.
    r.comp.symmetry = true;
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(bays(panes(B, 2, 0)).size() == 5 && bays(panes(B, 2, 1)).size() == 3);
    {
        const auto ps = panes(B, 2, 0);
        bool mirrored = !ps.empty();
        for (const auto& p : ps) {
            bool found = false;
            for (const auto& q : ps) found = found || (near(q.x0, 20 - p.x1, 1e-6) && near(q.x1, 20 - p.x0, 1e-6));
            mirrored = mirrored && found;
        }
        CHECK(mirrored);
        double doorZ = 1e9, sideZ = 1e9;
        for (const auto& p : panes(B, 0, 0)) (p.bay == 2 ? doorZ : sideZ) = std::min(p.bay == 2 ? doorZ : sideZ, p.z0);
        CHECK(doorZ < 0.5 && sideZ > 1.0);  // a door down to the floor in the middle, windows on sills either side
    }
    // Vertical alignment: one window width over all storeys (the 3.6 m ground storey's windows were wider before).
    {
        auto widthOf = [](const std::vector<Pane>& ps, int bay) {
            double lo = 1e9, hi = -1e9;
            for (const auto& p : ps)
                if (p.bay == bay) lo = std::min(lo, p.x0), hi = std::max(hi, p.x1);
            return std::make_pair(lo, hi);
        };
        const auto g0 = widthOf(panes(B, 0, 0), 1), g2 = widthOf(panes(B, 2, 0), 1);
        CHECK(!near(g0.second - g0.first, g2.second - g2.first, 1e-3));
        r.comp.verticalAlign = true;
        B = bld::build(in, r, 1e-6);
        const auto a0 = widthOf(panes(B, 0, 0), 1), a2 = widthOf(panes(B, 2, 0), 1), a4 = widthOf(panes(B, 4, 0), 1);
        CHECK(near(a0.first, a2.first, 1e-9) && near(a0.second, a2.second, 1e-9) && near(a4.first, a2.first, 1e-9));
        // A window shape (height over width 2) makes them tall.
        r.comp.windowShape = 2;
        B = bld::build(in, r, 1e-6);
        const auto s2 = widthOf(panes(B, 2, 0), 1);
        CHECK(s2.second - s2.first < a2.second - a2.first);
    }
    // Stronger ends: solid end bays; pilasters stand out of the wall.
    r.comp.ends = "solid";
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    {
        const auto b2 = bays(panes(B, 2, 0));
        CHECK(b2.size() == 3 && !b2.count(0) && !b2.count(4));
    }
    r.comp.ends = "piers";
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(near(piece(B, bld::Part::Wall, 2)->brep->BoundingBox().m_min.y, -0.2, 1e-9));
    r.comp.ends = "none";
    r.comp.windowShape = 0;
    // Corners: windows running to the corner, or solid corners.
    auto firstX = [&](const bld::Building& b) {
        double x = 1e9;
        for (const auto& p : panes(b, 2, 0)) x = std::min(x, p.x0);
        return x;
    };
    B = bld::build(in, r, 1e-6);
    const double autoX = firstX(B);
    r.comp.corners = "window";
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(firstX(B) < 0.2 && autoX > 0.7);
    r.comp.corners = "solid";
    B = bld::build(in, r, 1e-6);
    CHECK(firstX(B) > autoX + 0.25);
    // Ribbon windows round the corners: the wall leaves a strip below and above.
    r.window = "ribbon";
    r.comp.corners = "window";
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B) && firstX(B) < 0.2);
    r.window = "punched";
    r.comp.corners = "auto";
    // Three parts: the base stands out 0.15, a string course over it, a cornice round the roof.
    r.comp.baseStoreys = 1, r.comp.baseProjection = 0.15, r.comp.stringCourse = true, r.comp.cornice = 0.9;
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(piece(B, bld::Part::Wall, 0, "base") && !piece(B, bld::Part::Wall, 1, "base"));
    CHECK(near(piece(B, bld::Part::Wall, 0, "base")->brep->BoundingBox().m_min.y, -0.15, 1e-9));
    CHECK(piece(B, bld::Part::Wall, 0, "string") && near(piece(B, bld::Part::Wall, 0, "string")->brep->BoundingBox().m_min.y, -0.3, 1e-9));
    const auto* cornice = piece(B, bld::Part::Roof, 5, "cornice");
    CHECK(cornice && near(cornice->brep->BoundingBox().m_min.x, -0.9, 1e-6) && near(cornice->brep->BoundingBox().m_max.z, B.height, 1e-9));
    // A wrong word is named.
    r.comp.ends = "strong";
    B = bld::build(in, r, 1e-6);
    CHECK(!B.ok && B.why.find("Ends must be none, solid or piers") != std::string::npos);
}

TEST(arch_styles_49a_mass_operations)
{
    bld::Input in;
    in.footprint = rect(0, 0, 30, 16);
    in.storeys = 6;
    bld::Rules base;
    base.function = "residential";
    base.units = "off";
    const double full = 30 * 16;
    // Pilotis: the ground storey open between columns, its glass line 3 m in.
    bld::Rules r = base;
    r.massing.push_back({"pilotis", 1, 3.0});
    bld::Building B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(near(B.storeys[0].area, 24 * 10, 1e-6) && near(B.storeys[1].area, full, 1e-6));
    CHECK(piece(B, bld::Part::Wall, 0, "column") != nullptr);
    {
        const ON_BoundingBox sb = piece(B, bld::Part::Slab, 1)->brep->BoundingBox();  // the first floor slab covers the whole footprint
        CHECK(near(sb.m_min.x, 0, 1e-9) && near(sb.m_max.x, 30, 1e-9) && near(sb.m_min.y, 0, 1e-9) && near(sb.m_max.y, 16, 1e-9));
    }
    // Cantilever: the lower two storeys 2 m in on the south; the rest hangs out.
    r = base;
    bld::Rules::MassOp c;
    c.op = "cantilever", c.storeys = 2, c.depth = 2, c.sides = "S";
    r.massing.push_back(c);
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(near(B.storeys[1].area, 30 * 14, 1e-6) && near(B.storeys[2].area, full, 1e-6));
    // Carve: a 6 x 5 m corner out of storeys 3 up.
    r = base;
    bld::Rules::MassOp cv;
    cv.op = "carve", cv.corner = "NE", cv.width = 6, cv.depth = 5, cv.from = 3;
    r.massing.push_back(cv);
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(near(B.storeys[2].area, full, 1e-6) && near(B.storeys[3].area, full - 30, 1e-6) && near(B.storeys[5].area, full - 30, 1e-6));
    // Stagger: blocks of two storeys slide 4 m along the long side, alternately.
    r = base;
    bld::Rules::MassOp sg;
    sg.op = "stagger", sg.every = 2, sg.shift = 4;
    r.massing.push_back(sg);
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    auto minX = [](const Region& g) {
        double x = 1e9;
        for (const auto& p : g.outer) x = std::min(x, p.x);
        return x;
    };
    CHECK(near(std::fabs(minX(B.storeys[2].plan)), 4, 1e-9) && near(minX(B.storeys[1].plan), 0, 1e-9) && near(minX(B.storeys[4].plan), 0, 1e-9));
    // Courtyard: a 40 x 40 solid block gets a 9 m ring round a 22 x 22 court; a narrow slab is left alone.
    r = base;
    bld::Rules::MassOp ct;
    ct.op = "courtyard", ct.depth = 9;
    r.massing.push_back(ct);
    bld::Input blk;
    blk.footprint = rect(0, 0, 40, 40);
    blk.storeys = 4;
    B = bld::build(blk, r, 1e-6);
    CHECK(B.ok && allValid(B) && near(B.storeys[0].area, 1600 - 22 * 22, 1e-6) && B.storeys[0].plan.holes.size() == 1);
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && near(B.storeys[0].area, full, 1e-6));
    // Plinth: the building stands 0.6 m up on a platform 1.5 m wider all round.
    r = base;
    r.grounding = "plinth";
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B) && near(B.storeys[0].z, 0.6, 1e-12));
    const auto* pl = piece(B, bld::Part::Slab, 0, "plinth");
    CHECK(pl && near(pl->brep->BoundingBox().m_min.x, -1.5, 1e-6) && near(pl->brep->BoundingBox().m_max.z, 0.6, 1e-12));
    // Colonnades: a portico of three bays (four columns) on the entrance; columns all round under a deep roof.
    r = base;
    r.comp.symmetry = true;
    r.colonnade = "entrance";
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B));
    CHECK(piece(B, bld::Part::Wall, 0, "column") && piece(B, bld::Part::Wall, 0, "column")->brep->m_F.Count() == 4 * 18);  // 16 sides, top and bottom
    r.colonnade = "all";
    r.roof = "hip-and-gable";
    r.overhang = 2.4;
    B = bld::build(in, r, 1e-6);
    CHECK(B.ok && allValid(B) && count(B, bld::Part::Wall, "beam") == 1);
    // Wrong words.
    r = base;
    r.massing.push_back({"explode"});
    B = bld::build(in, r, 1e-6);
    CHECK(!B.ok && B.why.find("Massing op must be pilotis, cantilever, carve, stagger, courtyard") != std::string::npos);
    r = base;
    r.grounding = "floating";
    B = bld::build(in, r, 1e-6);
    CHECK(!B.ok && B.why.find("Grounding must be flush, plinth or pilotis") != std::string::npos);
}

namespace {

std::string styledGraph(const char* style, const char* extraSet, double scale)
{
    char buf[2048];
    std::snprintf(buf, sizeof buf,
                  R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": "%g", "Y Size": "%g"}},
        {"name": "mass", "kind": "sf.box_rect", "set": {"Height": "%g"}},
        {"name": "b", "kind": "arch.building", "set": {"Style": "%s"%s}}],
      "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> b.Masses"]})",
                  20 * scale, 14 * scale, 20 * scale, style, extraSet);
    return buf;
}

}  // namespace

TEST(arch_styles_49a_style_input)
{
    // No style: as before.
    Run plain(styledGraph("", "", 1).c_str());
    CHECK(plain.ok && plain.error("b").empty());
    if (!near(plain.num("b", "Typical Height"), 3.0, 1e-9)) std::printf("    plain typical %g buildings %g walls %zu warn %zu err [%s]\n", plain.num("b", "Typical Height"), plain.num("b", "Buildings"), plain.out("b", "Walls").size(), plain.warnings("b").size(), plain.error("mass").c_str());
    CHECK(near(plain.num("b", "Typical Height"), 3.0, 1e-9));
    // Classical: its storeys (4.5 ground, 3.6 typical), a base, a cornice, a portico, a plinth; its colours.
    Run cl(styledGraph("classical", "", 1).c_str());
    CHECK(cl.ok && cl.error("b").empty());
    CHECK(near(cl.num("b", "Typical Height"), 3.6, 1e-9));
    // (card 49B: the portico's Ionic columns and the giant pilasters are a column piece each)
    CHECK(cl.kinds("b", "Walls", "base") == 1 && cl.kinds("b", "Walls", "column") >= 1 && cl.kinds("b", "Roof", "cornice") == 1 && cl.kinds("b", "Slabs", "plinth") == 1);
    CHECK(cl.warnings("b").empty());
    for (const auto& w : cl.warnings("b")) std::printf("    warning: %s\n", w.c_str());
    // Set on the node wins: Typical Height 3.0 and the roof hip stay.
    Run hand(styledGraph("classical", R"(, "Typical Height": 3.0, "Roof": "hip")", 1).c_str());
    CHECK(hand.ok && hand.error("b").empty());
    CHECK(near(hand.num("b", "Typical Height"), 3.0, 1e-9));
    CHECK(hand.kinds("b", "Roof", "cornice") == 1 && hand.kinds("b", "Roof", "parapet") == 0);
    // The Architectural Style node's JSON wired in gives the same building as the name typed.
    {
        Run wired(R"({"nodes": [
            {"name": "plan", "kind": "curve.rect", "set": {"X Size": "20", "Y Size": "14"}},
            {"name": "mass", "kind": "sf.box_rect", "set": {"Height": "20"}},
            {"name": "s", "kind": "arch.style", "set": {"Style": "classical"}},
            {"name": "b", "kind": "arch.building"}],
          "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> b.Masses", "s.Style -> b.Style"]})");
        CHECK(wired.ok && wired.error("b").empty() && wired.error("s").empty());
        CHECK(near(wired.num("b", "GFA"), cl.num("b", "GFA"), 1e-9) && near(wired.num("b", "Heights"), cl.num("b", "Heights"), 1e-9));
        CHECK(wired.out("b", "Walls").size() == cl.out("b", "Walls").size());
        CHECK(wired.out("s", "Layers").size() == 9);  // every layer but massing and plan (card 65A: recognition too; 65B: moves)
    }
    // A mix and a wrong style on the node.
    {
        Run mix(R"({"nodes": [
            {"name": "plan", "kind": "curve.rect", "set": {"X Size": "20", "Y Size": "14"}},
            {"name": "mass", "kind": "sf.box_rect", "set": {"Height": "20"}},
            {"name": "s", "kind": "arch.style", "set": {"Style": "modernist", "Mix": "; roof=chinese-courtyard"}},
            {"name": "b", "kind": "arch.building"}],
          "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> b.Masses", "s.Style -> b.Style"]})");
        CHECK(mix.ok && mix.error("b").empty());
        CHECK(mix.kinds("b", "Walls", "column") == 1);  // pilotis from modernist
        CHECK(mix.kinds("b", "Roof", "parapet") == 0);  // a pitched roof from the Chinese style
        Run bad(styledGraph("gothik-x", "", 1).c_str());
        CHECK(bad.error("b").find("Style: no style \"gothik-x\"") != std::string::npos);
    }
    // Millimetres and metres (46A): the same building 1000 times larger.
    for (const char* style : {"classical", "modernist", "chinese-courtyard", "beaux-arts"}) {
        Run m(styledGraph(style, "", 1).c_str());
        Run mm(styledGraph(style, "", 1000).c_str(), ON::LengthUnitSystem::Millimeters);
        CHECK(m.error("b").empty() && mm.error("b").empty());
        CHECK(near(mm.num("b", "Heights"), 1000 * m.num("b", "Heights"), 1e-6 * mm.num("b", "Heights")));
        CHECK(near(mm.num("b", "GFA"), 1e6 * m.num("b", "GFA"), 1e-6 * mm.num("b", "GFA")));
        CHECK(near(mm.num("b", "Storeys"), m.num("b", "Storeys"), 0));
        for (const char* port : {"Walls", "Glass", "Roof", "Slabs"}) CHECK(mm.out("b", port).size() == m.out("b", port).size());
        CHECK(m.warnings("b").empty() && mm.warnings("b").empty());
        for (const auto& w : mm.warnings("b")) std::printf("    %s mm warning: %s\n", style, w.c_str());
    }
}

TEST(arch_styles_49a_roof_and_tiles)
{
    Run r(R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": "12", "Y Size": "9"}},
        {"name": "plain", "kind": "arch.roof", "set": {"Type": "hip"}},
        {"name": "styled", "kind": "arch.roof", "set": {"Style": "chinese-courtyard"}},
        {"name": "hand", "kind": "arch.roof", "set": {"Style": "chinese-courtyard", "Overhang": 0.5}},
        {"name": "t0", "kind": "tile.wfc", "set": {"Columns": 12, "Rows": 6}},
        {"name": "t1", "kind": "tile.wfc", "set": {"Columns": 12, "Rows": 6, "Style": "modernist"}}],
      "links": ["plan.Rectangle -> plain.Outline", "plan.Rectangle -> styled.Outline", "plan.Rectangle -> hand.Outline"]})");
    CHECK(r.ok && r.error("styled").empty() && r.error("t1").empty());
    auto width = [&](const char* n) {
        const auto& d = r.out(n, "Roof");
        if (d.empty()) return -1.0;
        return d[0].asGeometry()->get()->BoundingBox().m_max.x - d[0].asGeometry()->get()->BoundingBox().m_min.x;
    };
    CHECK(near(width("plain"), 13, 1e-6) && near(width("styled"), 12 + 4.8, 1e-6) && near(width("hand"), 13, 1e-6));
    // The modernist facade: ribbon windows over punched ones, 6 m bays.
    auto countTiles = [&](const char* n, const char* prefix) {
        int k = 0;
        for (const auto& v : r.out(n, "Tiles"))
            if (v.asText() && v.asText()->rfind(prefix, 0) == 0) ++k;
        return k;
    };
    CHECK(countTiles("t1", "ribbon") > countTiles("t1", "window") && countTiles("t0", "ribbon") < countTiles("t0", "window"));
    const auto& g1 = r.out("t1", "Geometry");
    CHECK(!g1.empty() && near(g1[0].asGeometry()->get()->BoundingBox().m_max.x - g1[0].asGeometry()->get()->BoundingBox().m_min.x, 12 * 6.0, 0.5));
}
