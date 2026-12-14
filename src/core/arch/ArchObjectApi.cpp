// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A: making, changing and reading architecture objects (core/arch/ArchObject.h).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Tr.h"
#include "core/arch/ArchObjectModel.h"
#include "core/arch/ArchObjects53.h"

namespace dn::arch {

using namespace detail;

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
    return false;
}

std::string number(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

// What each kind takes: (key, what it is). "name" (the object's name) goes with every kind.
const std::vector<std::pair<std::string, std::string>>& keysOf(Kind k)
{
    static const std::vector<std::pair<std::string, std::string>> level{
        {"elevation", "number: the floor's height"},
        {"storey_height", "number: up to the next level (changing it moves the levels above)"}};
    static const std::vector<std::pair<std::string, std::string>> grid{};
    static const std::vector<std::pair<std::string, std::string>> wall{
        {"level", "the level it stands on (name or id)"},
        {"thickness", "number"},
        {"height", "number (a fixed height), or \"storey\": up to the next level"},
        {"height_mode", "\"storey\" or \"fixed\""},
        {"location", "\"center\", \"inside\" (the wall on the left of its line, inside a counterclockwise room) or \"outside\""},
        {"base_offset", "number: above its level"},
        {"top_offset", "number: with height storey, its top above the next level (below 0: under it, as beneath a slab)"},
        {"grid_start", "[grid, grid]: its start where two grid lines cross"},
        {"grid_end", "[grid, grid]: its end where two grid lines cross"}};
    static const std::vector<std::pair<std::string, std::string>> door{
        {"host", "the wall it is in (id)"},
        {"along", "number: its middle's distance from the wall's start"},
        {"width", "number"},
        {"height", "number"},
        {"swing", "\"left\" or \"right\""},
        {"type", "its component type (arch-door, or a door type of the document: ComponentType List Kind=door)"},
        {"axis", "card 50B: a grid line it is measured from (lasting id; PlaceComponent From=Axis)"},
        {"s", "card 50B: with axis, its middle's distance from where the axis crosses the wall"}};
    static const std::vector<std::pair<std::string, std::string>> window{
        {"host", "the wall it is in (id)"},
        {"along", "number: its middle's distance from the wall's start"},
        {"width", "number"},
        {"height", "number"},
        {"sill", "number: its bottom above the wall's foot"},
        {"panes", "number: panes side by side, upright bars between them (1 to 40; 1: one pane)"},
        {"type", "its component type (arch-window, or a window type of the document: ComponentType List Kind=window)"},
        {"axis", "card 50B: a grid line it is measured from (lasting id; PlaceComponent From=Axis)"},
        {"s", "card 50B: with axis, its middle's distance from where the axis crosses the wall"}};
    static const std::vector<std::pair<std::string, std::string>> room{
        {"level", "the level it is on"}, {"use", "text: living, kitchen, bedroom ..."}, {"mode", "\"walls\" or \"outline\""}};
    static const std::vector<std::pair<std::string, std::string>> slab{
        {"level", "the level whose floor it is (its top at the level)"},
        {"thickness", "number"},
        {"top_offset", "number: its top above the level"},
        {"room", "a room it follows (id)"},
        {"mode", "\"room\", \"outline\" or \"mass\" (card 51A: cut out of masses, FloorsFromMass)"},
        {"grow", "number: past the room's outline"},
        {"loops", "the number of points of the outline and of each hole"},
        {"masses", "card 51A, mode mass: [mass ids] it is cut out of"},
        {"cut", "card 51A, mode mass: the cut's height above the floor (default 1.2 m)"},
        {"headroom", "card 51A, mode mass: clear height below which a part is low, counted apart (default 2.2 m)"},
        {"dividers", "card 51A, mode mass: [curve ids] splitting the floor into rooms"},
        {"seed", "card 51A, mode mass: [x, y] a point of its piece (which piece it keeps when cut again)"}};
    static const std::vector<std::pair<std::string, std::string>> stair{
        {"from_level", "the level it starts on"},
        {"to_level", "the level it goes up to"},
        {"width", "number"},
        {"max_riser", "number: risers are at most this high (their number follows the levels' heights)"},
        {"step_rule", "number: 2 risers + 1 going (the going follows)"},
        {"going", "number: a fixed going (0: from step_rule)"},
        {"risers", "number of risers (0: from max_riser)"},
        {"shape", "\"straight\" or \"u\""},
        {"max_flight", "number: a straight stair with more risers gets a landing halfway"},
        {"landing", "number: the landing's length"},
        {"gap", "number: between a U stair's flights"},
        {"rails", "true or false"},
        {"rail_height", "number"},
        {"rise", "number: the rise without a level above"}};
    static const std::vector<std::pair<std::string, std::string>> roof{
        {"type", "\"gable\", \"hip\", \"flat\" (with a parapet), \"mono\" or \"sawtooth\""},
        {"pitch", "degrees"},
        {"overhang", "number"},
        {"thickness", "number (flat, sawtooth)"},
        {"parapet_height", "number (flat; 0: none)"},
        {"parapet_thickness", "number (flat)"},
        {"teeth", "number (sawtooth)"},
        {"ridge", "\"long\" or \"short\": which side the ridge runs along"},
        {"walls", "[wall ids]: it sits on them and follows them"},
        {"level", "the level it stands on (on an outline)"},
        {"base_height", "number: above that level (on an outline)"},
        {"base_offset", "number: above the walls' top"}};
    static const std::vector<std::pair<std::string, std::string>> none{};
    switch (k) {
    case Kind::Level: return level;
    case Kind::Grid: return grid;
    case Kind::Wall: return wall;
    case Kind::Door: return door;
    case Kind::Window: return window;
    case Kind::Room: return room;
    case Kind::Slab: return slab;
    case Kind::Stair: return stair;
    case Kind::Roof: return roof;
    case Kind::None: break;
    default: return keys53(k);  // batch 53
    }
    return none;
}

bool knownKey(Kind k, const std::string& key)
{
    if (key == "name") return true;
    for (const auto& [n, w] : keysOf(k))
        if (n == key) return true;
    return false;
}

// Defaults for a kind (millimetre sizes in the model's units).
json::Value defaults(const Document& doc, Kind k, const component::Type* type = nullptr)
{
    json::Value p = json::Value::object();
    auto N = [&](const char* key, double v) { p.set(key, json::Value::number(v)); };
    auto S = [&](const char* key, const char* v) { p.set(key, json::Value::string(v)); };
    switch (k) {
    case Kind::Level: N("storey_height", mm(doc, 3000)); break;
    case Kind::Grid: break;
    case Kind::Wall:
        N("thickness", mm(doc, 200));
        S("height_mode", "storey");
        N("height", mm(doc, 3000));
        S("location", "center");
        N("base_offset", 0);
        break;
    case Kind::Door:  // card 50A: from its component type (arch-door: 900 x 2100, left)
        N("width", typeDefault(doc, type, "width", 900));
        N("height", typeDefault(doc, type, "height", 2100));
        S("swing", type && type->param("swing") ? type->param("swing")->choiceText().c_str() : "left");
        if (type) S("type", type->id.c_str());
        break;
    case Kind::Window:  // card 50A: from its component type (arch-window: 1200 x 1500, sill 900)
        N("width", typeDefault(doc, type, "width", 1200));
        N("height", typeDefault(doc, type, "height", 1500));
        N("sill", typeDefault(doc, type, "sill", 900));
        if (type) S("type", type->id.c_str());
        break;
    case Kind::Room: S("use", ""); break;
    case Kind::Slab:
        N("thickness", mm(doc, 200));
        N("top_offset", 0);
        N("grow", 0);
        break;
    case Kind::Stair:
        N("width", mm(doc, 1100));
        N("max_riser", mm(doc, 175));
        N("step_rule", mm(doc, 630));
        N("going", 0);
        N("risers", 0);
        S("shape", "straight");
        N("max_flight", 16);
        N("gap", mm(doc, 100));
        p.set("rails", json::Value::boolean(true));
        N("rail_height", mm(doc, 900));
        break;
    case Kind::Roof:
        S("type", "gable");
        N("pitch", 30);
        N("overhang", mm(doc, 500));
        N("thickness", mm(doc, 250));
        N("parapet_height", mm(doc, 900));
        N("parapet_thickness", mm(doc, 200));
        N("teeth", 3);
        S("ridge", "long");
        N("base_height", 0);
        N("base_offset", 0);
        break;
    case Kind::None: break;
    default: defaults53(doc, k, p); break;  // batch 53
    }
    return p;
}

// An object reference given as an id (number) or a lasting id (text): its lasting id; empty when there is none.
std::string objectKey(const Document& doc, const json::Value& v)
{
    if (v.isNumber()) {
        const Object* o = doc.find(ObjectId(v.n));
        return o ? key(o->uuid) : std::string();
    }
    if (v.isString()) {
        if (byKey(doc, v.s)) return v.s;
        char* end = nullptr;
        const unsigned long long n = std::strtoull(v.s.c_str(), &end, 10);
        if (end && *end == 0 && n > 0)
            if (const Object* o = doc.find(ObjectId(n))) return key(o->uuid);
    }
    return {};
}

std::string nextLevelName(const Model& m)
{
    for (int n = int(m.levels.size()) + 1;; ++n) {
        const std::string s = "Level " + std::to_string(n);
        if (!findLevel(m, s)) return s;
    }
}

std::string nextGridName(const Document& doc, bool letters)
{
    std::set<std::string> have;
    for (const Object& o : doc.objects())
        if (kindOf(o) == Kind::Grid) have.insert(o.name);
    for (int i = 0; i < 1000; ++i) {
        std::string s;
        if (letters) {
            int k = i;
            do {
                s.insert(s.begin(), char('A' + k % 26));
                k = k / 26 - 1;
            } while (k >= 0);
        } else {
            s = std::to_string(i + 1);
        }
        if (!have.count(s)) return s;
    }
    return "G";
}

std::string nextName(const Document& doc, Kind k, const char* prefix)
{
    std::set<std::string> have;
    for (const Object& o : doc.objects())
        if (kindOf(o) == k) have.insert(o.name);
    for (int n = 1;; ++n) {
        const std::string s = std::string(prefix) + " " + std::to_string(n);
        if (!have.count(s)) return s;
    }
}

// A level for something at height z: the one given (name or id), else the one at that height; a document without
// levels gets "Level 1" at 0 first. Empty with `why` when the one given is not there.
std::string levelFor(Document& doc, const json::Value* given, double z, std::string* why)
{
    Model m = readModel(doc, false);
    resolveLevels(m);
    if (given && given->isString() && !given->s.empty()) {
        if (const LevelR* L = findLevel(m, given->s)) return L->key;
        fail(why, tr("There is no level %1 (ArchLevel adds one).", given->s));
        return {};
    }
    if (m.levels.empty()) {
        const auto ids = addLevels(doc, 1, 0, mm(doc, 3000));
        if (ids.empty()) return {};
        const Object* o = doc.find(ids[0]);
        return o ? key(o->uuid) : std::string();
    }
    const LevelR* L = levelAtHeight(m, z);
    return L ? L->key : std::string();
}

// The parameters checked, filled in and their references turned into lasting ids.
std::optional<Data> prepare(Document& doc, Kind kind, const json::Value& given, const std::vector<ON_3dPoint>& ptsIn, std::string* why,
                            std::string& name)
{
    if (kind == Kind::None) return fail(why, tr("Not an architecture object kind.")), std::nullopt;
    if (!given.isObject() && !given.isNull()) return fail(why, tr("The parameters must be a JSON object.")), std::nullopt;
    for (const auto& [k, v] : given.fields)
        if (!knownKey(kind, k)) {
            std::string list;
            for (const auto& [n, w] : keysOf(kind)) list += (list.empty() ? "" : ", ") + n;
            return fail(why, tr("A %1 has no parameter %2 (it has: %3).", kindName(kind), k, list + (list.empty() ? "" : ", ") + "name")),
                   std::nullopt;
        }
    Data d;
    d.kind = kind;
    // Card 50A: a door or window records its component type (given, or the kind's default); its sizes default to the type's.
    component::TypePtr type;
    if (kind == Kind::Door || kind == Kind::Window) {
        const json::Value* t = given.get("type");
        if (t && !t->isString()) return fail(why, tr("A type is a component type's id (ComponentType List).")), std::nullopt;
        std::string err;
        type = openingType(doc, kind == Kind::Door, t ? t->s : std::string(), &err);
        if (!type) return fail(why, err), std::nullopt;
    }
    d.params = defaults(doc, kind, type.get());
    d.pts = ptsIn;
    for (const auto& [k, v] : given.fields)
        if (k != "name") d.params.set(k, v);
    if (const json::Value* n = given.get("name"); n && n->isString()) name = n->s;
    const double z0 = d.pts.empty() ? 0 : d.pts[0].z;
    auto needPts = [&](size_t n, const char* what) {
        if (d.pts.size() >= n) return true;
        fail(why, tr("A %1 needs %2.", kindName(kind), what));
        return false;
    };
    switch (kind) {
    case Kind::Level: {
        Model m = readModel(doc, false);
        resolveLevels(m);
        double elev = 0;
        if (const json::Value* e = given.get("elevation"); e && e->isNumber()) elev = e->n;
        else if (!d.pts.empty()) elev = d.pts[0].z;
        else if (!m.levels.empty()) elev = m.levels.back().elev + m.levels.back().storey;
        d.params.set("elevation", json::Value::number(elev));
        if (name.empty()) name = nextLevelName(m);
        if (findLevel(m, name)) return fail(why, tr("There is a level named %1 already.", name)), std::nullopt;
        if (d.pts.size() < 2) {
            // As wide as the other levels (or 20 x 15 m).
            ON_3dPoint a(0, 0, elev), b(mm(doc, 20000), mm(doc, 15000), elev);
            if (!m.levels.empty()) {
                const auto& p = m.items[m.levels.back().item].d.pts;
                if (p.size() >= 2) a = ON_3dPoint(p[0].x, p[0].y, elev), b = ON_3dPoint(p[1].x, p[1].y, elev);
            }
            d.pts = {a, b};
        }
        for (auto& p : d.pts) p.z = elev;
        break;
    }
    case Kind::Grid:
        if (!needPts(2, "two points")) return std::nullopt;
        if (name.empty()) {
            const ON_3dVector v = d.pts[1] - d.pts[0];
            name = nextGridName(doc, std::abs(v.x) >= std::abs(v.y));  // along x: lettered, along y: numbered
        }
        break;
    case Kind::Wall: {
        if (!needPts(2, "a start and an end")) return std::nullopt;
        if (d.pts[0].DistanceTo(d.pts[1]) <= doc.absoluteTolerance()) return fail(why, tr("The wall has no length.")), std::nullopt;
        const std::string L = levelFor(doc, given.get("level"), z0, why);
        if (L.empty() && given.get("level")) return std::nullopt;
        d.params.set("level", json::Value::string(L));
        if (const json::Value* h = given.get("height")) {
            if (h->isString()) {
                d.params.set("height_mode", json::Value::string(lower(h->s) == "storey" ? "storey" : "fixed"));
                d.params.set("height", json::Value::number(mm(doc, 3000)));
                if (lower(h->s) != "storey") {
                    char* end = nullptr;
                    const double v = std::strtod(h->s.c_str(), &end);
                    if (end && *end == 0 && v > 0) d.params.set("height", json::Value::number(v));
                    else return fail(why, tr("A wall's height is a number or Storey.")), std::nullopt;
                }
            } else if (h->isNumber() && !given.get("height_mode")) {
                d.params.set("height_mode", json::Value::string("fixed"));
            }
        }
        for (const char* g : {"grid_start", "grid_end"})
            if (const json::Value* refs = given.get(g); refs && refs->isArray()) {
                json::Value keys = json::Value::array();
                for (const auto& r : refs->items) {
                    std::string k = objectKey(doc, r);
                    if (k.empty() && r.isString())
                        for (const Object& o : doc.objects())
                            if (kindOf(o) == Kind::Grid && lower(o.name) == lower(r.s)) k = key(o.uuid);
                    if (k.empty()) return fail(why, tr("There is no grid line %1.", r.isString() ? r.s : number(r.n))), std::nullopt;
                    keys.push(json::Value::string(k));
                }
                d.params.set(g, std::move(keys));
            }
        break;
    }
    case Kind::Door:
    case Kind::Window: {
        if (const json::Value* n = given.get("panes"); n && (!n->isNumber() || !(n->n >= 1) || n->n > 40))
            return fail(why, tr("A window has 1 to 40 panes.")), std::nullopt;
        const json::Value* h = given.get("host");
        const std::string k = h ? objectKey(doc, *h) : std::string();
        const Object* w = byKey(doc, k);
        if (!w || kindOf(*w) != Kind::Wall) return fail(why, tr("A %1 goes in a wall: give its host (a wall's id).", kindName(kind))), std::nullopt;
        d.params.set("host", json::Value::string(k));
        if (kind == Kind::Door) d.params.set("sill", json::Value::number(0));
        if (d.pts.empty()) d.pts.push_back(ON_3dPoint::Origin);
        break;
    }
    case Kind::Room: {
        if (!needPts(1, "a point inside its walls, or an outline")) return std::nullopt;
        const std::string L = levelFor(doc, given.get("level"), z0, why);
        if (L.empty() && given.get("level")) return std::nullopt;
        d.params.set("level", json::Value::string(L));
        if (!given.get("mode")) d.params.set("mode", json::Value::string(d.pts.size() >= 3 ? "outline" : "walls"));
        if (name.empty()) name = nextName(doc, Kind::Room, "Room");
        break;
    }
    case Kind::Slab: {
        std::string room;
        if (const json::Value* r = given.get("room")) {
            room = objectKey(doc, *r);
            const Object* o = byKey(doc, room);
            if (!o || kindOf(*o) != Kind::Room) return fail(why, tr("There is no room %1.", r->isString() ? r->s : number(r->n))), std::nullopt;
            d.params.set("room", json::Value::string(room));
            d.params.set("mode", json::Value::string("room"));
            const auto rd = dataOf(*o);
            if (!given.get("level") && rd) d.params.set("level", json::Value::string(str(*rd, "level")));
            if (d.pts.empty() && rd) d.pts.assign(rd->pts.begin() + (str(*rd, "mode", "walls") == "walls" && !rd->pts.empty() ? 1 : 0), rd->pts.end());
        } else {
            if (!needPts(3, "a closed outline or a room")) return std::nullopt;
            d.params.set("mode", json::Value::string("outline"));
        }
        if (const json::Value* lv = given.get("level")) {
            const std::string L = levelFor(doc, lv, z0, why);
            if (L.empty()) return std::nullopt;
            d.params.set("level", json::Value::string(L));
        } else if (str(d, "level").empty()) {
            d.params.set("level", json::Value::string(levelFor(doc, nullptr, z0, why)));
        }
        if (!given.get("loops")) {
            json::Value c = json::Value::array();
            c.push(json::Value::number(double(d.pts.size())));
            d.params.set("loops", std::move(c));
        }
        break;
    }
    case Kind::Stair: {
        if (!needPts(2, "a start and a direction")) return std::nullopt;
        const std::string from = levelFor(doc, given.get("from_level"), z0, why);
        if (from.empty() && given.get("from_level")) return std::nullopt;
        d.params.set("from_level", json::Value::string(from));
        Model m = readModel(doc, false);
        resolveLevels(m);
        std::string to;
        if (const json::Value* t = given.get("to_level"); t && t->isString() && !t->s.empty()) {
            const LevelR* L = findLevel(m, t->s);
            if (!L) return fail(why, tr("There is no level %1 (ArchLevel adds one).", t->s)), std::nullopt;
            to = L->key;
        } else if (const LevelR* up = levelAbove(m, from)) {
            to = up->key;
        }
        d.params.set("to_level", json::Value::string(to));
        if (to.empty() && !given.get("rise"))
            if (const LevelR* L = levelByKey(m, from)) d.params.set("rise", json::Value::number(L->storey));
        if (const LevelR *a = levelByKey(m, from), *b = levelByKey(m, to); a && b && b->elev <= a->elev)
            return fail(why, tr("The stair's top level must be above its bottom level.")), std::nullopt;
        break;
    }
    case Kind::Roof: {
        if (const json::Value* ws = given.get("walls"); ws && ws->isArray() && !ws->items.empty()) {
            json::Value keys = json::Value::array();
            for (const auto& r : ws->items) {
                const std::string k = objectKey(doc, r);
                const Object* o = byKey(doc, k);
                if (!o || kindOf(*o) != Kind::Wall) return fail(why, tr("A roof sits on walls: %1 is not one.", r.isString() ? r.s : number(r.n))), std::nullopt;
                keys.push(json::Value::string(k));
            }
            d.params.set("walls", std::move(keys));
        } else {
            if (!needPts(3, "walls or a closed outline")) return std::nullopt;
            if (given.get("level")) {
                const std::string L = levelFor(doc, given.get("level"), z0, why);
                if (L.empty()) return std::nullopt;
                d.params.set("level", json::Value::string(L));
            }
        }
        const std::string t = lower(str(d, "type", "gable"));
        if (t != "gable" && t != "hip" && t != "flat" && t != "mono" && t != "sawtooth")
            return fail(why, tr("A roof's type is gable, hip, flat, mono or sawtooth.")), std::nullopt;
        d.params.set("type", json::Value::string(t));
        break;
    }
    case Kind::None: break;
    default:  // batch 53
        if (!prepare53(doc, kind, given, d, name, why)) return std::nullopt;
        break;
    }
    return d;
}

// Adds the object (a point standing in until update makes it).
ObjectId place(Document& doc, const Data& d, const std::string& name)
{
    ON_Point stand(d.pts.empty() ? ON_3dPoint::Origin : d.pts[0]);
    Data nd = d;
    nd.sig.clear();
    nd.moved = false;
    setData(stand, nd);
    const ObjectId id = doc.add(stand, -1);
    if (id && !name.empty()) doc.setObjectName(id, name);
    return id;
}

// After update: the ones still standing in for themselves could not be made; taken out again.
std::vector<ObjectId> settle(Document& doc, const std::vector<ObjectId>& ids, Report& rep, std::string* why)
{
    std::vector<ObjectId> ok;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (ON_Point::Cast(o->geometry.get())) {
            doc.remove(id);
            std::string w;
            for (const auto& n : rep.notes)
                if (n.find(std::to_string(id)) != std::string::npos || w.empty()) w = n;
            if (why && why->empty()) *why = w.empty() ? tr("It could not be made.") : w;
            continue;
        }
        ok.push_back(id);
    }
    rep.made = ok;
    std::vector<ObjectId> rebuilt;
    for (ObjectId id : rep.rebuilt)
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) rebuilt.push_back(id);
    rep.rebuilt = std::move(rebuilt);
    return ok;
}

// The object's data rewritten (its geometry kept until update makes it again).
bool writeData(Document& doc, ObjectId id, const Data& d)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return false;
    std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
    if (!g) return false;
    setData(*g, d);
    return doc.replace(id, *g);
}

Info fromJson(const json::Value& v)
{
    switch (v.kind) {
    case json::Value::Kind::Null: return Info();
    case json::Value::Kind::Bool: return Info::of(v.b);
    case json::Value::Kind::Number: return Info::of(v.n);
    case json::Value::Kind::String: return Info::of(v.s);
    case json::Value::Kind::Array: {
        std::vector<Info> items;
        for (const auto& i : v.items) items.push_back(fromJson(i));
        return Info::listOf(std::move(items));
    }
    case json::Value::Kind::Object: {
        Info m = Info::mapOf();
        for (const auto& [k, i] : v.fields) m.set(k, fromJson(i));
        return m;
    }
    }
    return Info();
}

Info pt2(const ON_2dPoint& p, double z) { return Info::of(ON_3dPoint(p.x, p.y, z)); }

std::string compass(const ON_2dVector& v)
{
    static const char* names[] = {"east", "north-east", "north", "north-west", "west", "south-west", "south", "south-east"};
    double a = std::atan2(v.y, v.x) * 180 / ON_PI;
    if (a < 0) a += 360;
    return names[int(std::floor((a + 22.5) / 45)) % 8];
}

}  // namespace

// Batch 53 (core/arch/ArchObjects53.h): these two for the new kinds' checks.
std::string detail::levelKeyFor(Document& doc, const json::Value* given, double z, std::string* why) { return levelFor(doc, given, z, why); }
std::string detail::objectKeyOf(const Document& doc, const json::Value& v) { return objectKey(doc, v); }

std::vector<std::pair<std::string, std::string>> paramKeys(Kind kind) { return keysOf(kind); }

ObjectId create(Document& doc, Kind kind, const json::Value& params, const std::vector<ON_3dPoint>& pts, std::string* why, Report* report)
{
    std::string name;
    if (why) why->clear();
    const auto d = prepare(doc, kind, params, pts, why, name);
    if (!d) return 0;
    const ObjectId id = place(doc, *d, name);
    if (!id) return fail(why, tr("It could not be added.")), 0;
    Report rep = update(doc);
    const auto ok = settle(doc, {id}, rep, why);
    if (report) *report = rep;
    return ok.empty() ? 0 : ok[0];
}

std::vector<ObjectId> createMany(Document& doc, const std::vector<NewObject>& list, std::vector<std::string>* whys, Report* report)
{
    std::vector<ObjectId> ids(list.size(), 0), placed;
    if (whys) whys->assign(list.size(), std::string());
    // "#<index>": an earlier one's id.
    auto refs = [&](json::Value v, auto&& self) -> json::Value {
        if (v.isString() && v.s.size() > 1 && v.s[0] == '#') {
            const size_t k = size_t(std::atoll(v.s.c_str() + 1));
            const Object* o = k < ids.size() && ids[k] ? doc.find(ids[k]) : nullptr;
            return json::Value::string(o ? key(o->uuid) : std::string());  // its lasting id, as levels and hosts are kept
        }
        if (v.isArray())
            for (auto& x : v.items) x = self(x, self);
        return v;
    };
    for (size_t i = 0; i < list.size(); ++i) {
        json::Value p = list[i].params.isObject() ? list[i].params : json::Value::object();
        for (auto& [k, v] : p.fields) v = refs(v, refs);
        std::string name, w;
        const auto d = prepare(doc, list[i].kind, p, list[i].pts, &w, name);
        if (!d) {
            if (whys) (*whys)[i] = w;
            continue;
        }
        const ObjectId id = place(doc, *d, name);
        if (!id) continue;
        if (list[i].layer >= 0) doc.setObjectLayer(id, list[i].layer);
        ids[i] = id;
        placed.push_back(id);
    }
    Report rep = update(doc);
    std::string w;
    const auto ok = settle(doc, placed, rep, &w);
    for (auto& id : ids)
        if (id && std::find(ok.begin(), ok.end(), id) == ok.end()) id = 0;
    if (report) *report = rep;
    return ids;
}

std::vector<ObjectId> addLevels(Document& doc, int count, double elevation, double storey, const std::string& name, std::string* why)
{
    std::vector<ObjectId> out;
    for (int i = 0; i < std::max(1, count); ++i) {
        json::Value p = json::Value::object();
        p.set("elevation", json::Value::number(elevation + i * storey));
        p.set("storey_height", json::Value::number(storey));
        if (!name.empty() && count <= 1) p.set("name", json::Value::string(name));
        const ObjectId id = create(doc, Kind::Level, p, {}, why);
        if (!id) break;
        out.push_back(id);
    }
    return out;
}

std::vector<ObjectId> addWalls(Document& doc, const std::vector<ON_3dPoint>& chain, bool closed, const json::Value& params, std::string* why)
{
    std::vector<ObjectId> placed;
    if (why) why->clear();
    const size_t n = chain.size();
    if (n < 2) return fail(why, tr("A wall needs a start and an end.")), placed;
    const size_t segs = closed && n >= 3 ? n : n - 1;
    for (size_t i = 0; i < segs; ++i) {
        const ON_3dPoint a = chain[i], b = chain[(i + 1) % n];
        if (a.DistanceTo(b) <= doc.absoluteTolerance()) continue;
        std::string name;
        const auto d = prepare(doc, Kind::Wall, params, {a, b}, why, name);
        if (!d) break;
        if (const ObjectId id = place(doc, *d, name)) placed.push_back(id);
    }
    if (placed.empty()) return placed;
    Report rep = update(doc);
    return settle(doc, placed, rep, why);
}

std::vector<ObjectId> addWallsRound(Document& doc, ObjectId room, const json::Value& params, std::string* why)
{
    const Object* o = doc.find(room);
    if (!o || kindOf(*o) != Kind::Room) return fail(why, tr("That is not a room.")), std::vector<ObjectId>{};
    for (const auto& [id, outline] : roomOutlines(doc))
        if (id == room) {
            json::Value p = params.isObject() ? params : json::Value::object();
            if (!p.get("location")) p.set("location", json::Value::string("outside"));
            if (!p.get("level"))
                if (auto d = dataOf(*o)) p.set("level", json::Value::string(str(*d, "level")));
            return addWalls(doc, outline, true, p, why);
        }
    return fail(why, tr("The room has no outline.")), std::vector<ObjectId>{};
}

ObjectId addOpening(Document& doc, Kind kind, ObjectId wall, const json::Value& params, const std::optional<ON_3dPoint>& at, std::string* why)
{
    const Object* w = doc.find(wall);
    if (!w || kindOf(*w) != Kind::Wall) return fail(why, tr("Doors and windows go in walls: that is not one.")), 0;
    Model m = readModel(doc, false);
    resolve(m);
    const auto it = m.byKey.find(key(w->uuid));
    if (it == m.byKey.end() || !m.wallOfItem.count(it->second)) return fail(why, tr("The wall has no length.")), 0;
    const WallR& W = m.walls[size_t(m.wallOfItem[it->second])];
    json::Value p = params.isObject() ? params : json::Value::object();
    p.set("host", json::Value::number(double(wall)));
    const component::TypePtr type = openingType(doc, kind == Kind::Door, p.str("type"));  // card 50A: its type's sizes
    const double width = p.num("width", typeDefault(doc, type.get(), "width", kind == Kind::Door ? 900 : 1200));
    double along = W.len / 2;
    if (const json::Value* a = p.get("along"); a && a->isNumber()) along = a->n;
    else if (at) along = std::clamp((ON_2dPoint(at->x, at->y) - W.a) * W.d, std::min(width / 2, W.len / 2), std::max(W.len - width / 2, W.len / 2));
    p.set("along", json::Value::number(along));
    const double sill = kind == Kind::Door ? 0 : p.num("sill", typeDefault(doc, type.get(), "sill", 900));
    const ON_2dPoint c = W.at(along);
    return create(doc, kind, p, {ON_3dPoint(c.x, c.y, W.z0 + sill)}, why);
}

ObjectId addRoomAt(Document& doc, const ON_3dPoint& inside, const json::Value& params, std::string* why)
{
    json::Value p = params.isObject() ? params : json::Value::object();
    p.set("mode", json::Value::string("walls"));
    return create(doc, Kind::Room, p, {inside}, why);
}

ObjectId addRoomOutline(Document& doc, const std::vector<ON_3dPoint>& outline, const json::Value& params, std::string* why)
{
    json::Value p = params.isObject() ? params : json::Value::object();
    p.set("mode", json::Value::string("outline"));
    return create(doc, Kind::Room, p, outline, why);
}

bool setParams(Document& doc, ObjectId id, const json::Value& patch, std::string* why, Report* report)
{
    const Object* o = doc.find(id);
    if (!o) return fail(why, tr("There is no object %1.", std::to_string(id)));
    auto data = dataOf(*o);
    if (!data) return fail(why, tr("Object %1 is no architecture object.", std::to_string(id)));
    if (!patch.isObject() || patch.fields.empty()) return fail(why, tr("Give the parameters to change."));
    Data d = *data;
    for (const auto& [k, v] : patch.fields)
        if (!knownKey(d.kind, k)) {
            std::string list;
            for (const auto& [n, w] : keysOf(d.kind)) list += (list.empty() ? "" : ", ") + n;
            return fail(why, tr("A %1 has no parameter %2 (it has: %3).", kindName(d.kind), k, list + (list.empty() ? "" : ", ") + "name"));
        }
    Model m = readModel(doc, false);
    resolveLevels(m);
    Report rep;
    const std::string who = o->name.empty() ? std::string(kindName(d.kind)) + " " + std::to_string(id) : o->name;
    std::vector<std::pair<ObjectId, Data>> others;  // other objects changed with it (levels above)
    std::string w53;
    for (const auto& [k, v] : patch.fields) {
        if (k == "name") {
            if (!v.isString()) return fail(why, tr("A name is text."));
            continue;
        }
        json::Value val = v;
        // References by name or id.
        if (k == "level" || k == "from_level" || k == "to_level") {
            if (!v.isString()) return fail(why, tr("Give the level by its name."));
            const LevelR* L = findLevel(m, v.s);
            if (!L) return fail(why, tr("There is no level %1 (ArchLevel adds one).", v.s));
            val = json::Value::string(L->key);
        } else if (int r53 = isKind53(d.kind) ? patch53(doc, d, k, v, val, w53) : 0; r53 != 0) {
            // Batch 53: its references (columns, grid lines, a host stair or slab) and checks.
            if (r53 < 0) return fail(why, w53);
        } else if (k == "host" || k == "room") {
            const std::string kk = objectKey(doc, v);
            const Object* t = byKey(doc, kk);
            if (!t || kindOf(*t) != (k == "host" ? Kind::Wall : Kind::Room)) return fail(why, tr("%1 must be a %2.", k, k == "host" ? "wall" : "room"));
            val = json::Value::string(kk);
            if (k == "room") d.params.set("mode", json::Value::string("room"));
        } else if (k == "walls") {
            if (!v.isArray()) return fail(why, tr("walls is a list of wall ids."));
            json::Value keys = json::Value::array();
            for (const auto& r : v.items) {
                const std::string kk = objectKey(doc, r);
                const Object* t = byKey(doc, kk);
                if (!t || kindOf(*t) != Kind::Wall) return fail(why, tr("A roof sits on walls: %1 is not one.", r.isString() ? r.s : number(r.n)));
                keys.push(json::Value::string(kk));
            }
            val = std::move(keys);
        } else if ((d.kind == Kind::Door || d.kind == Kind::Window) && k == "type") {
            // Card 50A: another component type of its kind.
            std::string err;
            if (!v.isString() || !openingType(doc, d.kind == Kind::Door, v.s, &err))
                return fail(why, v.isString() ? err : tr("A type is a component type's id (ComponentType List)."));
            if (str(d, "type", component::defaultArchType(d.kind == Kind::Door)) != v.s)
                rep.changes.push_back(who + " type: " + str(d, "type", component::defaultArchType(d.kind == Kind::Door)) + " -> " + v.s);
        } else if (d.kind == Kind::Window && k == "panes") {
            if (!v.isNumber() || !(v.n >= 1) || v.n > 40) return fail(why, tr("A window has 1 to 40 panes."));
        } else if (d.kind == Kind::Wall && k == "height") {
            if (v.isString() && lower(v.s) == "storey") {
                d.params.set("height_mode", json::Value::string("storey"));
                continue;
            }
            if (!v.isNumber() || v.n <= 0) return fail(why, tr("A wall's height is a number or Storey."));
            if (!patch.get("height_mode")) d.params.set("height_mode", json::Value::string("fixed"));
        } else if (const json::Value* now = d.params.get(k); now && now->isNumber() && !v.isNumber()) {
            return fail(why, tr("%1 is a number.", k));
        }
        // Sizes must be more than 0.
        if (val.isNumber() && val.n <= 0 &&
            (k == "thickness" || k == "width" || k == "storey_height" || k == "max_riser" || k == "step_rule" || k == "pitch"))
            return fail(why, tr("%1 must be more than 0.", k));
        const json::Value* was = d.params.get(k);
        if (was && was->isNumber() && val.isNumber() && std::abs(was->n - val.n) > 1e-9)
            rep.changes.push_back(who + " " + k + ": " + number(was->n) + " -> " + number(val.n));
        // A level: its storey height moves the levels above; its elevation keeps the storey of the level below.
        if (d.kind == Kind::Level && val.isNumber()) {
            const double elev = num(d, "elevation", 0);
            if (k == "storey_height") {
                const double delta = val.n - num(d, "storey_height", 0);
                for (const LevelR& L : m.levels) {
                    if (L.elev <= elev + m.tol || m.items[L.item].id == id) continue;
                    Data od = m.items[L.item].d;
                    od.params.set("elevation", json::Value::number(L.elev + delta));
                    for (auto& p : od.pts) p.z = L.elev + delta;
                    others.push_back({m.items[L.item].id, od});
                }
            } else if (k == "elevation") {
                for (const LevelR& L : m.levels) {
                    if (m.items[L.item].id == id || std::abs(L.elev + L.storey - elev) > m.tol * 10 || val.n - L.elev <= m.tol) continue;
                    Data od = m.items[L.item].d;
                    od.params.set("storey_height", json::Value::number(val.n - L.elev));
                    others.push_back({m.items[L.item].id, od});
                }
                for (auto& p : d.pts) p.z = val.n;
            }
        }
        if (d.kind == Kind::Roof && k == "type") {
            const std::string t = val.isString() ? lower(val.s) : std::string();
            if (t != "gable" && t != "hip" && t != "flat" && t != "mono" && t != "sawtooth")
                return fail(why, tr("A roof's type is gable, hip, flat, mono or sawtooth."));
            val = json::Value::string(t);
        }
        d.params.set(k, val);
    }
    if (const json::Value* n = patch.get("name"))
        if (n->s != o->name) {
            if (d.kind == Kind::Level && findLevel(m, n->s)) return fail(why, tr("There is a level named %1 already.", n->s));
            rep.changes.push_back(who + " name: " + o->name + " -> " + n->s);
            doc.setObjectName(id, n->s);
        }
    for (const auto& [oid, od] : others) writeData(doc, oid, od);
    if (!writeData(doc, id, d)) return fail(why, tr("It could not be changed."));
    Report after = update(doc);
    for (auto& c : after.changes)
        if (std::find(rep.changes.begin(), rep.changes.end(), c) == rep.changes.end()) rep.changes.push_back(c);
    rep.rebuilt = after.rebuilt;
    rep.removed = after.removed;
    rep.notes = after.notes;
    if (report) *report = rep;
    return true;
}

int release(Document& doc, const std::vector<ObjectId>& idsIn)
{
    std::vector<ObjectId> ids = idsIn;
    // A wall's doors and windows go plain with it (their wall can no longer hold them).
    std::set<std::string> walls;
    for (ObjectId id : idsIn)
        if (const Object* o = doc.find(id); o && kindOf(*o) == Kind::Wall) walls.insert(key(o->uuid));
    for (const Object& o : doc.objects())
        if (kindOf(o) == Kind::Door || kindOf(o) == Kind::Window)
            if (auto d = dataOf(o); d && walls.count(str(*d, "host")) && std::find(ids.begin(), ids.end(), o.id) == ids.end()) ids.push_back(o.id);
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !isArch(*o)) continue;
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        if (!g) continue;
        dropData(*g);
        if (doc.replace(id, *g)) ++n;
    }
    if (n) update(doc);
    return n;
}

bool adopt(Document& doc, ObjectId id, Kind kind, const json::Value& params, const std::vector<ON_3dPoint>& pts, std::string* why)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return fail(why, tr("There is no object %1.", std::to_string(id)));
    std::string name;
    const auto d = prepare(doc, kind, params, pts, why, name);
    if (!d) return false;
    const std::shared_ptr<const ON_Geometry> was = o->geometry;
    Data nd = *d;
    nd.sig.clear();
    if (!writeData(doc, id, nd)) return fail(why, tr("It could not be changed."));
    if (!name.empty()) doc.setObjectName(id, name);
    Report rep = update(doc);
    const Object* now = doc.find(id);
    if (!now || !dataOf(*now) || dataOf(*now)->sig.empty() || std::find(rep.rebuilt.begin(), rep.rebuilt.end(), id) == rep.rebuilt.end()) {
        if (now) doc.replace(id, *was);
        return fail(why, rep.notes.empty() ? tr("It could not be made.") : rep.notes.back());
    }
    return true;
}

std::vector<std::pair<ObjectId, std::vector<ON_3dPoint>>> roomOutlines(const Document& doc)
{
    Model m = readModel(doc, false);
    resolve(m);
    std::vector<std::pair<ObjectId, std::vector<ON_3dPoint>>> out;
    for (const RoomR& r : m.rooms) out.push_back({m.items[r.item].id, at(r.outline, r.z)});
    return out;
}

Info details(const Document& doc, const Object& o)
{
    if (!isArch(o)) return Info();
    Model m = readModel(doc, false);
    resolve(m);
    const auto it = m.byKey.find(key(o.uuid));
    if (it == m.byKey.end()) return Info();
    const size_t i = it->second;
    const Data& d = m.items[i].d;
    Info r = Info::mapOf();
    r.set("kind", Info::of(kindName(d.kind)));
    if (!o.name.empty()) r.set("name", Info::of(o.name));
    // Parameters, references shown as ids and names.
    Info params = Info::mapOf();
    for (const auto& [k, v] : d.params.fields) {
        if (k == "loops") continue;
        if (v.isString() && (k == "level" || k == "from_level" || k == "to_level" || k == "host" || k == "room" || k == "start_column" || k == "end_column")) {
            const Object* t = byKey(doc, v.s);
            if (!t) {
                params.set(k, Info());
                continue;
            }
            Info ref = Info::mapOf();
            ref.set("id", Info::of(double(t->id)));
            if (!t->name.empty()) ref.set("name", Info::of(t->name));
            params.set(k, ref);
        } else if (v.isArray() && (k == "walls" || k == "grid_start" || k == "grid_end" || k == "masses" || k == "dividers" || k == "grid_at")) {
            std::vector<Info> ids;
            for (const auto& x : v.items)
                if (const Object* t = x.isString() ? byKey(doc, x.s) : nullptr) ids.push_back(Info::of(double(t->id)));
            params.set(k, Info::listOf(std::move(ids)));
        } else {
            params.set(k, fromJson(v));
        }
    }
    r.set("params", params);
    r.set("facts", fromJson(d.facts));
    auto idOf = [&](size_t item) { return Info::of(double(m.items[item].id)); };
    auto roomName = [&](int item) { return item < 0 ? Info::of("outside") : Info::of(label(m, size_t(item))); };
    switch (d.kind) {
    case Kind::Level: {
        int n = 0;
        for (const Item& x : m.items)
            for (const char* k : {"level", "from_level"})
                if (str(x.d, k) == m.items[i].key) {
                    ++n;
                    break;
                }
        r.set("objects_on_it", Info::of(n));
        if (const LevelR* up = levelAbove(m, m.items[i].key)) r.set("next_level", Info::of(up->name));
        break;
    }
    case Kind::Wall:
        for (const WallR& w : m.walls)
            if (w.item == i) {
                r.set("start", pt2(w.a, w.z0));
                r.set("end", pt2(w.b, w.z0));
                r.set("base", Info::of(w.z0));
                r.set("top", Info::of(w.z1));
                Info joins = Info::mapOf();
                joins.set("start", Info::of(w.joinA));
                joins.set("end", Info::of(w.joinB));
                r.set("joins", joins);
                std::vector<Info> ops;
                for (const OpeningR& op : m.openings)
                    if (op.wall >= 0 && m.walls[size_t(op.wall)].item == i) {
                        Info e = Info::mapOf();
                        e.set("id", idOf(op.item));
                        e.set("kind", Info::of(op.door ? "door" : "window"));
                        e.set("along", Info::of(op.along));
                        e.set("width", Info::of(op.w));
                        e.set("height", Info::of(op.h));
                        e.set("sill", Info::of(op.sill));
                        if (!op.fits) e.set("not_cut", Info::of(op.why));
                        ops.push_back(e);
                    }
                r.set("openings", Info::listOf(std::move(ops)));
                const ON_2dPoint mid = w.at(w.len / 2);
                const double e = mm(doc, 100);
                Info rooms = Info::mapOf();
                rooms.set("left", roomName(roomAt(m, w.level, mid + (w.offL + e) * w.n)));
                rooms.set("right", roomName(roomAt(m, w.level, mid - (w.offR + e) * w.n)));
                r.set("rooms", rooms);
            }
        break;
    case Kind::Door:
    case Kind::Window:
        for (const OpeningR& op : m.openings)
            if (op.item == i && op.wall >= 0) {
                const WallR& w = m.walls[size_t(op.wall)];
                r.set("wall", idOf(w.item));
                const auto [left, right] = roomsBeside(m, op);
                r.set("connects", Info::listOf({roomName(left), roomName(right)}));
                // Which way it looks: to the outside when one side is outside, else to its wall's left.
                const ON_2dVector out = right < 0 && left >= 0 ? -w.n : w.n;
                r.set("facing", Info::of(compass(out)));
                if (!op.fits) r.set("not_cut", Info::of(op.why));
            }
        break;
    case Kind::Room:
        for (const RoomR& rr : m.rooms)
            if (rr.item == i) {
                std::vector<Info> outline;
                for (const auto& q : rr.outline) outline.push_back(pt2(q, rr.z));
                r.set("outline", Info::listOf(std::move(outline)));
                std::vector<Info> walls, doors, windows;
                for (const WallR& w : m.walls) {
                    if (w.level != rr.level) continue;
                    const ON_2dPoint mid = w.at(w.len / 2);
                    const double e = mm(doc, 100);
                    if (roomAt(m, w.level, mid + (w.offL + e) * w.n) == int(i) || roomAt(m, w.level, mid - (w.offR + e) * w.n) == int(i))
                        walls.push_back(idOf(w.item));
                }
                for (const OpeningR& op : m.openings) {
                    const auto [left, right] = roomsBeside(m, op);
                    if (left != int(i) && right != int(i)) continue;
                    Info e = Info::mapOf();
                    e.set("id", idOf(op.item));
                    e.set("to", roomName(left == int(i) ? right : left));
                    (op.door ? doors : windows).push_back(e);
                }
                r.set("walls", Info::listOf(std::move(walls)));
                r.set("doors", Info::listOf(std::move(doors)));
                r.set("windows", Info::listOf(std::move(windows)));
            }
        break;
    default:
        if (isKind53(d.kind)) details53(doc, m, i, r);  // batch 53
        break;
    }
    std::string keys;
    for (const auto& [k, w] : keysOf(d.kind)) keys += (keys.empty() ? "" : ", ") + k;
    r.set("change_with", Info::of("select it, then ArchSet Key=Value (keys: name" + std::string(keys.empty() ? "" : ", ") + keys +
                                  "); it is made again and what hangs on it follows"));
    return r;
}

}  // namespace dn::arch
