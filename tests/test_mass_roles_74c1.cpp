// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C1 (docs/commands/batch74_design_moves_library.md, "74C1 完成"): mass roles existing and new. Each of the six
// relations on a test pair of masses through Building Rules (the arch.building node, as ArchStyle and apply_move run
// it): every joint piece a closed solid, the existing part built in its own manner (other colours, punched windows),
// the style's moves leaving it alone unless they say on: existing, the joint made and measured (existing_share,
// joint_gap); the style schema's roles; a 74D-style brief read as an old building with a new part.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/DesignFlow.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/MassRoles.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/MassGroup.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "testing.h"

namespace at = dn::nodes::attr;
namespace rl = dn::arch::roles;
namespace dm = dn::arch::design_moves;
namespace df = dn::arch::design_flow;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

std::shared_ptr<const ON_Geometry> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

struct Piece {
    std::string part, kind, role;
    double joint = 0;
    ON_BoundingBox bb;
    ON_Color colour = ON_Color::UnsetColor;
    std::shared_ptr<const ON_Geometry> geometry;
    bool solid = false, valid = false;
};

std::string textOf(const at::AttrPtr& a, const char* name)
{
    const at::Column* c = a ? a->find(name) : nullptr;
    return c && c->domain == at::Domain::Detail && c->size() == 1 && c->type == at::AType::Text ? c->txt[0] : std::string();
}
double numberOf(const at::AttrPtr& a, const char* name)
{
    const at::Column* c = a ? a->find(name) : nullptr;
    return c && c->domain == at::Domain::Detail && c->size() == 1 ? c->numberAt(0) : 0.0;
}

struct Run {
    bool ok = false;
    std::string error;
    std::vector<std::string> warnings;
    std::vector<Piece> pieces;
    std::vector<std::shared_ptr<const ON_Geometry>> masses;
    long long buildings = 0;
};

// The masses (metres) with their roles and relations through the arch.building node in the style (JSON text).
Run run(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, const std::vector<std::string>& roles, const std::string& style,
        const std::vector<std::string>& relations = {})
{
    Run out;
    out.masses = masses;
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    const dn::nodes::NodeId n = g.add("arch.building");
    g.setValue(n, "Masses", dn::nodes::groupedMasses(masses, {}, roles, relations));
    g.setValue(n, "Detail", dn::nodes::Data{dn::nodes::Value::text("simple")});
    g.setValue(n, "Unit Plans", dn::nodes::Data{dn::nodes::Value::text("off")});
    g.setValue(n, "Style", dn::nodes::Data{dn::nodes::Value::text(style)});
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
            p.role = textOf(a, "role");
            p.joint = numberOf(a, "joint");
            p.geometry = at::bareGeometry(*gp);
            p.bb = p.geometry->BoundingBox();
            dn::nodes::display::colourOf(*p.geometry, p.colour);
            if (const ON_Brep* br = ON_Brep::Cast(p.geometry.get())) p.solid = br->IsSolid(), p.valid = br->IsValid();
            out.pieces.push_back(std::move(p));
        }
    return out;
}

int count(const Run& r, const std::string& role, const std::string& part = {}, const std::string& kindPrefix = {})
{
    int n = 0;
    for (const Piece& p : r.pieces)
        if ((role.empty() || p.role == role) && (part.empty() || p.part == part) && (kindPrefix.empty() || p.kind.rfind(kindPrefix, 0) == 0)) ++n;
    return n;
}

ON_BoundingBox boxOf(const Run& r, const std::string& role, const std::string& part = {}, const std::string& kindPrefix = {})
{
    ON_BoundingBox b;
    for (const Piece& p : r.pieces)
        if ((role.empty() || p.role == role) && (part.empty() || p.part == part) && (kindPrefix.empty() || p.kind.rfind(kindPrefix, 0) == 0)) b.Union(p.bb);
    return b;
}

// The walls' main colour of a role (the most common).
ON_Color wallColour(const Run& r, const std::string& role)
{
    std::map<unsigned, int> n;
    for (const Piece& p : r.pieces)
        if (p.role == role && p.part == "wall" && p.colour != ON_Color::UnsetColor) ++n[unsigned(p.colour) & 0xffffff];
    unsigned best = 0;
    int bn = -1;
    for (const auto& [c, k] : n)
        if (k > bn) bn = k, best = c;
    return bn < 0 ? ON_Color::UnsetColor : ON_Color(int(best & 255), int((best >> 8) & 255), int((best >> 16) & 255));
}

// The glass's panes facing a side (S: faces flat across y near y0; N: near y1; "" every pane face facing out), square metres,
// counted once per pane (its outer face).
double glassArea(const Run& r, const std::string& side, double y0 = 0, double y1 = 0)
{
    double a = 0;
    for (const Piece& p : r.pieces) {
        const ON_Brep* b = p.part == "glass" ? ON_Brep::Cast(p.geometry.get()) : nullptr;
        if (!b) continue;
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BoundingBox fb = b->m_F[fi].BoundingBox();
            const double dx = fb.m_max.x - fb.m_min.x, dy = fb.m_max.y - fb.m_min.y, dz = fb.m_max.z - fb.m_min.z;
            if (side == "S" && dy < 0.005 && fb.m_min.y < y0 + 1) a += dx * dz;
            else if (side == "N" && dy < 0.005 && fb.m_max.y > y1 - 1) a += dx * dz;
            else if (side.empty() && (dy < 0.005 || dx < 0.005)) a += (dx + dy) * dz;
        }
    }
    return side.empty() ? a / 2 : a / 2;  // both faces of each pane
}

double colourDistance(const ON_Color& a, const ON_Color& b)
{
    const double r = a.Red() - b.Red(), g = a.Green() - b.Green(), bl = a.Blue() - b.Blue();
    return std::sqrt(r * r + g * g + bl * bl);
}

// Every joint piece a closed, valid solid.
bool jointsSolid(const Run& r)
{
    bool ok = true;
    for (const Piece& p : r.pieces)
        if (p.role == "joint" && (!p.solid || !p.valid)) {
            std::printf("    joint piece %s %s not a closed solid\n", p.part.c_str(), p.kind.c_str());
            ok = false;
        }
    return ok;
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
        v.part = p.part, v.kind = p.kind, v.role = p.role, v.joint = p.joint, v.geometry = p.geometry;
        views.push_back(std::move(v));
    }
    const auto res = dm::checks(e, views, r.masses, 1.0);
    if (measured) *measured = !res.empty() && res[0].measured;
    return res.empty() ? -1 : res[0].value;
}

void say(const Run& r)
{
    for (const std::string& w : r.warnings)
        if (w.find("old and new") != std::string::npos) std::printf("    %s\n", w.c_str());
}

// A white modern style with a curtain-walled skin and vertical ribs on every facade.
const char* kModern = R"({"id": "test-74c1", "proportion": {"ground_height": 4.2, "typical_height": 3.3, "top_height": 3.3},
  "composition": {"window": "ribbon", "window_ratio": 0.6},
  "materials": {"wall": {"name": "white render", "colour": "#f1efe9"}, "frame": {"name": "dark steel", "colour": "#2b2e31"}},
  "moves": {"ops": [{"op": "vertical_ribs", "on": "all", "spacing": 1.2, "depth": 0.3}]}})";

std::string withRoles(const std::string& rolesJson)
{
    std::string s = kModern;
    s.pop_back();
    return s + ", \"roles\": " + rolesJson + "}";
}

}  // namespace

TEST(roles74c1_role_and_relation_words)
{
    CHECK(rl::roleOf({"existing"}, {}) == "existing");
    CHECK(rl::roleOf({"Role:New"}, {}) == "new");
    CHECK(rl::roleOf({"heavy"}, {{"Arch.Role", "existing"}}) == "existing");
    CHECK(rl::roleOf({"something"}, {}).empty());
    CHECK(rl::relationOf({"relation:roof"}, {}) == "roof");
    CHECK(rl::relationOf({}, {{"Arch.Relation", "Front_Back"}}) == "front_back");
    CHECK(rl::relationOf({"relation:sideways"}, {}).empty());
    CHECK(rl::relationNames().size() == 6);
    for (const std::string& r : rl::relationNames()) CHECK(!rl::jointTypes(r).empty());
    // the schema takes the roles; a wrong relation or joint is said
    CHECK(st::validate(dn::json::parse(R"({"roles": {"relation": "stack", "joint": {"type": "shadow_gap", "size": 0.5, "colour": "existing"},
       "finish": "render", "existing": {"style": "romanesque", "composition": {"window_ratio": 0.15}}, "new": {"composition": {"window": "curtain"}}}})")
                          .value())
              .empty());
    CHECK(!st::validate(dn::json::parse(R"({"roles": {"relation": "sideways"}})").value()).empty());
    CHECK(!st::validate(dn::json::parse(R"({"roles": {"joint": {"type": "rubber"}}})").value()).empty());
    // a joint size outside its range is kept to it, said
    std::vector<std::string> notes;
    const Json j = dn::json::parse(R"({"type": "glass_link", "size": 9})").value();
    const rl::Joint jj = rl::jointFor("front_back", &j, notes);
    CHECK(jj.type == "glass_link" && std::fabs(jj.size - 4.0) < 1e-9 && !notes.empty());
    // describe_style name=roles
    const std::string t = rl::relationsText();
    CHECK(t.find("shadow_gap") != std::string::npos && t.find("existing_share") != std::string::npos);
}

TEST(roles74c1_existing_alone_in_its_own_manner)
{
    // the same mass, new and existing: the existing one has punched windows in old brick, keeps no ribs, few windows
    const auto m = box(0, 0, 0, 24, 12, 9);
    const Run n = run({m}, {""}, kModern);
    const Run e = run({m}, {"existing"}, kModern);
    CHECK(n.ok && e.ok);
    if (!n.ok || !e.ok) return std::printf("    %s %s\n", n.error.c_str(), e.error.c_str()), void();
    say(e);
    CHECK(count(n, "", "wall", "rib") + count(n, "", "frame", "rib") > 0 || count(n, "") > 0);
    CHECK(count(e, "existing") > 0 && count(e, "new") == 0);
    const ON_Color brick = wallColour(e, "existing");
    std::printf("    existing wall colour %d %d %d\n", brick.Red(), brick.Green(), brick.Blue());
    CHECK(colourDistance(brick, ON_Color(0x8e, 0x4c, 0x39)) < 30);
    // its glass far less than the modern one's
    const double gn = glassArea(n, ""), ge = glassArea(e, "");
    std::printf("    glass: new %.1f, existing %.1f\n", gn, ge);
    CHECK(ge < 0.6 * gn);
    // the style's ribs are not on it; a move that says on: existing is
    std::set<std::string> kn, ke;
    for (const Piece& p : n.pieces) kn.insert(p.kind);
    for (const Piece& p : e.pieces) ke.insert(p.kind);
    std::string moveKind;
    for (const std::string& k : kn)
        if (!k.empty() && !ke.count(k) && k.find("rib") != std::string::npos) moveKind = k;
    std::printf("    the ribs' kind: %s\n", moveKind.c_str());
    CHECK(!moveKind.empty());
    std::string onOld = kModern;
    onOld.replace(onOld.find("\"on\": \"all\""), 11, "\"on\": \"existing S\"");
    const Run e2 = run({m}, {"existing"}, onOld);
    CHECK(e2.ok && count(e2, "existing", "", moveKind) > 0);
    // existing_share 1 with no new part; joint_gap 0
    bool measured = false;
    CHECK(std::fabs(measure(e, "existing_share", &measured) - 1) < 1e-9 && measured);
    CHECK(measure(e, "joint_gap", &measured) == 0 && measured);
    measure(n, "existing_share", &measured);
    CHECK(!measured);
    // a finish and a style of its own
    const Run r = run({m}, {"existing"}, withRoles(R"({"finish": "render"})"));
    CHECK(r.ok && colourDistance(wallColour(r, "existing"), ON_Color(0xd7, 0xcd, 0xb9)) < 30);
}

TEST(roles74c1_stack_shadow_gap)
{
    // an old three-storey base, two new storeys on top: the dark band between, the new walls above it
    const Run r = run({box(0, 0, 0, 24, 12, 10.5), box(0, 0, 10.5, 24, 12, 17.1)}, {"existing", "new"}, kModern);
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.error.c_str()), void();
    say(r);
    CHECK(count(r, "existing") > 0 && count(r, "new") > 0);
    CHECK(count(r, "joint", "wall", "joint-shadow") == 1 && jointsSolid(r));
    const ON_BoundingBox old = boxOf(r, "existing"), band = boxOf(r, "joint"), fresh = boxOf(r, "new", "wall");
    std::printf("    old to %.2f, band %.2f-%.2f (x %.2f-%.2f), new walls from %.2f\n", old.m_max.z, band.m_min.z, band.m_max.z, band.m_min.x, band.m_max.x, fresh.m_min.z);
    CHECK(std::fabs(band.m_max.z - band.m_min.z - 0.45) < 0.02);
    CHECK(fresh.m_min.z >= band.m_max.z - 0.01);
    CHECK(band.m_min.x > 0.5 && band.m_max.x < 23.5);  // set back from the walls
    CHECK(colourDistance(wallColour(r, "existing"), wallColour(r, "new")) > 60);
    // the ribs only on the new storeys
    for (const Piece& p : r.pieces)
        if (p.kind.find("rib") != std::string::npos) CHECK(p.bb.m_min.z > band.m_min.z);
    const double share = measure(r, "existing_share"), gap = measure(r, "joint_gap");
    std::printf("    existing_share %.2f, joint_gap %.2f\n", share, gap);
    CHECK(share > 0.3 && share < 0.85);
    CHECK(std::fabs(gap - 0.45) < 1e-6);
    // overhang and setback
    const Run o = run({box(0, 0, 0, 24, 12, 10.5), box(0, 0, 10.5, 24, 12, 17.1)}, {"existing", "new"}, withRoles(R"({"joint": {"type": "overhang", "size": 1.0}})"));
    CHECK(o.ok && count(o, "joint", "frame", "joint-soffit") == 1 && jointsSolid(o));
    const ON_BoundingBox on = boxOf(o, "new", "wall");
    CHECK(on.m_min.x < -0.9 && on.m_max.y > 12.9);
    const Run s = run({box(0, 0, 0, 24, 12, 10.5), box(0, 0, 10.5, 24, 12, 17.1)}, {"existing", "new"}, withRoles(R"({"joint": {"type": "setback", "size": 2}})"));
    CHECK(s.ok && count(s, "joint", "glass", "joint-rail") == 1 && jointsSolid(s));
    const ON_BoundingBox sn = boxOf(s, "new", "wall");
    std::printf("    setback: new walls x %.2f-%.2f y %.2f-%.2f\n", sn.m_min.x, sn.m_max.x, sn.m_min.y, sn.m_max.y);
    say(s);
    CHECK(sn.m_min.x > 1.6 && sn.m_max.y < 10.4);  // the walls stand a wall out of the plan
}

TEST(roles74c1_front_back_glass_link)
{
    // an old front house and a new back part touching it: pulled back, a glazed link between
    const Run r = run({box(0, 0, 0, 20, 12, 9), box(20, 0, 0, 36, 12, 12.6)}, {"existing", "new"}, kModern);
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.error.c_str()), void();
    say(r);
    CHECK(count(r, "joint", "glass", "joint-link") == 1 && count(r, "joint", "frame", "joint-link") == 1 && jointsSolid(r));
    const ON_BoundingBox link = boxOf(r, "joint", "glass"), fresh = boxOf(r, "new", "wall");
    std::printf("    link x %.2f-%.2f y %.2f-%.2f z to %.2f; new from x %.2f\n", link.m_min.x, link.m_max.x, link.m_min.y, link.m_max.y, link.m_max.z, fresh.m_min.x);
    CHECK(std::fabs(fresh.m_min.x - 22.4) < 0.35);
    CHECK(link.m_min.x >= 19.9 && link.m_max.x <= fresh.m_min.x + 0.35);
    CHECK(link.m_min.y > 0.4 && link.m_max.y < 11.6 && link.m_max.z < 6);
    CHECK(std::fabs(measure(r, "joint_gap") - 2.4) < 1e-6);
    // a plain gap
    const Run g = run({box(0, 0, 0, 20, 12, 9), box(20, 0, 0, 36, 12, 12.6)}, {"existing", "new"}, withRoles(R"({"relation": "front_back", "joint": {"type": "gap", "size": 1}})"));
    CHECK(g.ok && count(g, "joint") == 0 && std::fabs(boxOf(g, "new", "wall").m_min.x - 21) < 0.35);
}

TEST(roles74c1_wrap_clear_gap)
{
    // a new glazed frame round one end of an old shed, a storey higher: kept clear, no new floors through the old
    const Run r = run({box(0, 0, 0, 30, 12, 8), box(-0.5, -0.5, 0, 10, 12.5, 11.5)}, {"existing", "new"}, kModern);
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.error.c_str()), void();
    say(r);
    const ON_BoundingBox nb = boxOf(r, "new");
    std::printf("    new x %.2f-%.2f y %.2f-%.2f\n", nb.m_min.x, nb.m_max.x, nb.m_min.y, nb.m_max.y);
    CHECK(nb.m_min.x < -1.1 && nb.m_min.y < -1.1 && nb.m_max.y > 13.1);
    for (const Piece& p : r.pieces)
        if (p.role == "new" && (p.part == "slab" || p.part == "floor" || p.part == "core")) {
            const bool through = p.bb.m_max.z < 8.05 && p.bb.m_max.x > 0.05 && p.bb.m_min.x < 29.95 && p.bb.m_max.y > 0.05 && p.bb.m_min.y < 11.95;
            if (through) std::printf("    new %s %s through the old one\n", p.part.c_str(), p.kind.c_str());
            CHECK(!through);
        }
    CHECK(count(r, "new", "glass") > 0);
    CHECK(std::fabs(measure(r, "joint_gap") - 1.2) < 1e-6);
}

TEST(roles74c1_face_frame)
{
    // one face replaced: the south facade glazed, in a proud new frame
    const Run r = run({box(0, 0, 0, 24, 12, 9)}, {"existing"}, withRoles(R"({"relation": "face", "joint": {"side": "S"}})"));
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.error.c_str()), void();
    say(r);
    CHECK(count(r, "joint", "frame", "joint-frame") == 1 && jointsSolid(r));
    const ON_BoundingBox fr = boxOf(r, "joint");
    CHECK(fr.m_min.y < -0.4 && fr.m_max.y < 1);  // on the south face, standing out
    const double south = glassArea(r, "S", 0, 12), north = glassArea(r, "N", 0, 12);
    std::printf("    glass south %.1f, north %.1f\n", south, north);
    CHECK(south > 2.5 * north);
    // via the mass's own word
    const Run m = run({box(0, 0, 0, 24, 12, 9)}, {"existing"}, kModern, {"face"});
    CHECK(m.ok && count(m, "joint", "frame", "joint-frame") == 1);
}

TEST(roles74c1_roof_ring_beam)
{
    // only the roof new: the style's pitched roof on a ring beam over the old walls
    const Run r = run({box(0, 0, 0, 20, 10, 7)}, {"existing"}, withRoles(R"({"relation": "roof"})"));
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.error.c_str()), void();
    say(r);
    CHECK(count(r, "joint", "frame", "joint-ring") == 1 && jointsSolid(r));
    const ON_BoundingBox roof = boxOf(r, "existing", "roof"), ring = boxOf(r, "joint");
    std::printf("    roof z %.2f-%.2f, ring z %.2f-%.2f\n", roof.m_min.z, roof.m_max.z, ring.m_min.z, ring.m_max.z);
    CHECK(roof.m_max.z - ring.m_max.z > 1.5);  // pitched, not flat
    CHECK(roof.m_min.x < -0.5);                // reaching out
    CHECK(std::fabs(measure(r, "joint_gap") - 0.5) < 1e-6);
}

TEST(roles74c1_inside_insertion)
{
    // the shell kept, an insertion in the new colour seen through framed openings; given as a mass, or made
    const Run r = run({box(0, 0, 0, 9, 25, 9)}, {"existing"}, withRoles(R"({"relation": "inside", "joint": {"side": "E"}})"));
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.error.c_str()), void();
    say(r);
    CHECK(count(r, "joint", "wall", "insert") == 1 && count(r, "joint", "frame", "joint-opening") == 1 && jointsSolid(r));
    const ON_BoundingBox ins = boxOf(r, "joint", "wall", "insert");
    CHECK(ins.m_min.x > 1 && ins.m_max.x < 8 && ins.m_max.z < 8.5);
    const Run g = run({box(0, 0, 0, 9, 25, 9), box(2, 5, 0, 7, 20, 5)}, {"existing", "new"}, kModern);
    CHECK(g.ok && count(g, "joint", "wall", "insert") == 1 && count(g, "new") == 0);
    say(g);
}

TEST(roles74c1_brief_reads_old_and_new)
{
    df::Given g;
    g.say = "在一栋老砖楼上加两层";
    df::Brief b = df::read(g);
    std::printf("    %s\n", df::readingText(b, {"neutral", "test"}, {}).c_str());
    CHECK(b.existing && b.relation == "stack" && b.newStoreys == 2 && b.finish == "brick" && b.storeys != 2);
    g.say = "老厂房改成美术馆";
    b = df::read(g);
    CHECK(b.existing && b.relation == "front_back" && b.what.find("industrial") != std::string::npos);
    g.say = "renovation of an old warehouse with a new roof";
    b = df::read(g);
    CHECK(b.existing && b.relation == "roof");
    g.say = "70 年代板楼改造";  // 74D's renovation: the block's skin, no old / new split
    b = df::read(g);
    CHECK(!b.existing && b.renovation);
    g.say = "河边的小民宿，保留场地里的树";
    CHECK(!df::read(g).existing);
    std::string rel;
    CHECK(df::saysExisting("an old stone chapel turned into a cinema, a new interior insert", &rel) && rel == "inside");
    // the brief end to end on its masses: the old brick block and two storeys on top, in the style chosen for it
    g.say = "在一栋老砖楼上加两层";
    b = df::read(g);
    const df::StyleChoice sc = df::chooseStyle(g, b);
    Json style;
    std::string why;
    CHECK(st::resolve(sc.id, style, why));
    const double H = b.height, h2 = b.newStoreys * b.storeyHeight;
    const Run r = run({box(0, 0, 0, b.width, b.depth, H), box(0, 0, H, b.width, b.depth, H + h2)}, {"existing", "new"}, dn::json::write(style));
    CHECK(r.ok);
    say(r);
    CHECK(count(r, "existing") > 0 && count(r, "new") > 0 && count(r, "joint") > 0 && jointsSolid(r));
    CHECK(colourDistance(wallColour(r, "existing"), wallColour(r, "new")) > 40);
}
