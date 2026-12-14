// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72F (docs/commands/batch72_node_ecosystem.md, "72F"): Space Graph (space.graph), rooms, masses or a Building Rules
// building made a graph of cells, shared faces and openings; Space Query (space.query), its questions. See
// core/SpaceGraph.h.
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

#include "core/Document.h"
#include "core/SpaceGraph.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace at = dn::nodes::attr;
namespace sp = dn::space;

constexpr const char* kCat = "Architecture";

double metreOf(const EvalContext& ctx) { return ctx.model ? ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.model->units()) : 1.0; }

std::string attrText(const at::AttrPtr& a, const char* name)
{
    if (!a) return {};
    const at::Column* c = a->find(name);
    if (!c || c->size() == 0) return {};
    if (c->type == at::AType::Text) return c->txt[0];
    if (c->type == at::AType::Integer) return std::to_string(c->ints[0]);
    if (c->type == at::AType::Number) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", c->num[0]);
        return b;
    }
    return {};
}

bool attrInt(const at::AttrPtr& a, const char* name, long long& out)
{
    if (!a) return false;
    const at::Column* c = a->find(name);
    if (!c || c->size() == 0) return false;
    if (c->type == at::AType::Integer) out = c->ints[0];
    else if (c->type == at::AType::Number) out = (long long)std::llround(c->num[0]);
    else return false;
    return true;
}

bool closedSolid(const ON_Geometry& g)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return b->IsSolid();
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) return e->IsCapped() == 3 || e->IsSolid();
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) return m->IsClosed();
    return ON_SubD::Cast(&g) != nullptr;
}

// An opening from a geometry (a door, window or stair object): at its foot's middle (a stair: from its foot to its top).
sp::OpeningIn openingOf(const ON_Geometry& g, sp::OpeningKind k)
{
    sp::OpeningIn x;
    x.kind = k;
    ON_BoundingBox bb;
    g.GetBoundingBox(bb, false);
    const ON_3dPoint c = bb.Center();
    x.at = ON_3dPoint(c.x, c.y, bb.m_min.z);
    if (k == sp::OpeningKind::Stair) x.to = ON_3dPoint(c.x, c.y, bb.m_max.z);
    x.width = std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y);
    x.height = bb.m_max.z - bb.m_min.z;
    return x;
}

Value polyline(const std::vector<ON_3dPoint>& pts, bool closed, at::AttrPtr attrs = nullptr)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    if (closed && pts.size() > 2) pl.Append(pts.front());
    auto* c = new ON_PolylineCurve(pl);
    Value v = geometry(c);
    return attrs ? at::withAttributes(v, attrs) : v;
}

at::AttrPtr cellAttrs(const sp::Cell& c, double M)
{
    auto a = std::make_shared<at::Attributes>();
    auto detail = [&](const char* name, at::AType t, const Value& v) { a->columns.push_back(at::makeColumn(name, at::Domain::Detail, t, 1, &v)); };
    detail("name", at::AType::Text, Value::text(c.name));
    detail("function", at::AType::Text, Value::text(c.function));
    detail("kind", at::AType::Text, Value::text(c.kind));
    detail("level", at::AType::Integer, Value::integer(c.level));
    detail("area", at::AType::Number, Value::number(c.area));
    detail("area_m2", at::AType::Number, Value::number(c.area / (M * M)));
    detail("windows", at::AType::Integer, Value::integer(c.windows));
    detail("circulation", at::AType::Integer, Value::integer(c.circulation ? 1 : 0));
    return a;
}

std::vector<NodeKind> spaceKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("space.graph", "Space Graph", kCat);
        Port open = in("Open Plan", Type::Text, text("auto"));
        open.choices = [] {
            return std::vector<std::pair<std::string, std::string>>{{"auto", "auto"}, {"yes", "yes"}, {"no", "no"}};
        };
        k.inputs = {whole("Spaces", Type::Geometry),
                    maybe(whole("Doors", Type::Geometry)),
                    maybe(whole("Windows", Type::Geometry)),
                    maybe(in("Entrance", Type::Text)),
                    in("Gap", Type::Number, num(0)),
                    in("Wall", Type::Number, num(0)),
                    open};
        Port plans = out("Plans", Type::Geometry), centres = out("Centres", Type::Point), names = out("Names", Type::Text), levels = out("Levels", Type::Integer),
             areas = out("Areas", Type::Number), beside = out("Beside", Type::Geometry), joined = out("Connected", Type::Geometry), walls = out("Walls", Type::Geometry),
             openings = out("Openings", Type::Point), graph = out("Graph", Type::Text), report = out("Report", Type::Text);
        for (Port* p : {&plans, &centres, &names, &levels, &areas, &beside, &joined, &walls, &openings, &report}) p->list = true;
        k.outputs = {plans, centres, names, levels, areas, beside, joined, walls, openings, graph, report};
        k.run = [](RunArgs& a, std::string& error) {
            const double M = metreOf(a.ctx);
            const double tol = tolerance(a.ctx);
            const double gap = number(a.in[4]), wall = number(a.in[5]);
            if (!finite(gap, error) || !finite(wall, error)) return false;
            if (gap < 0 || wall < 0) {
                error = tr("Gap and Wall are 0 (the default) or more.");
                return false;
            }
            std::vector<sp::CellIn> cells;
            std::vector<sp::OpeningIn> openingsIn;
            std::vector<std::string> notes;
            // Building Rules pieces (they say their part) by building; the rest: masses, rooms, or openings by kind.
            std::map<long long, std::vector<sp::PieceIn>> pieces;
            int skipped = 0;
            for (const Value& v : a.in[0]) {
                const ON_Geometry* g = geometryOf(v);
                if (!g) continue;
                const at::AttrPtr attrs = at::attributesOf(v);
                const std::string part = attrText(attrs, "part");
                if (!part.empty()) {
                    sp::PieceIn p;
                    p.part = part;
                    long long s = 0, b = 0;
                    attrInt(attrs, "storey", s);
                    attrInt(attrs, "building", b);
                    p.storey = int(s), p.function = attrText(attrs, "function"), p.unit = attrText(attrs, "unit"), p.kind = attrText(attrs, "kind");
                    p.geometry = g;
                    pieces[b].push_back(p);
                    continue;
                }
                sp::OpeningKind ok;
                if (sp::readOpeningKind(attrText(attrs, "kind"), ok) || sp::readOpeningKind(attrText(attrs, "opening"), ok)) {
                    openingsIn.push_back(openingOf(*g, ok));
                    continue;
                }
                if (!closedSolid(*g)) {
                    ++skipped;
                    continue;
                }
                sp::CellIn c;
                c.plan = sp::planAtFoot(*g, tol, c.z0, c.z1);
                if (c.plan.empty()) continue;
                c.name = attrText(attrs, "name");
                if (c.name.empty()) c.name = attrText(attrs, "room");
                c.function = attrText(attrs, "function");
                if (c.function.empty()) c.function = attrText(attrs, "use");
                c.kind = attrText(attrs, "kind");
                if (c.kind.empty()) c.kind = "mass";
                long long lv = -1;
                if (attrInt(attrs, "level", lv)) c.level = int(lv);
                cells.push_back(std::move(c));
            }
            for (auto& [b, ps] : pieces) {
                std::vector<sp::CellIn> cs;
                std::vector<sp::OpeningIn> os;
                sp::fromPieces(ps, M, wall > 0 ? wall : 0.3 * M, cs, os, notes);
                if (pieces.size() > 1)
                    for (sp::CellIn& c : cs) c.name = "Building " + std::to_string(b + 1) + " " + c.name;
                const int off = int(cells.size());
                for (sp::OpeningIn& o : os) {
                    if (o.a >= 0) o.a += off;
                    if (o.b >= 0) o.b += off;
                    openingsIn.push_back(o);
                }
                for (sp::CellIn& c : cs) cells.push_back(std::move(c));
            }
            for (size_t input = 1; input <= 2; ++input)
                for (const Value& v : a.in[input]) {
                    const ON_Geometry* g = geometryOf(v);
                    if (!g) continue;
                    sp::OpeningKind ok = input == 1 ? sp::OpeningKind::Door : sp::OpeningKind::Window;
                    sp::readOpeningKind(attrText(at::attributesOf(v), "kind"), ok);
                    openingsIn.push_back(openingOf(*g, ok));
                }
            if (cells.empty()) {
                error = tr("Spaces has no cells: give closed solids (rooms or masses), or a Building Rules building's Floors, Flats and Cores.");
                return false;
            }
            sp::Options o;
            o.mm = M / 1000;
            o.gap = gap;
            o.openPlan = words(a.in[6]);
            if (!words(a.in[3]).empty()) o.entrances = {words(a.in[3])};
            sp::Graph G = sp::build(cells, openingsIn, o);
            G.source = pieces.empty() ? "masses" : "rules";
            G.notes.insert(G.notes.begin(), notes.begin(), notes.end());
            if (skipped) G.notes.push_back(std::to_string(skipped) + " pieces of Spaces are no closed solids and say no opening kind: left out");
            for (const sp::Cell& c : G.cells) {
                const at::AttrPtr attrs = cellAttrs(c, M);
                for (const sp::Region& r : c.plan) {
                    std::vector<ON_3dPoint> pts;
                    for (const sp::Pt& p : r.outer) pts.push_back(ON_3dPoint(p.x, p.y, c.z0));
                    a.out[0].push_back(polyline(pts, true, attrs));
                }
                a.out[1].push_back(Value::point(c.centre));
                a.out[2].push_back(Value::text(c.name));
                a.out[3].push_back(Value::integer(c.level));
                a.out[4].push_back(Value::number(c.area));
            }
            for (const sp::Cell& c : G.cells)
                for (int o : G.beside(c.index))
                    if (o > c.index) a.out[5].push_back(polyline({c.centre, G.cells[size_t(o)].centre}, false));
            for (const sp::Opening& x : G.openings) {
                if (x.kind == sp::OpeningKind::Window || x.b < 0) continue;
                std::vector<ON_3dPoint> pts{G.cells[size_t(x.a)].centre, x.at};
                if (x.kind == sp::OpeningKind::Stair) pts.push_back(x.to);
                pts.push_back(G.cells[size_t(x.b)].centre);
                a.out[6].push_back(polyline(pts, false));
            }
            for (const sp::Face& f : G.faces)
                if (!f.level) a.out[7].push_back(polyline({ON_3dPoint(f.p0.x, f.p0.y, f.z0), ON_3dPoint(f.p1.x, f.p1.y, f.z0)}, false));
            for (const sp::Opening& x : G.openings) a.out[8].push_back(Value::point(x.at));
            a.out[9].push_back(Value::text(json::write(sp::toJson(G))));
            for (const std::string& l : sp::summaryLines(G)) a.out[10].push_back(Value::text(l));
            if (G.openPlan) a.warnings.push_back(tr("No doors given: cells side by side are taken as open to each other (Open Plan no to keep them shut)."));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("space.query", "Space Query", kCat);
        Port q = in("Query", Type::Text, text("route"));
        q.choices = [] {
            return std::vector<std::pair<std::string, std::string>>{{"route", "route"},           {"adjacent", "adjacent"},       {"connected", "connected"},
                                                                    {"no_window", "no_window"},   {"circulation", "circulation"}, {"summary", "summary"}};
        };
        k.inputs = {in("Graph", Type::Text), q, maybe(in("Room", Type::Text)), maybe(in("From", Type::Text)), in("Level", Type::Integer, integer(0))};
        Port rooms = out("Rooms", Type::Text), path = out("Path", Type::Geometry);
        rooms.list = path.list = true;
        k.outputs = {rooms, path, out("Length", Type::Number), out("Answer", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            std::string why;
            const auto v = json::parse(words(a.in[0]), &why);
            sp::Graph G;
            if (!v || !sp::fromJson(*v, G, why)) {
                error = tr("Graph is not a space graph (give Space Graph's Graph output).");
                return false;
            }
            sp::Ask ask;
            ask.query = words(a.in[1]);
            ask.room = words(a.in[2]);
            ask.from = words(a.in[3]);
            ask.level = int(integerOf(a.in[4]));
            const std::string q = ask.query;
            auto name = [&](int c) { return Value::text(G.cells[size_t(c)].name); };
            if (q == "route") {
                if (ask.room.empty()) {
                    error = tr("Route needs Room: the room to walk to.");
                    return false;
                }
                const int to = G.find(ask.room, &why);
                int from = -1;
                if (!ask.from.empty() && ask.from != "entrance") from = G.find(ask.from, &why);
                if (to < 0 || (!ask.from.empty() && ask.from != "entrance" && from < 0)) {
                    error = why;
                    return false;
                }
                const sp::Route r = G.route(from, to);
                if (!r.ok) {
                    a.warnings.push_back(r.why);
                } else {
                    for (int c : r.cells) a.out[0].push_back(name(c));
                    a.out[1].push_back(polyline(r.path, false));
                    a.out[2].push_back(Value::number(r.length));
                }
            } else if (q == "adjacent" || q == "connected") {
                if (ask.room.empty()) {
                    error = tr("Adjacent and Connected need Room.");
                    return false;
                }
                const int c = G.find(ask.room, &why);
                if (c < 0) {
                    error = why;
                    return false;
                }
                for (int o : q == "adjacent" ? G.beside(c) : G.connected(c)) a.out[0].push_back(name(o));
                if (q == "adjacent")
                    for (int o : G.stacked(c)) a.out[0].push_back(name(o));
            } else if (q == "no_window") {
                for (int c : G.noWindow()) a.out[0].push_back(name(c));
            } else if (q == "circulation") {
                const sp::CirculationReading R = G.circulation(ask.level);
                for (int c : R.cells) a.out[0].push_back(name(c));
                for (const auto& l : R.lines) a.out[1].push_back(polyline(l, false));
                a.out[2].push_back(Value::number(R.length));
                if (!R.why.empty()) a.warnings.push_back(R.why);
            } else if (q != "summary") {
                error = tr("Query is one of route, adjacent, connected, no_window, circulation, summary.");
                return false;
            }
            std::string err;
            const json::Value ans = sp::answer(G, ask, err);
            a.out[3].push_back(Value::text(err.empty() ? json::write(ans) : err));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    addKindDescription("space.graph",
                       QT_TRANSLATE_NOOP("DNURBS", "A building as a graph of cells: rooms or masses (closed solids), or a Building Rules building's Floors, Flats, Cores, Glass and Canopies, give cells; walls and slabs between two cells (within Gap, 0: 0.5 m) are shared faces; Doors and Windows (or the building's own) are openings. Without doors cells side by side are open to each other (Open Plan). Graph goes to Space Query"));
    addKindDescription("space.query",
                       QT_TRANSLATE_NOOP("DNURBS", "Asks a Space Graph: route (the shortest walk from the entrance, or From, to Room), adjacent (sharing a wall or slab), connected (through a door, stair or open side), no_window (no window to the outside), circulation (Level's corridors and halls, and how long their walk is)"));
    return spaceKinds();
});

// The words the two nodes use (names, ports, errors) for the translation tools.
[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Space Graph"),
    QT_TRANSLATE_NOOP("DNURBS", "Space Query"),
    QT_TRANSLATE_NOOP("DNURBS", "Spaces"),
    QT_TRANSLATE_NOOP("DNURBS", "Doors"),
    QT_TRANSLATE_NOOP("DNURBS", "Windows"),
    QT_TRANSLATE_NOOP("DNURBS", "Entrance"),
    QT_TRANSLATE_NOOP("DNURBS", "Gap"),
    QT_TRANSLATE_NOOP("DNURBS", "Open Plan"),
    QT_TRANSLATE_NOOP("DNURBS", "Plans"),
    QT_TRANSLATE_NOOP("DNURBS", "Centres"),
    QT_TRANSLATE_NOOP("DNURBS", "Beside"),
    QT_TRANSLATE_NOOP("DNURBS", "Connected"),
    QT_TRANSLATE_NOOP("DNURBS", "Openings"),
    QT_TRANSLATE_NOOP("DNURBS", "Graph"),
    QT_TRANSLATE_NOOP("DNURBS", "Report"),
    QT_TRANSLATE_NOOP("DNURBS", "Query"),
    QT_TRANSLATE_NOOP("DNURBS", "Room"),
    QT_TRANSLATE_NOOP("DNURBS", "From"),
    QT_TRANSLATE_NOOP("DNURBS", "Rooms"),
    QT_TRANSLATE_NOOP("DNURBS", "Path"),
    QT_TRANSLATE_NOOP("DNURBS", "Answer"),
    QT_TRANSLATE_NOOP("DNURBS", "Gap and Wall are 0 (the default) or more."),
    QT_TRANSLATE_NOOP("DNURBS", "Spaces has no cells: give closed solids (rooms or masses), or a Building Rules building's Floors, Flats and Cores."),
    QT_TRANSLATE_NOOP("DNURBS", "No doors given: cells side by side are taken as open to each other (Open Plan no to keep them shut)."),
    QT_TRANSLATE_NOOP("DNURBS", "Graph is not a space graph (give Space Graph's Graph output)."),
    QT_TRANSLATE_NOOP("DNURBS", "Route needs Room: the room to walk to."),
    QT_TRANSLATE_NOOP("DNURBS", "Adjacent and Connected need Room."),
    QT_TRANSLATE_NOOP("DNURBS", "Query is one of route, adjacent, connected, no_window, circulation, summary."),
};

}  // namespace

}  // namespace dn::nodes::kindlib
