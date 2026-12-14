// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74B: apply_move in the document (DesignMovesApply.h): the building made again with the design move laid over its
// style, through the arch.building node as ArchStyle makes it, then measured.
#include "core/arch/DesignMovesApply.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <cstdio>
#include <set>
#include <sstream>
#include <tuple>

#include "core/Document.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/MassRoles.h"  // card 74C1
#include "core/arch/StyleMoves.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/MassGroup.h"
#include "core/nodes/NodeGraph.h"

namespace dn::arch::design_moves {

namespace {

namespace st = dn::arch::style;
namespace at = dn::nodes::attr;

constexpr const char* kMovesKey = "Arch.Moves";  // the design moves applied to a building's pieces (JSON list)

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s.empty() ? "0" : s;
}

std::string userText(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

std::string layerName(const Document& doc, const Object& o)
{
    if (o.layer < 0 || size_t(o.layer) >= doc.layers().size()) return {};
    const dn::Layer& L = doc.layers()[size_t(o.layer)];
    std::string name = L.name;
    if (L.parent >= 0 && size_t(L.parent) < doc.layers().size()) name = doc.layers()[size_t(L.parent)].name + "::" + name;
    return name;
}

bool isPiece(const Object& o) { return !userText(o, "Arch.Style").empty(); }

bool isSolid(const Object& o)
{
    const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
    const ON_Extrusion* e = ON_Extrusion::Cast(o.geometry.get());
    return (b && b->IsSolid()) || (e && e->IsSolid());
}

// A mass: a closed solid that is no building's piece, on no Building layer and not kept aside by Typology=Regroup.
bool isMass(const Document& doc, const Object& o)
{
    if (!o.geometry || isPiece(o) || !isSolid(o)) return false;
    const std::string layer = layerName(doc, o);
    return fit::partOfLayer(layer).empty() && layer != fit::kOriginalMassLayer;
}

ON_BoundingBox boxOf(const Object& o)
{
    ON_BoundingBox b;
    if (o.geometry) o.geometry->GetBoundingBox(b, false);
    return b;
}

// A building stands on a mass when its box's centre is over the mass's box in plan (as ArchMove reads it).
bool standsOn(const ON_BoundingBox& mass, const ON_BoundingBox& building)
{
    if (!mass.IsValid() || !building.IsValid()) return false;
    const ON_3dPoint c = building.Center();
    return c.x >= mass.m_min.x && c.x <= mass.m_max.x && c.y >= mass.m_min.y && c.y <= mass.m_max.y;
}

bool overlapPlan(const ON_BoundingBox& a, const ON_BoundingBox& b, double pad)
{
    return a.m_min.x <= b.m_max.x + pad && b.m_min.x <= a.m_max.x + pad && a.m_min.y <= b.m_max.y + pad && b.m_min.y <= a.m_max.y + pad;
}

// The buildings in the document: pieces by the label their names give ("Building 2 / 3F / wall"), split where pieces of
// the same label stand apart (each ArchStyle run numbers its buildings from 1).
struct Group {
    std::vector<ObjectId> ids;
    ON_BoundingBox box;
    std::string style, moves;
};
std::vector<Group> buildings(const Document& doc, double metre)
{
    std::map<std::string, std::vector<Group>> byLabel;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !isPiece(o)) continue;
        const std::string label = o.name.substr(0, o.name.find(" / "));
        const ON_BoundingBox b = boxOf(o);
        auto& gs = byLabel[label];
        Group* into = nullptr;
        for (Group& g : gs)
            if (overlapPlan(g.box, b, 0.5 * metre)) into = &g;
        if (!into) gs.push_back({}), into = &gs.back();
        into->ids.push_back(o.id);
        into->box.Union(b);
        if (into->style.empty()) into->style = userText(o, "Arch.Style");
        if (into->moves.empty()) into->moves = userText(o, kMovesKey);
    }
    std::vector<Group> out;
    for (auto& [label, gs] : byLabel) {
        // groups of one label grown into each other
        for (bool merged = true; merged;) {
            merged = false;
            for (size_t i = 0; i < gs.size() && !merged; ++i)
                for (size_t j = i + 1; j < gs.size() && !merged; ++j)
                    if (overlapPlan(gs[i].box, gs[j].box, 0.5 * metre)) {
                        gs[i].ids.insert(gs[i].ids.end(), gs[j].ids.begin(), gs[j].ids.end());
                        gs[i].box.Union(gs[j].box);
                        if (gs[i].moves.empty()) gs[i].moves = gs[j].moves;
                        gs.erase(gs.begin() + long(j));
                        merged = true;
                    }
        }
        for (Group& g : gs) out.push_back(std::move(g));
    }
    return out;
}

std::string text(const at::AttrPtr& a, const char* name)
{
    const at::Column* c = a ? a->find(name) : nullptr;
    if (!c || c->domain != at::Domain::Detail || c->size() != 1 || c->type != at::AType::Text) return {};
    return c->txt[0];
}
double number(const at::AttrPtr& a, const char* name, double fallback)
{
    const at::Column* c = a ? a->find(name) : nullptr;
    if (!c || c->domain != at::Domain::Detail || c->size() != 1) return fallback;
    return c->numberAt(0);
}

std::string listOf(const std::vector<std::string>& v, const char* sep = ", ")
{
    std::string out;
    for (const auto& x : v) out += (out.empty() ? "" : sep) + x;
    return out;
}

// The units' states as lines: per storey, each unit's tier(s) and values.
std::string unitsText(const std::vector<dn::arch::states::UnitRecord>& units, size_t most)
{
    std::ostringstream o;
    std::map<std::string, std::vector<const dn::arch::states::UnitRecord*>> byOp;
    for (const auto& u : units) byOp[u.op].push_back(&u);
    for (const auto& [op, list] : byOp) {
        std::map<std::string, int> tally;
        int parts = 0;
        for (const auto* u : list)
            for (const auto& [tier, v] : u->parts) ++tally[tier], ++parts;
        const bool angle = op == "stick_lattice";
        o << "Per unit, " << op << " (" << list.size() << (angle ? " leaves" : " homes") << ", " << parts << (angle ? " leaves" : " panels") << "; drawn ";
        bool first = true;
        for (const auto& [tier, n] : tally) o << (first ? "" : ", ") << tier << " " << int(std::lround(100.0 * n / std::max(1, parts))) << " %", first = false;
        o << "; " << (angle ? "the angle each leaf is opened, degrees" : "how far each panel is drawn down, a share of the opening") << "):\n";
        int lastStorey = -1;
        size_t shown = 0;
        std::string line;
        for (const auto* u : list) {
            if (shown >= most) break;
            if (u->storey != lastStorey) {
                if (!line.empty()) o << line << "\n";
                line = "  " + std::to_string(u->storey) + "F:";
                lastStorey = u->storey;
            }
            line += " f" + std::to_string(u->facade) + "/" + std::to_string(u->unit + 1) + (u->colour.empty() ? "" : " " + u->colour) + " ";
            std::string vals;
            for (const auto& [tier, v] : u->parts) vals += (vals.empty() ? "" : "|") + tier + " " + num(v);
            line += vals + ";";
            ++shown;
        }
        if (!line.empty()) o << line << "\n";
        if (list.size() > shown) o << "  ... and " << (list.size() - shown) << " more units (the same seed draws them the same)\n";
    }
    return o.str();
}

// What is wrong with the client's params for this entry: a step or key the entry's ops do not read, a number outside
// what the executor takes. Empty when they are right.
std::string paramProblem(const Json& e, const Json& params, const Resolved& r)
{
    if (!params.isObject()) return {};
    const Json* steps = e.get("steps");
    for (const auto& [k, v] : params.fields) {
        const size_t dot = k.find('.');
        const bool stepped = dot != std::string::npos && std::isdigit(static_cast<unsigned char>(k[0]));
        const std::string key = stepped ? k.substr(dot + 1) : k;
        std::vector<int> which;
        if (stepped) {
            const int s = std::atoi(k.substr(0, dot).c_str());
            if (!steps || s < 0 || size_t(s) >= steps->items.size())
                return "params " + k + ": the entry has steps 0 to " + std::to_string(steps ? int(steps->items.size()) - 1 : -1);
            which.push_back(s);
        } else if (steps) {
            for (size_t i = 0; i < steps->items.size(); ++i) which.push_back(int(i));
        }
        bool read = false;
        std::vector<std::string> names;
        for (int s : which) {
            const Json& st = steps->items[size_t(s)];
            if (const Json* set = st.get("set")) {
                for (const auto& [f, x] : set->fields) names.push_back(f), read = read || f == key;
                continue;
            }
            if (const auto* ps = paramsOf(st.str("op")))
                for (const Param& p : *ps) names.push_back(p.key), read = read || p.key == key;
        }
        if (!read) {
            std::string best;
            size_t bd = 3;
            for (const std::string& n : names) {
                // a near name: the same but for a letter or two
                size_t d = n.size() > key.size() ? n.size() - key.size() : key.size() - n.size();
                size_t same = 0;
                for (size_t i = 0; i < std::min(n.size(), key.size()); ++i) same += n[i] == key[i] ? 1 : 0;
                d += std::min(n.size(), key.size()) - same;
                if (d < bd) bd = d, best = n;
            }
            return "params " + k + ": " + (stepped ? "step " + k.substr(0, dot) + " reads no " + key : "no step reads " + key) +
                   (best.empty() ? std::string() : " (did you mean " + best + "?)") + " (describe_move lists the keys)";
        }
    }
    // the values drawn against what the executor takes
    for (const Json& op : r.ops.items)
        if (const auto* ps = paramsOf(op.str("op")))
            for (const Param& p : *ps) {
                const Json* v = op.get(p.key);
                if (!v || !v->isNumber() || (p.kind != "number" && p.kind != "integer") || !(p.hi > p.lo)) continue;
                if (v->n < p.lo - 1e-9 || v->n > p.hi + 1e-9)
                    return "params: " + op.str("op") + " " + p.key + " = " + num(v->n) + " is outside what the executor takes (" + num(p.lo) + " to " + num(p.hi) + ")";
            }
    return {};
}

}  // namespace

Applied apply(dn::Document& doc, const ApplyArgs& a)
{
    Applied out;
    const Json* e = entry(a.id);
    if (!e) {
        const std::string near = nearestIds(a.id);
        out.why = "no design move \"" + a.id + "\"" + (near.empty() ? std::string() : " (" + near + ")") + "; find_moves finds them by words";
        return out;
    }
    if (!usable(a.id)) return out.why = "the design move " + a.id + " is broken (the library's problems say why)", out;
    if (e->str("status") == "needs_op") {
        std::string miss;
        if (const Json* m = e->get("missing"); m && m->isArray())
            for (const Json& x : m->items) miss += (miss.empty() ? "" : "; ") + x.str("op") + (x.str("what").empty() ? std::string() : " (" + x.str("what") + ")");
        out.why = a.id + " cannot be made yet: the executor lacks " + miss + ".";
        if (const std::string w = e->str("workaround", e->str("workaround_zh")); !w.empty()) out.why += " Workaround: " + w;
        out.why += " Nothing was done.";
        return out;
    }
    const double metre = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const Object* t = doc.find(a.target);
    if (!t || !t->geometry) return out.why = "no object " + std::to_string(a.target) + " (target is a mass's id or one object of a building; get_scene lists them)", out;

    // the masses and the buildings standing on them
    const std::vector<Group> all = buildings(doc, metre);
    std::vector<const Group*> on;
    std::vector<ObjectId> masses;
    if (isMass(doc, *t)) {
        masses.push_back(t->id);
    } else if (isPiece(*t)) {
        const Group* g = nullptr;
        for (const Group& x : all)
            if (std::find(x.ids.begin(), x.ids.end(), t->id) != x.ids.end()) g = &x;
        if (g)
            for (const Object& o : doc.objects())
                if (isMass(doc, o) && standsOn(boxOf(o), g->box)) masses.push_back(o.id);
        if (masses.empty())
            return out.why = "object " + std::to_string(a.target) + " is part of a building whose mass is not in the model (ArchStyle keeps it hidden; was it deleted?): apply_move builds on a mass", out;
    } else {
        return out.why = "object " + std::to_string(a.target) + " is neither a mass (a closed solid) nor part of a building ArchStyle made", out;
    }
    // card 74C1: a mass tagged existing or new brings the other masses so tagged that touch it (the old building and
    // the new parts are built together: the joint between them needs both)
    {
        auto tagged = [](const Object& o) {
            const std::string r = dn::arch::roles::roleOf(o.tags, o.userStrings);
            return r == "existing" || r == "new";
        };
        bool any = false;
        for (ObjectId m : masses)
            if (const Object* o = doc.find(m); o && tagged(*o)) any = true;
        if (any)
            for (bool grew = true; grew;) {
                grew = false;
                for (const Object& o : doc.objects()) {
                    if (std::find(masses.begin(), masses.end(), o.id) != masses.end() || !isMass(doc, o) || !tagged(o)) continue;
                    ON_BoundingBox ob = boxOf(o);
                    const double slack = 6 * metre;
                    ob.m_min -= ON_3dVector(slack, slack, 0.5 * metre), ob.m_max += ON_3dVector(slack, slack, 0.5 * metre);
                    for (ObjectId m : masses)
                        if (ob.Intersection(boxOf(*doc.find(m)))) {
                            masses.push_back(o.id);
                            grew = true;
                            break;
                        }
                }
            }
    }
    std::vector<ON_BoundingBox> massBoxes;
    for (ObjectId m : masses) massBoxes.push_back(boxOf(*doc.find(m)));
    for (const Group& g : all)
        if (std::any_of(massBoxes.begin(), massBoxes.end(), [&](const ON_BoundingBox& b) { return standsOn(b, g.box); })) on.push_back(&g);

    // the style: given, else the building's own, else neutral; the design moves on it before, this one laid last
    out.style = !a.style.empty() ? a.style : !on.empty() && !on.front()->style.empty() ? on.front()->style : std::string("neutral");
    for (const Group* g : on) {
        if (g->moves.empty()) continue;
        if (const auto v = json::parse(g->moves); v && v->isArray())
            for (const Json& x : v->items)
                if (x.isObject() && !x.str("move").empty() && x.str("move") != a.id) out.stack.push_back(x);
        break;
    }
    // card 74I: the moves given to lay under this one (in the same build)
    for (const std::string& u : a.under) {
        if (u == a.id || std::any_of(out.stack.begin(), out.stack.end(), [&](const Json& x) { return x.str("move") == u; })) continue;
        const Json* ue = entry(u);
        if (!ue) return out.why = "under: no design move \"" + u + "\"", out;
        if (ue->str("status") == "needs_op") return out.why = "under: " + u + " cannot be made yet (needs_op). Nothing was done.", out;
        Json x = Json::object();
        x.set("move", Json::string(u));
        x.set("seed", Json::number(a.seed));
        out.stack.push_back(x);
    }
    Json ref = Json::object();
    ref.set("move", Json::string(a.id));
    ref.set("seed", Json::number(a.seed));
    if (a.params.isObject() && !a.params.fields.empty()) ref.set("params", a.params);
    out.stack.push_back(ref);

    Json style;
    std::string why;
    if (!st::resolve(out.style, style, why)) return out.why = "style " + out.style + ": " + why, out;
    // card 74D: the masses' size, for the steps sized to it (fit)
    MassSize size;
    {
        ON_BoundingBox ub;
        for (const ON_BoundingBox& b : massBoxes) ub.Union(b);
        if (ub.IsValid() && metre > 0) {
            const double x = (ub.m_max.x - ub.m_min.x) / metre, y = (ub.m_max.y - ub.m_min.y) / metre;
            size.longSide = std::max(x, y), size.shortSide = std::min(x, y), size.height = (ub.m_max.z - ub.m_min.z) / metre;
        }
    }
    out.size = size;
    std::vector<std::string> notes;
    for (size_t i = 0; i < out.stack.size(); ++i) {
        const Json& x = out.stack[i];
        const bool mine = i + 1 == out.stack.size();
        const Json* ov = x.get("params");
        const Resolved r = resolve(x.str("move"), x.get("seed") ? int(x.get("seed")->n) : 1, ov ? *ov : Json(), size);
        if (!r.ok) return out.why = x.str("move") + ": " + r.why, out;
        if (mine)
            if (const std::string p = paramProblem(*e, a.params, r); !p.empty()) return out.why = p + ". Nothing was done.", out;
        Json next;
        if (!applyTo(style, r, next, why)) return out.why = x.str("move") + " on " + out.style + ": " + why, out;
        style = std::move(next);
        if (mine) out.r = r;
        else if (std::find(a.under.begin(), a.under.end(), x.str("move")) != a.under.end()) out.underPicks.push_back({x.str("move"), r.picks});
        else if (conflict(x.str("move"), a.id)) notes.push_back(a.id + " conflicts with " + x.str("move") + ", already on this building (both are built; undo, or apply the other again to choose)");
    }

    // the masses as ArchStyle hands them over (a role tag heavy / light / existing / new, or Arch.Role; card 74C1: the
    // relation said on a mass)
    std::vector<std::shared_ptr<const ON_Geometry>> geoms;
    std::vector<std::string> roles, relations;
    std::vector<nodes::MassUse> uses;
    for (ObjectId m : masses) {
        const Object* o = doc.find(m);
        geoms.push_back(o->geometry);
        roles.push_back(dn::arch::roles::roleOf(o->tags, o->userStrings));
        relations.push_back(dn::arch::roles::relationOf(o->tags, o->userStrings));
        uses.push_back(dn::arch::roles::useOf(o->tags, o->userStrings));  // card 74J / 74K: the programme's use, storeys, windows
    }
    nodes::Graph g;
    const nodes::NodeId node = g.add("arch.building");
    g.setValue(node, "Masses", nodes::groupedMasses(geoms, {}, roles, relations, uses));
    g.setValue(node, "Style", {nodes::Value::text(json::write(style))});
    g.setValue(node, "Unit Plans", {nodes::Value::text("off")});
    nodes::EvalContext ec;
    ec.model = &doc;
    std::vector<dn::arch::states::UnitRecord> units;
    std::vector<std::string> lines;
    {
        struct Logs {
            Logs(std::vector<dn::arch::states::UnitRecord>* u, std::vector<std::string>* l)
            {
                dn::arch::states::unitLog() = u;
                dn::arch::moves::reportLog() = l;
            }
            ~Logs()
            {
                dn::arch::states::unitLog() = nullptr;
                dn::arch::moves::reportLog() = nullptr;
            }
        } logs(&units, &lines);
        nodes::Evaluator ev(g);
        ev.runAll(ec);
    }
    const nodes::NodeState* state = g.state(node);
    if (!state || !state->error.empty()) return out.why = "the building could not be made: " + (state ? state->error : std::string("no answer")), out;

    // what was made, measured before it is baked
    std::vector<PieceView> pieces;
    for (const nodes::Data& d : state->outputs)
        for (const nodes::Value& v : d) {
            const auto* gp = v.asGeometry();
            if (!gp || !*gp) continue;
            const at::AttrPtr attrs = at::attributesOf(v);
            PieceView p;
            p.part = text(attrs, "part");
            if (p.part.empty()) continue;
            p.kind = text(attrs, "kind");
            p.storey = int(number(attrs, "storey", 0));
            p.area = number(attrs, "area", 0);
            p.role = text(attrs, "role");      // card 74C1
            p.joint = number(attrs, "joint", 0);
            p.geometry = at::bareGeometry(*gp);
            pieces.push_back(std::move(p));
        }
    if (pieces.empty()) return out.why = "the building came out empty" + (state->warnings.empty() ? std::string() : ": " + listOf(state->warnings, "; ")), out;
    out.checks = checks(*e, pieces, geoms, metre);
    // card 74D: the moves applied before still hold? (a later move may hide or undo an earlier one's signature)
    for (size_t i = 0; i + 1 < out.stack.size(); ++i)
        if (const Json* pe = entry(out.stack[i].str("move")))
            out.others.push_back({out.stack[i].str("move"), checks(*pe, pieces, geoms, metre)});

    // into the model: the buildings on these masses before taken away, the new one baked, the masses hidden
    for (const Group* gr : on)
        for (ObjectId id : gr->ids)
            if (doc.find(id)) doc.remove(id), ++out.replaced;
    doc.holdUndo(true);
    out.made = nodes::bake(g, {node}, doc);
    doc.holdUndo(false);
    for (ObjectId m : masses) doc.setState(m, true, false);
    Json stack = Json::array();
    for (const Json& x : out.stack) stack.push(x);
    const std::string stackText = json::write(stack);
    for (ObjectId id : out.made)
        if (const Object* o = doc.find(id)) {
            auto us = o->userStrings;
            us.erase(std::remove_if(us.begin(), us.end(), [](const auto& kv) { return kv.first == kMovesKey; }), us.end());
            us.push_back({kMovesKey, stackText});
            doc.setObjectUserStrings(id, us);
        }
    out.masses = masses;

    // the executor's report: this move's lines (named after the entry), each unit's state for its ops
    std::set<std::string> myOps;
    for (const Json& op : out.r.ops.items) myOps.insert(op.str("op"));
    for (const std::string& l : lines) {
        if (l.find("(" + a.id) == std::string::npos) continue;
        if (std::find(out.moveLines.begin(), out.moveLines.end(), l) == out.moveLines.end()) out.moveLines.push_back(l);
    }
    for (const std::string& w : state->warnings)
        if (w.rfind("move ", 0) == 0) out.gaps.push_back(w);
    {
        // one record a unit (a move run again for its time limit draws the same: the last kept)
        std::map<std::tuple<std::string, int, int, int>, size_t> at;
        for (auto& u : units) {
            if (!myOps.count(u.op)) continue;
            const auto key = std::make_tuple(u.op, u.storey, u.facade, u.unit);
            if (auto it = at.find(key); it != at.end()) out.units[it->second] = u;
            else at[key] = out.units.size(), out.units.push_back(u);
        }
        std::sort(out.units.begin(), out.units.end(), [](const auto& x, const auto& y) {
            return std::tie(x.op, x.storey, x.facade, x.unit) < std::tie(y.op, y.storey, y.facade, y.unit);
        });
    }

    // the answer
    std::ostringstream o;
    o << "apply_move " << a.id << " (" << e->str("name_zh") << " / " << e->str("name") << ") on " << (masses.size() == 1 ? "mass " : "masses ");
    for (size_t i = 0; i < masses.size(); ++i) o << (i ? ", " : "") << masses[i];
    o << " in the style " << out.style << ", seed " << a.seed << ": done as one undo step.\n";
    o << "Made " << out.made.size() << " objects on the Building layers; the mass" << (masses.size() == 1 ? " is" : "es are") << " hidden.";
    if (out.replaced) o << " The building there before (" << out.replaced << " objects) was taken away.";
    o << "\n";
    if (out.stack.size() > 1) {
        std::vector<std::string> ids;
        for (const Json& x : out.stack) ids.push_back(x.str("move") + " (seed " + num(x.num("seed", 1)) + ")");
        o << "Design moves on this building, in order: " << listOf(ids) << " (kept on its pieces as " << kMovesKey << ").\n";
    }
    if (!out.r.variantsMissing.empty()) o << "Variants not made yet (the signature was made): " << listOf(out.r.variantsMissing, "; ") << ".\n";
    if (e->str("status") == "partial") {
        std::vector<std::string> miss;
        for (const std::string& m : out.r.missing) miss.push_back(m);
        o << "Partial: what the executor has was made; missing: " << listOf(miss, "; ") << ".";
        if (const std::string w = e->str("workaround", e->str("workaround_zh")); !w.empty()) o << " Workaround: " << w;
        o << "\n";
    }
    for (const auto& [uid, picks] : out.underPicks) {
        if (picks.empty()) continue;
        o << "Values drawn for " << uid << " (laid under, seed " << a.seed << "):\n";
        for (const Pick& p : picks) o << "- step " << p.step << " " << p.key << " = " << p.value << (p.from.empty() ? std::string() : "   (from " + p.from + ")") << "\n";
    }
    if (!out.r.picks.empty()) {
        o << "Values drawn (seed " << a.seed << "):\n";
        for (const Pick& p : out.r.picks) o << "- step " << p.step << " " << p.key << " = " << p.value << (p.from.empty() ? std::string() : "   (from " + p.from + ")") << "\n";
    }
    if (!out.units.empty()) o << unitsText(out.units, 48);
    if (!out.moveLines.empty()) {
        o << "What each step did:\n";
        for (const std::string& l : out.moveLines) o << "  " << l << "\n";
    }
    for (const std::string& gp : out.gaps) o << "  not made: " << gp << "\n";
    if (!out.checks.empty()) {
        int pass = 0;
        for (const auto& c : out.checks) pass += c.pass ? 1 : 0;
        o << "Checks (" << pass << " of " << out.checks.size() << " pass):\n";
        for (const auto& c : out.checks)
            o << "- " << c.measure << " = " << (c.measured ? num(c.value) : std::string("not measured")) << ": " << (c.pass ? "pass" : "FAIL") << (c.miss.empty() ? std::string() : " (" + c.miss + ")")
              << (c.what.empty() ? std::string() : " - " + c.what) << "\n";
    }
    for (const auto& [mid, cs] : out.others) {
        int pass = 0;
        for (const auto& c : cs) pass += c.pass ? 1 : 0;
        o << "Checks of " << mid << ", applied before (" << pass << " of " << cs.size() << " pass):\n";
        for (const auto& c : cs)
            o << "- " << c.measure << " = " << (c.measured ? num(c.value) : std::string("not measured")) << ": " << (c.pass ? "pass" : "FAIL") << (c.miss.empty() ? std::string() : " (" + c.miss + ")")
              << (c.what.empty() ? std::string() : " - " + c.what) << "\n";
    }
    for (const std::string& n : notes) o << "note: " << n << "\n";
    o << "Look at it: screenshot view=\"Perspective\" from=\"SW\". Another seed draws other values (apply_move again: it replaces this one); undo once takes it back.";
    out.text = o.str();
    out.ok = true;
    return out;
}

}  // namespace dn::arch::design_moves
