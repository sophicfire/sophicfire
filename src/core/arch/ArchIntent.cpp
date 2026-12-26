// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35B (docs/commands/arch_objects_semantics.md): the architecture intent ops (core/arch/ArchIntent.h). Answers are
// English, for the AI client.
#include "core/arch/ArchIntent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/ObjectInfo.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/arch/ArchLayout.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ArchObjectModel.h"
#include "core/arch/PlacementIntent.h"  // card 50D: op place

namespace dn::arch::intent {

const char* const kVolumeKey = "dnurbs.room_volume";

namespace {

using namespace detail;
using json::Value;

constexpr int kOutside = -1, kNoRoom = -2;

std::string lowerText(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A number for an answer: whole when it is, else up to 2 decimals (3 below 1).
std::string fmt(double v)
{
    if (!std::isfinite(v)) return "?";
    if (std::abs(v - std::round(v)) < 1e-6) return std::to_string(static_cast<long long>(std::llround(v)));
    char b[64];
    std::snprintf(b, sizeof b, std::abs(v) < 1 ? "%.3f" : "%.2f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}
std::string fmt3(double v)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.3f", v);
    return b;
}

std::optional<ON_3dPoint> pointOf(const Value* v)
{
    if (!v || !v->isArray() || v->items.size() < 2 || !v->items[0].isNumber() || !v->items[1].isNumber()) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items.size() > 2 && v->items[2].isNumber() ? v->items[2].n : 0);
}
std::optional<std::vector<ON_3dPoint>> pointsOf(const Value* v)
{
    if (!v || !v->isArray()) return std::nullopt;
    std::vector<ON_3dPoint> out;
    for (const Value& x : v->items) {
        auto p = pointOf(&x);
        if (!p) return std::nullopt;
        out.push_back(*p);
    }
    return out;
}

// The parameters an op passes on to 35A (only those of the kind).
Value paramsFrom(const Value& args, Kind kind, std::initializer_list<const char*> skip = {})
{
    Value p = Value::object();
    for (const auto& [k, v] : paramKeys(kind)) {
        bool skipped = false;
        for (const char* s : skip)
            if (k == s) skipped = true;
        if (skipped) continue;
        if (const Value* x = args.get(k)) p.set(k, *x);
    }
    if (const Value* n = args.get("name")) p.set("name", *n);
    return p;
}

std::string idText(ObjectId id) { return std::to_string(static_cast<unsigned long long>(id)); }

const Object* objectNamed(const Document& doc, const std::string& name, bool archFirst)
{
    const std::string want = lowerText(name);
    const Object* found = nullptr;
    for (int pass = 0; pass < 2 && !found; ++pass)
        for (const Object& o : doc.objects()) {
            if (archFirst && pass == 0 && !isArch(o)) continue;
            const std::string n = lowerText(o.name);
            bool same = n == want;
            // A room also by "Room <name>" or without it.
            if (!same && kindOf(o) == Kind::Room) same = "room " + n == want || n == "room " + want;
            if (same) {
                found = &o;
                break;
            }
        }
    return found;
}

double facts(const Document& doc, ObjectId id, const char* k, double fallback = 0)
{
    const Object* o = doc.find(id);
    const auto d = o ? dataOf(*o) : std::nullopt;
    return d ? d->facts.num(k, fallback) : fallback;
}

std::string nameOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return idText(id);
    if (!o->name.empty()) return o->name;
    std::string k = kindNameOf(*o);
    if (!k.empty()) k[0] = char(std::toupper(static_cast<unsigned char>(k[0])));
    return (k.empty() ? std::string("object") : k) + " " + idText(id);
}

// ---- a wall's two sides along it ---------------------------------------------------------------------------------
struct Span {
    size_t wall = 0;      // index into Model::walls
    double s0 = 0, s1 = 0;  // along the wall
    int left = kNoRoom, right = kNoRoom;  // room items, kOutside or kNoRoom
};

class Plan2 {
public:
    explicit Plan2(const Document& doc) : m_doc(doc), m(readModel(doc, false)) { detail::resolve(m); }
    const Document& m_doc;
    Model m;

    int sideAt(const std::string& level, const ON_2dPoint& p)
    {
        const int r = roomAt(m, level, p);
        if (r >= 0) return r;
        auto it = m_outer.find(level);
        if (it == m_outer.end()) it = m_outer.emplace(level, outerOutlines(wallPlans(m, level), m.tol)).first;
        for (const Loop& L : it->second)
            if (insideLoop(L, p)) return kNoRoom;
        return kOutside;
    }
    std::vector<Span> spans(size_t wi)
    {
        const WallR& W = m.walls[wi];
        std::vector<Span> out;
        if (W.len <= 0) return out;
        const double e = mm(m_doc, 100);
        const double h = std::max(W.len / 1000, mm(m_doc, 5));
        const int n = int(std::ceil(W.len / h));
        for (int k = 0; k <= n; ++k) {
            const double s = std::min(W.len, k * h);
            const ON_2dPoint c = W.at(s);
            const int L = sideAt(W.level, c + (W.offL + e) * W.n), R = sideAt(W.level, c - (W.offR + e) * W.n);
            if (!out.empty() && out.back().left == L && out.back().right == R) {
                out.back().s1 = s;
                continue;
            }
            if (!out.empty()) out.back().s1 = (out.back().s1 + s) / 2;
            Span sp;
            sp.wall = wi;
            sp.s0 = out.empty() ? 0 : out.back().s1;
            sp.s1 = s;
            sp.left = L;
            sp.right = R;
            out.push_back(sp);
        }
        if (!out.empty()) out.back().s1 = W.len;
        return out;
    }
    int itemOf(ObjectId id) const
    {
        for (size_t i = 0; i < m.items.size(); ++i)
            if (m.items[i].id == id) return int(i);
        return -1;
    }
    int wallIndexOf(ObjectId id) const
    {
        const int it = itemOf(id);
        if (it < 0) return -1;
        auto w = m.wallOfItem.find(size_t(it));
        return w == m.wallOfItem.end() ? -1 : w->second;
    }
    std::string sideName(int s) const { return s == kOutside ? "outside" : s == kNoRoom ? "no room" : label(m, size_t(s)); }

private:
    std::map<std::string, std::vector<Loop>> m_outer;
};

std::string compass4(const ON_2dVector& v)
{
    if (std::abs(v.y) >= std::abs(v.x)) return v.y > 0 ? "N" : "S";
    return v.x > 0 ? "E" : "W";
}

// N, NE, E ... NW (also north, north-east ...); "" when not a compass direction. Card 36A: 8 directions, so a wall off
// the axes is found by the way it looks (compass8 of its outward normal).
std::string sideWord(const std::string& s) { return compass8(compassVector(s)); }

// Where along the span an opening of width w fits, nearest the wanted centre, clear of the wall's other openings.
std::optional<double> fitIn(const Plan2& P, const Span& sp, double w, double want, double margin)
{
    const WallR& W = P.m.walls[sp.wall];
    const double lo = sp.s0 + w / 2 + margin, hi = sp.s1 - w / 2 - margin;
    if (hi < lo - 1e-9) return std::nullopt;
    auto clear = [&](double c) {
        for (const OpeningR& o : P.m.openings)
            if (o.wall >= 0 && size_t(o.wall) == sp.wall && std::abs(o.along - c) < (o.w + w) / 2 + margin) return false;
        return c - w / 2 >= -1e-9 && c + w / 2 <= W.len + 1e-9;
    };
    want = std::clamp(want, lo, std::max(lo, hi));
    const double step = std::max((hi - lo) / 400, 1e-3);
    for (int k = 0; k <= 800; ++k) {
        for (int sgn : {1, -1}) {
            const double c = want + sgn * k * step;
            if (c < lo - 1e-9 || c > hi + 1e-9) continue;
            if (clear(c)) return c;
        }
    }
    return std::nullopt;
}

// ---- the building's numbers -----------------------------------------------------------------------------------------
}  // namespace

std::map<std::string, std::string> buildingNumbers(const Document& doc)
{
    std::map<std::string, std::string> out;
    const BuildingModel m = recognize(doc, {});
    const double sq = m.mm > 0 ? 1e-6 / (m.mm * m.mm) : 1e-6;
    for (const Room& r : m.rooms) out[r.name + " area m2"] = fmt(std::round(r.area * sq * 100) / 100);
    if (!m.rooms.empty()) {
        const Circulation c = circulation(m, {});
        for (const Room& r : m.rooms) {
            auto d = c.depth.find(r.id);
            out[r.name + " depth"] = d == c.depth.end() ? "not reached" : std::to_string(d->second);
        }
        out["rooms reached"] = std::to_string(c.reached.size()) + " of " + std::to_string(m.rooms.size());
        out["exits"] = std::to_string(c.exits);
        for (const Outlook& o : outlooks(m)) {
            for (const Room& r : m.rooms)
                if (r.id == o.room) out[r.name + " daylight"] = o.daylight ? "yes (" + o.sides + ")" : "no";
        }
    }
    int doors = 0, windows = 0;
    for (const Opening& op : m.openings) (op.door ? doors : windows)++;
    out["doors"] = std::to_string(doors);
    out["windows"] = std::to_string(windows);
    for (const Facade& f : facades(m, 50 * m.mm))
        if (f.wallArea + f.windowArea + f.doorArea > 0) out[f.side + " facade wwr"] = fmt3(f.wwr);
    return out;
}

std::vector<std::string> numberChanges(const std::map<std::string, std::string>& before, const std::map<std::string, std::string>& after)
{
    std::vector<std::string> out;
    for (const auto& [k, v] : after) {
        auto b = before.find(k);
        if (b == before.end()) out.push_back(k + ": " + v + " (new)");
        else if (b->second != v) out.push_back(k + ": " + b->second + " -> " + v);
    }
    for (const auto& [k, v] : before)
        if (!after.count(k)) out.push_back(k + ": " + v + " -> gone");
    return out;
}

ObjectId resolve(const Document& doc, const Value& ref, std::string* why)
{
    if (ref.isNumber()) {
        if (doc.find(ObjectId(ref.n))) return ObjectId(ref.n);
        if (why) *why = "there is no object " + fmt(ref.n) + " (get_scene lists them)";
        return 0;
    }
    if (ref.isString()) {
        if (const Object* o = objectNamed(doc, ref.s, true)) return o->id;
        if (why) *why = "no object is named \"" + ref.s + "\" (find_objects finds names)";
        return 0;
    }
    if (why) *why = "give an object's id or its name";
    return 0;
}

// ---- room volumes ----------------------------------------------------------------------------------------------------
namespace {

std::unique_ptr<ON_Brep> volumeOf(const Document& doc, ObjectId room, std::string& name)
{
    const Object* r = doc.find(room);
    if (!r || kindOf(*r) != Kind::Room) return nullptr;
    for (const auto& [id, outline] : roomOutlines(doc)) {
        if (id != room || outline.size() < 3) continue;
        double h = facts(doc, room, "clear_height", 0);
        if (h <= 0) h = mm(doc, 3000);
        SketchModel sm(doc.absoluteTolerance(), ON_PI / 180);
        if (!s1001::addPrism(sm, outline, ON_3dVector(0, 0, h))) return nullptr;
        auto b = sm.toBrep(nullptr, true);
        if (!b || !b->IsValid()) return nullptr;
        name = isRoomName(r->name) ? r->name : "Room " + nameOf(doc, room);
        return b;
    }
    return nullptr;
}

std::string volumeKeyOf(const Object& o)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == kVolumeKey) return v;
    return {};
}

}  // namespace

std::unique_ptr<ON_Brep> roomVolume(const Document& doc, ObjectId room)
{
    std::string name;
    return volumeOf(doc, room, name);
}

ObjectId addRoomVolume(Document& doc, ObjectId room, std::string* why)
{
    const Object* r = doc.find(room);
    if (!r || kindOf(*r) != Kind::Room) {
        if (why) *why = "not a room";
        return 0;
    }
    const std::string k = key(r->uuid);
    for (const Object& o : doc.objects())
        if (volumeKeyOf(o) == k) return o.id;  // it has one
    std::string name;
    auto b = volumeOf(doc, room, name);
    if (!b) {
        if (why) *why = "its outline could not be made a solid";
        return 0;
    }
    const ObjectId id = doc.add(*b, r->layer);
    if (!id) return 0;
    doc.setObjectName(id, name);
    doc.setObjectUserStrings(id, {{kVolumeKey, k}});
    return id;
}

void refreshRoomVolumes(Document& doc)
{
    std::vector<std::pair<ObjectId, std::string>> vols;
    for (const Object& o : doc.objects())
        if (std::string k = volumeKeyOf(o); !k.empty() && !isArch(o)) vols.push_back({o.id, k});
    if (vols.empty()) return;
    for (const auto& [id, k] : vols) {
        const Object* r = byKey(doc, k);
        if (!r || kindOf(*r) != Kind::Room) {
            doc.remove(id);
            continue;
        }
        std::string name;
        auto b = volumeOf(doc, r->id, name);
        if (!b) continue;
        const Object* v = doc.find(id);
        const ON_BoundingBox now = objectBox(doc, *v), want = b->BoundingBox();
        const double tol = doc.absoluteTolerance() * 10;
        bool same = now.IsValid() && want.IsValid() && now.m_min.DistanceTo(want.m_min) <= tol && now.m_max.DistanceTo(want.m_max) <= tol;
        if (same) {
            const ON_Brep* old = ON_Brep::Cast(v->geometry.get());
            same = old && old->m_F.Count() == b->m_F.Count();
        }
        if (!same) doc.replace(id, *b);
        if (doc.find(id) && doc.find(id)->name != name) doc.setObjectName(id, name);
    }
}

// ---- the ops ------------------------------------------------------------------------------------------------------------
namespace {

using Op = std::function<void(Document&, const Value&, Answer&)>;

bool fail(Answer& a, const std::string& why)
{
    if (a.error.empty()) a.error = why;
    return false;
}

// "Level 1 at 0, storey 3300" for every level.
void levelLines(const Document& doc, Answer& a)
{
    Model m = readModel(doc, false);
    resolveLevels(m);
    for (const LevelR& L : m.levels)
        a.lines.push_back(L.name + ": id " + idText(m.items[L.item].id) + ", elevation " + fmt(L.elev) + ", storey height " + fmt(L.storey));
}

void opLevels(Document& doc, const Value& args, Answer& a)
{
    const int count = int(args.num("count", 1));
    if (count < 1 || count > 200) return void(fail(a, "count is 1 to 200"));
    Model m = readModel(doc, false);
    resolveLevels(m);
    const double storey = args.num("storey_height", m.levels.empty() ? mm(doc, 3000) : m.levels.back().storey);
    if (storey <= 0) return void(fail(a, "storey_height must be more than 0"));
    double elev = 0;
    if (const Value* e = args.get("elevation"); e && e->isNumber()) elev = e->n;
    else if (!m.levels.empty()) elev = m.levels.back().elev + m.levels.back().storey;
    std::string why;
    const auto ids = addLevels(doc, count, elev, storey, args.str("name"), &why);
    if (int(ids.size()) < count) return void(fail(a, why.empty() ? "the levels could not be made" : why));
    a.made = ids;
    a.lines.push_back(std::to_string(ids.size()) + " level(s) made from elevation " + fmt(elev) + ", storey height " + fmt(storey) + ". Levels now:");
    levelLines(doc, a);
}

std::string wallLine(const Document& doc, ObjectId id)
{
    return "wall " + idText(id) + ": length " + fmt(facts(doc, id, "length")) + ", thickness " + fmt(facts(doc, id, "thickness")) + ", height " +
           fmt(facts(doc, id, "height"));
}

void opWalls(Document& doc, const Value& args, Answer& a)
{
    Value p = paramsFrom(args, Kind::Wall);
    std::string why;
    std::vector<ObjectId> ids;
    if (const Value* r = args.get("room")) {
        const ObjectId room = resolve(doc, *r, &why);
        if (!room) return void(fail(a, "room: " + why));
        ids = addWallsRound(doc, room, p, &why);
    } else if (auto c = pointsOf(args.get("corners")); c && c->size() == 2) {
        const ON_3dPoint lo((*c)[0].x < (*c)[1].x ? (*c)[0].x : (*c)[1].x, std::min((*c)[0].y, (*c)[1].y), 0);
        const ON_3dPoint hi(std::max((*c)[0].x, (*c)[1].x), std::max((*c)[0].y, (*c)[1].y), 0);
        ids = addWalls(doc, {lo, ON_3dPoint(hi.x, lo.y, 0), hi, ON_3dPoint(lo.x, hi.y, 0)}, true, p, &why);
    } else if (auto pts = pointsOf(args.get("points")); pts && pts->size() >= 2) {
        ids = addWalls(doc, *pts, args.flag("closed", false), p, &why);
    } else {
        return void(fail(a, "give points=[[x, y], ...] (closed=true for a ring), corners=[[x0, y0], [x1, y1]] or room= (walls round it)"));
    }
    if (ids.empty()) return void(fail(a, why.empty() ? "no wall made" : why));
    a.made = ids;
    double total = 0;
    for (ObjectId id : ids) total += facts(doc, id, "length");
    a.lines.push_back(std::to_string(ids.size()) + " wall(s) made, " + fmt(total) + " long in all (joined at their corners):");
    for (ObjectId id : ids) a.lines.push_back("  " + wallLine(doc, id));
}

void roomLines(const Document& doc, ObjectId room, Answer& a)
{
    const double sq = 1e-6 / (mm(doc, 1) * mm(doc, 1));
    a.lines.push_back("room " + idText(room) + " " + nameOf(doc, room) + ": area " + fmt(std::round(facts(doc, room, "area") * sq * 100) / 100) +
                      " m2, perimeter " + fmt(facts(doc, room, "perimeter")) + ", clear height " + fmt(facts(doc, room, "clear_height")) +
                      (facts(doc, room, "enclosed", 1) > 0.5 ? "" : " (its walls do not close round it)"));
    const Object* o = doc.find(room);
    if (!o) return;
    const Info d = details(doc, *o);
    auto ids = [&](const char* k) {
        std::string s;
        if (const Info* l = d.get(k))
            for (const Info& x : l->list) {
                const Info* id = x.kind == Info::Kind::Map ? x.get("id") : &x;
                const Info* to = x.kind == Info::Kind::Map ? x.get("to") : nullptr;
                s += (s.empty() ? "" : ", ") + (id ? fmt(id->number) : std::string("?")) + (to ? " to " + to->text : std::string());
            }
        return s.empty() ? std::string("none") : s;
    };
    a.lines.push_back("  walls round it: " + ids("walls") + "; doors: " + ids("doors") + "; windows: " + ids("windows"));
}

void opRoom(Document& doc, const Value& args, Answer& a)
{
    Value p = paramsFrom(args, Kind::Room, {"mode"});
    std::string why;
    ObjectId id = 0;
    std::optional<std::vector<ON_3dPoint>> outline;
    if (auto c = pointsOf(args.get("corners")); c && c->size() == 2) {
        const double x0 = std::min((*c)[0].x, (*c)[1].x), x1 = std::max((*c)[0].x, (*c)[1].x);
        const double y0 = std::min((*c)[0].y, (*c)[1].y), y1 = std::max((*c)[0].y, (*c)[1].y);
        outline = std::vector<ON_3dPoint>{ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y0, 0), ON_3dPoint(x1, y1, 0), ON_3dPoint(x0, y1, 0)};
    } else if (auto o = pointsOf(args.get("outline")); o && o->size() >= 3) {
        outline = *o;
    }
    if (outline) {
        id = addRoomOutline(doc, *outline, p, &why);
        if (id && args.get("walls")) {
            const Value* w = args.get("walls");
            Value wp = w->isObject() ? *w : Value::object();
            if (!w->isBool() || w->b) {
                const auto ws = addWallsRound(doc, id, wp, &why);
                if (ws.empty()) return void(fail(a, "walls round it: " + why));
                a.made.insert(a.made.end(), ws.begin(), ws.end());
                a.lines.push_back(std::to_string(ws.size()) + " walls made round it (outside its outline: it keeps its size).");
            }
        }
    } else if (auto at = pointOf(args.get("at"))) {
        id = addRoomAt(doc, *at, p, &why);
    } else {
        return void(fail(a, "give at=[x, y] (a point inside walls), outline=[[x, y], ...] or corners=[[x0, y0], [x1, y1]]"));
    }
    if (!id) return void(fail(a, why.empty() ? "no room made" : why));
    a.made.insert(a.made.begin(), id);
    if (args.flag("volume", false)) {
        if (const ObjectId v = addRoomVolume(doc, id, &why)) {
            a.made.push_back(v);
            a.lines.push_back("its volume: solid " + idText(v) + " \"" + nameOf(doc, v) + "\" (follows the room)");
        } else {
            a.notes.push_back("no volume: " + why);
        }
    }
    roomLines(doc, id, a);
}

// The wall and the place along it for a door or window: wall= (along= / at= / position=), between=[A, B], or room= side=.
struct Place {
    ObjectId wall = 0;
    double along = 0;
    std::string between;
};

std::optional<Place> placeOpening(Document& doc, const Value& args, double width, bool door, Answer& a)
{
    Plan2 P(doc);
    std::string why;
    const double margin = mm(doc, 100);
    const double position = std::clamp(args.num("position", 0.5), 0.0, 1.0);
    auto usable = [&](const Span& s) { return s.s1 - s.s0 - width - 2 * margin; };
    // Card 37E: along= (on the span's wall, from its start) or at=[x, y] say where in the stretches room= / between= find:
    // the stretch holding that place first, the opening as near it as fits.
    const Value* alongArg = args.get("along");
    const auto atArg = pointOf(args.get("at"));
    auto wantedIn = [&](const Span& sp) -> std::optional<double> {
        const WallR& W = P.m.walls[sp.wall];
        if (alongArg && alongArg->isNumber()) return alongArg->n;
        if (atArg) return (ON_2dPoint(atArg->x, atArg->y) - W.a) * W.d;
        return std::nullopt;
    };
    auto distTo = [&](const Span& sp) {
        const WallR& W = P.m.walls[sp.wall];
        if (alongArg && alongArg->isNumber()) return alongArg->n < sp.s0 ? sp.s0 - alongArg->n : alongArg->n > sp.s1 ? alongArg->n - sp.s1 : 0.0;
        const ON_2dPoint q(atArg->x, atArg->y);
        const double s = std::clamp((q - W.a) * W.d, sp.s0, sp.s1);
        return q.DistanceTo(W.at(s));
    };
    auto placeIn = [&](const std::vector<Span>& cands, const std::string& what) -> std::optional<Place> {
        std::vector<Span> c = cands;
        std::sort(c.begin(), c.end(), [&](const Span& x, const Span& y) { return usable(x) > usable(y); });
        if (!args.get("wall") && ((alongArg && alongArg->isNumber()) || atArg)) {
            std::stable_sort(c.begin(), c.end(), [&](const Span& x, const Span& y) { return distTo(x) < distTo(y); });
            for (const Span& sp : c) {
                if (auto at = fitIn(P, sp, width, *wantedIn(sp), margin)) {
                    Place pl;
                    pl.wall = P.m.items[P.m.walls[sp.wall].item].id;
                    pl.along = *at;
                    pl.between = P.sideName(sp.left) + " | " + P.sideName(sp.right);
                    if (std::abs(*at - *wantedIn(sp)) > mm(doc, 1))
                        a.notes.push_back("placed at " + fmt(*at) + " along wall " + idText(pl.wall) + ", the nearest place it fits to " + fmt(*wantedIn(sp)) +
                                          " (other openings and " + fmt(margin) + " from the stretch's ends count)");
                    return pl;
                }
            }
        }
        for (const Span& sp : c) {
            const double want = sp.s0 + width / 2 + margin + position * std::max(0.0, usable(sp));
            if (auto at = fitIn(P, sp, width, want, margin)) {
                Place pl;
                pl.wall = P.m.items[P.m.walls[sp.wall].item].id;
                pl.along = *at;
                pl.between = P.sideName(sp.left) + " | " + P.sideName(sp.right);
                return pl;
            }
        }
        fail(a, cands.empty() ? "there is no wall " + what
                              : "no room for a " + fmt(width) + " wide " + (door ? std::string("door") : std::string("window")) + " in the wall " + what +
                                    " (the longest stretch there is " + fmt(std::max(0.0, c.front().s1 - c.front().s0)) + ", other openings and " +
                                    fmt(margin) + " from its ends count)");
        return std::nullopt;
    };
    if (const Value* w = args.get("wall")) {
        const ObjectId id = resolve(doc, *w, &why);
        if (!id) return fail(a, "wall: " + why), std::nullopt;
        const int wi = P.wallIndexOf(id);
        if (wi < 0) return fail(a, "object " + idText(id) + " is not a wall (intent walls makes them)"), std::nullopt;
        const WallR& W = P.m.walls[size_t(wi)];
        Place pl;
        pl.wall = id;
        if (const Value* al = args.get("along"); al && al->isNumber()) {
            pl.along = al->n;
        } else if (auto at = pointOf(args.get("at"))) {
            pl.along = std::clamp((ON_2dPoint(at->x, at->y) - W.a) * W.d, width / 2, std::max(width / 2, W.len - width / 2));
        } else {
            std::vector<Span> sp = P.spans(size_t(wi));
            std::vector<Span> roomy;
            for (const Span& s : sp)
                if (s.left >= 0 || s.right >= 0) roomy.push_back(s);
            return placeIn(roomy.empty() ? sp : roomy, idText(id));
        }
        if (pl.along - width / 2 < -1e-6 || pl.along + width / 2 > W.len + 1e-6)
            return fail(a, "along " + fmt(pl.along) + " puts it past the wall's ends (the wall is " + fmt(W.len) + " long)"), std::nullopt;
        return pl;
    }
    auto roomRef = [&](const Value& v) -> std::optional<int> {
        if (v.isString() && lowerText(v.s) == "outside") return kOutside;
        const ObjectId id = resolve(doc, v, &why);
        const int it = id ? P.itemOf(id) : -1;
        if (it < 0 || P.m.items[size_t(it)].d.kind != Kind::Room) {
            fail(a, id ? "object " + idText(id) + " is not a room" : why);
            return std::nullopt;
        }
        return it;
    };
    if (const Value* b = args.get("between")) {
        if (!b->isArray() || b->items.size() != 2) return fail(a, "between is two rooms: [\"Living\", \"Hall\"] (or \"outside\")"), std::nullopt;
        const auto A = roomRef(b->items[0]), B = roomRef(b->items[1]);
        if (!A || !B) return std::nullopt;
        std::vector<Span> c;
        for (size_t wi = 0; wi < P.m.walls.size(); ++wi)
            for (const Span& s : P.spans(wi))
                if ((s.left == *A && s.right == *B) || (s.left == *B && s.right == *A)) c.push_back(s);
        return placeIn(c, "between " + P.sideName(*A) + " and " + P.sideName(*B) +
                              " (they must share a wall: read_building include=[\"adjacency\"] shows which rooms do)");
    }
    if (const Value* r = args.get("room")) {
        const auto R = roomRef(*r);
        if (!R) return std::nullopt;
        const std::string side = sideWord(args.str("side"));
        if (args.get("side") && side.empty()) return fail(a, "side is N, S, E, W (or NE, SE, SW, NW)"), std::nullopt;
        std::vector<Span> outsideOnes, any;
        for (size_t wi = 0; wi < P.m.walls.size(); ++wi) {
            const WallR& W = P.m.walls[wi];
            for (const Span& s : P.spans(wi)) {
                if (s.left != *R && s.right != *R) continue;
                const ON_2dVector out = s.left == *R ? -W.n : W.n;  // from the room across the wall
                if (!side.empty() && compass8(out) != side) continue;
                const int other = s.left == *R ? s.right : s.left;
                (other == kOutside ? outsideOnes : any).push_back(s);
            }
        }
        // A window looks out: only outside walls; a door prefers them.
        if (!door) return placeIn(outsideOnes, "of " + P.sideName(*R) + " to the outside" + (side.empty() ? "" : " on its " + side + " side"));
        return placeIn(outsideOnes.empty() ? any : outsideOnes, "of " + P.sideName(*R) + (side.empty() ? "" : " on its " + side + " side"));
    }
    fail(a, "say where: wall= (with along= or at=), between=[room, room], or room= with side=");
    return std::nullopt;
}

void openingLines(const Document& doc, ObjectId id, Answer& a)
{
    const Object* o = doc.find(id);
    if (!o) return;
    const Info d = details(doc, *o);
    std::string connects;
    if (const Info* c = d.get("connects"))
        for (const Info& x : c->list) connects += (connects.empty() ? "" : " | ") + x.text;
    const bool door = kindOf(*o) == Kind::Door;
    a.lines.push_back(std::string(door ? "door " : "window ") + idText(id) + " in wall " + (d.get("wall") ? fmt(d.get("wall")->number) : "?") +
                      " at " + fmt(facts(doc, id, "along")) + " along it: " + fmt(facts(doc, id, "width")) + " x " + fmt(facts(doc, id, "height")) +
                      (door ? "" : ", sill " + fmt(facts(doc, id, "sill"))) + ", between " + connects + ", looks " +
                      (d.get("facing") ? d.get("facing")->text : std::string("?")) + (d.get("not_cut") ? " (NOT cut: " + d.get("not_cut")->text + ")" : ""));
}

void opOpening(Document& doc, const Value& args, Answer& a, Kind kind)
{
    const bool door = kind == Kind::Door;
    const double width = args.num("width", mm(doc, door ? 900 : 1200));
    if (width <= 0) return void(fail(a, "width must be more than 0"));
    const auto pl = placeOpening(doc, args, width, door, a);
    if (!pl) return;
    Value p = paramsFrom(args, kind, {"host", "along"});
    p.set("width", Value::number(width));
    p.set("along", Value::number(pl->along));
    std::string why;
    const ObjectId id = addOpening(doc, kind, pl->wall, p, std::nullopt, &why);
    if (!id) return void(fail(a, why.empty() ? "it could not be made" : why));
    a.made.push_back(id);
    openingLines(doc, id, a);
    if (facts(doc, id, "width", 0) <= 0) a.notes.push_back("it was not cut into its wall");
}

void opDoor(Document& doc, const Value& args, Answer& a) { opOpening(doc, args, a, Kind::Door); }
void opWindow(Document& doc, const Value& args, Answer& a) { opOpening(doc, args, a, Kind::Window); }

std::map<std::string, std::string> objectNumbers(const Document& doc);

// A row of windows: on a wall, on a room's side, or on every outside wall of an orientation; by count, spacing or wwr.
void opWindows(Document& doc, const Value& args, Answer& a)
{
    Plan2 P(doc);
    std::string why;
    const double margin = mm(doc, 300);
    std::vector<Span> targets;
    std::string side = sideWord(args.str("side"));
    if (args.get("side") && side.empty()) return void(fail(a, "side is N, S, E, W (or NE, SE, SW, NW)"));
    std::optional<int> roomItem;
    if (const Value* r = args.get("room")) {
        const ObjectId id = resolve(doc, *r, &why);
        const int it = id ? P.itemOf(id) : -1;
        if (it < 0 || P.m.items[size_t(it)].d.kind != Kind::Room) return void(fail(a, id ? "object " + idText(id) + " is not a room" : "room: " + why));
        roomItem = it;
    }
    std::optional<int> onlyWall;
    if (const Value* w = args.get("wall")) {
        const ObjectId id = resolve(doc, *w, &why);
        if (!id) return void(fail(a, "wall: " + why));
        onlyWall = P.wallIndexOf(id);
        if (*onlyWall < 0) return void(fail(a, "object " + idText(id) + " is not a wall"));
    }
    if (!onlyWall && !roomItem && side.empty()) return void(fail(a, "say where: wall=, room= (with side=), or side= (every outside wall looking that way)"));
    for (size_t wi = 0; wi < P.m.walls.size(); ++wi) {
        if (onlyWall && int(wi) != *onlyWall) continue;
        const WallR& W = P.m.walls[wi];
        for (const Span& s : P.spans(wi)) {
            const bool leftOut = s.left == kOutside, rightOut = s.right == kOutside;
            if (leftOut == rightOut) continue;  // not between a room (or the inside) and the outside
            const int inside = leftOut ? s.right : s.left;
            const ON_2dVector out = leftOut ? W.n : -W.n;
            if (roomItem && inside != *roomItem) continue;
            if (!side.empty() && compass8(out) != side) continue;
            targets.push_back(s);
        }
    }
    if (targets.empty()) return void(fail(a, "no outside wall there (windows go in walls between a room and the outside)"));
    // Card 36A: a wwr below what the facade has: its windows there made narrower (each keeps its middle, height and sill),
    // the narrowest taken out first when they would go below min_width.
    if (const Value* wv = args.get("wwr"); wv && wv->isNumber() && wv->n > 0 && wv->n < 0.95) {
        const BuildingModel bm = recognize(doc, {});
        std::set<std::string> sides;
        for (const Span& s : targets) sides.insert(compass8(s.left == kOutside ? P.m.walls[s.wall].n : -P.m.walls[s.wall].n));
        double gross = 0, open = 0;
        for (const Facade& f : facades(bm, 50 * bm.mm))
            if (sides.count(f.side)) gross += f.wallArea + f.windowArea + f.doorArea, open += f.windowArea + f.doorArea;
        const double excess = open - wv->n * gross;
        if (gross > 0 && excess > 1e-6 * gross) {
            struct Win {
                ObjectId id;
                double w, h;
            };
            std::vector<Win> wins;
            for (const OpeningR& o : P.m.openings) {
                if (o.door || o.wall < 0) continue;
                for (const Span& s : targets)
                    if (size_t(o.wall) == s.wall && o.along >= s.s0 - 1e-6 && o.along <= s.s1 + 1e-6) {
                        wins.push_back({P.m.items[o.item].id, o.w, o.h});
                        break;
                    }
            }
            double glass = 0;
            for (const Win& w : wins) glass += w.w * w.h;
            if (excess >= glass - 1e-9)
                return void(fail(a, "the facade's doors alone are at wwr " + fmt3((open - glass) / gross) + " (wwr " + fmt3(wv->n) +
                                        " asked): taking out every window there would not do"));
            const double minW = args.num("min_width", mm(doc, 600));
            std::sort(wins.begin(), wins.end(), [](const Win& x, const Win& y) { return x.w * x.h < y.w * y.h; });
            // Take out the smallest while the rest, scaled to the glass left, would be narrower than min_width.
            const double keepGlass = glass - excess;
            std::vector<Win> gone;
            while (wins.size() > 1) {
                double left = 0, narrowest = 1e300;
                for (const Win& w : wins) left += w.w * w.h;
                for (const Win& w : wins) narrowest = std::min(narrowest, w.w * keepGlass / left);
                if (narrowest >= minW - 1e-9 || left <= keepGlass) break;
                gone.push_back(wins.front());
                wins.erase(wins.begin());
            }
            double left = 0;
            for (const Win& w : wins) left += w.w * w.h;
            const double f = left > 0 ? keepGlass / left : 0;  // above 1 when the smallest were taken out: the rest a little wider
            const auto before = objectNumbers(doc);
            for (const Win& w : gone) {
                a.lines.push_back(nameOf(doc, w.id) + " taken out (" + fmt(w.w) + " x " + fmt(w.h) + ")");
                doc.remove(w.id);
            }
            for (const Win& w : wins) {
                Value pp = Value::object();
                pp.set("width", Value::number(w.w * f));
                Report rep;
                if (!setParams(doc, w.id, pp, &why, &rep)) return void(fail(a, nameOf(doc, w.id) + ": " + why));
                a.lines.push_back(nameOf(doc, w.id) + " width " + fmt(w.w) + " -> " + fmt(w.w * f));
            }
            if (!gone.empty()) update(doc);
            a.lines.insert(a.lines.begin(), "wwr " + fmt3(wv->n) + " of " + fmt(gross * 1e-6 / (bm.mm * bm.mm)) + " m2 of facade (it was " + fmt3(open / gross) +
                                                "): " + std::to_string(wins.size()) + " window(s) " + (f > 1 ? std::string("widened") : std::string("narrowed")) + " to " + fmt3(f) + " of their width" +
                                                (gone.empty() ? std::string() : ", " + std::to_string(gone.size()) + " taken out (narrower than min_width " + fmt(minW) + " otherwise)") +
                                                "; doors as they are:");
            for (const auto& c : numberChanges(before, objectNumbers(doc))) a.changes.push_back(c);
            return;
        }
    }
    // Card 37E: a wwr above what the facade has, with no free wall for new windows (or widen=true): the windows already
    // there made wider, each keeping its middle, height and sill, as far as their neighbours and the wall's ends let them.
    auto grow = [&]() {
        const Value* wv = args.get("wwr");
        if (!wv || !wv->isNumber() || wv->n <= 0 || wv->n >= 0.95) return void(fail(a, "widen=true widens the windows to a wwr= (between 0 and 0.95)"));
        const BuildingModel bm = recognize(doc, {});
        std::set<std::string> sides;
        for (const Span& s : targets) sides.insert(compass8(s.left == kOutside ? P.m.walls[s.wall].n : -P.m.walls[s.wall].n));
        double gross = 0, open = 0;
        for (const Facade& f : facades(bm, 50 * bm.mm))
            if (sides.count(f.side)) gross += f.wallArea + f.windowArea + f.doorArea, open += f.windowArea + f.doorArea;
        const double need = wv->n * gross - open;
        if (gross <= 0) return void(fail(a, "no facade there to measure"));
        if (need <= 0) return void(fail(a, "the facade is at " + fmt3(open / gross) + " already (wwr " + fmt3(wv->n) + " asked): nothing to add"));
        const double gap = mm(doc, 100);
        struct G {
            ObjectId id;
            double along, w, h, maxW;
        };
        std::vector<G> gs;
        for (const OpeningR& o : P.m.openings) {
            if (o.door || o.wall < 0) continue;
            const Span* in = nullptr;
            for (const Span& s : targets)
                if (size_t(o.wall) == s.wall && o.along >= s.s0 - 1e-6 && o.along <= s.s1 + 1e-6) in = &s;
            if (!in) continue;
            double lo = in->s0 + gap, hi = in->s1 - gap;
            for (const OpeningR& q : P.m.openings) {
                if (&q == &o || q.wall != o.wall) continue;
                // A window beside it grows too: each gets up to the middle of the gap between them; a door stays.
                if (q.along < o.along) lo = std::max(lo, q.door ? q.along + q.w / 2 + gap : (q.along + q.w / 2 + o.along - o.w / 2) / 2 + gap / 2);
                else hi = std::min(hi, q.door ? q.along - q.w / 2 - gap : (q.along - q.w / 2 + o.along + o.w / 2) / 2 - gap / 2);
            }
            gs.push_back({P.m.items[o.item].id, o.along, o.w, o.h, std::max(o.w, 2 * std::min(o.along - lo, hi - o.along))});
        }
        if (gs.empty()) return void(fail(a, "no window there to widen and no free wall for a new one (doors take it)"));
        auto added = [&](double f) {
            double s = 0;
            for (const G& g : gs) s += (std::min(g.w * f, g.maxW) - g.w) * g.h;
            return s;
        };
        double fHi = 1;
        for (const G& g : gs) fHi = std::max(fHi, g.maxW / g.w);
        double f = fHi;
        const bool short_ = added(fHi) < need - 1e-6 * gross;
        if (!short_) {
            double f0 = 1;
            for (int it = 0; it < 100; ++it) {
                const double mid = (f0 + f) / 2;
                (added(mid) < need ? f0 : f) = mid;
            }
        }
        const auto before = objectNumbers(doc);
        std::string why;
        for (const G& g : gs) {
            const double nw = std::min(g.w * f, g.maxW);
            if (nw <= g.w + 1e-6) continue;
            Value pp = Value::object();
            pp.set("width", Value::number(nw));
            Report rep;
            if (!setParams(doc, g.id, pp, &why, &rep)) return void(fail(a, nameOf(doc, g.id) + ": " + why));
            a.lines.push_back(nameOf(doc, g.id) + " width " + fmt(g.w) + " -> " + fmt(nw) + " (its middle, height and sill kept)");
        }
        const double reached = (open + added(f)) / gross;
        a.lines.insert(a.lines.begin(), "wwr " + fmt3(wv->n) + " of " + fmt(gross * 1e-6 / (bm.mm * bm.mm)) + " m2 of facade (it was " + fmt3(open / gross) +
                                            "): no new windows, the " + std::to_string(gs.size()) + " there widened" +
                                            (short_ ? " as far as the wall lets them, to wwr " + fmt3(reached) : std::string()) + ":");
        if (short_)
            a.notes.push_back("wwr " + fmt3(wv->n) + " not reached (" + fmt3(reached) + "): the windows are as wide as their neighbours and the wall's ends let "
                              "them; make them taller (intent set kind=window params={\"height\": ...}, or sill= with keep_head=true) or ask a lower wwr");
        for (const auto& c : numberChanges(before, objectNumbers(doc))) a.changes.push_back(c);
    };
    const Value* growArg = args.get("widen");
    if (growArg && growArg->isBool() && growArg->b) return grow();
    const double height = args.num("height", mm(doc, 1500));
    const double sill = args.num("sill", mm(doc, 900));
    double width = args.num("width", mm(doc, 1200));
    const double spacing = args.num("spacing", mm(doc, 3000));
    const int countEach = int(args.num("count", 0));
    if (height <= 0 || width <= 0 || sill < 0 || spacing <= 0) return void(fail(a, "width, height and spacing more than 0, sill 0 or more"));
    // The free stretches: each span less its ends and the doors and windows already in it (with a gap round them).
    struct Free {
        Span span;
        double s0, s1;
        int n = 0;
        double w = 0;
    };
    std::vector<Free> free;
    std::vector<size_t> spanOf;
    for (size_t k = 0; k < targets.size(); ++k) {
        const Span& s = targets[k];
        std::vector<std::pair<double, double>> parts{{s.s0 + margin, s.s1 - margin}};
        for (const OpeningR& o : P.m.openings) {
            if (o.wall < 0 || size_t(o.wall) != s.wall) continue;
            const double b0 = o.along - o.w / 2 - margin, b1 = o.along + o.w / 2 + margin;
            std::vector<std::pair<double, double>> next;
            for (const auto& [x0, x1] : parts) {
                if (b1 <= x0 || b0 >= x1) {
                    next.push_back({x0, x1});
                    continue;
                }
                if (b0 > x0) next.push_back({x0, b0});
                if (b1 < x1) next.push_back({b1, x1});
            }
            parts = next;
        }
        for (const auto& [x0, x1] : parts)
            if (x1 - x0 >= mm(doc, 900)) free.push_back({s, x0, x1, 0}), spanOf.push_back(k);
    }
    // How many in each: one each spacing (at least one), or count= in each wall stretch shared out by length.
    int total = 0;
    for (size_t i = 0; i < free.size(); ++i) {
        const double len = free[i].s1 - free[i].s0;
        if (countEach > 0) {
            double spanFree = 0;
            for (size_t j = 0; j < free.size(); ++j)
                if (spanOf[j] == spanOf[i]) spanFree += free[j].s1 - free[j].s0;
            free[i].n = int(std::round(countEach * len / spanFree));
        } else {
            free[i].n = std::max(1, int(std::floor(len / spacing)));
        }
        total += free[i].n;
    }
    if (total == 0) {
        if (const Value* wv = args.get("wwr"); wv && wv->isNumber()) return grow();
        return void(fail(a, "the walls there have no free stretch for a window (doors and windows take them)"));
    }
    if (const Value* wv = args.get("wwr"); wv && wv->isNumber()) {
        // The width that brings the facade(s) to that window-to-wall ratio (openings over the facade's whole area).
        if (wv->n <= 0 || wv->n >= 0.95) return void(fail(a, "wwr is between 0 and 0.95"));
        const BuildingModel m = recognize(doc, {});
        std::set<std::string> sides;
        for (const Span& s : targets) {
            const WallR& W = P.m.walls[s.wall];
            sides.insert(compass8(s.left == kOutside ? W.n : -W.n));
        }
        double gross = 0, open = 0;
        for (const Facade& f : facades(m, 50 * m.mm))
            if (sides.count(f.side)) gross += f.wallArea + f.windowArea + f.doorArea, open += f.windowArea + f.doorArea;
        const double need = wv->n * gross - open;
        if (need <= 0) return void(fail(a, "the facade is at " + fmt3(gross > 0 ? open / gross : 0) + " already (wwr " + fmt3(wv->n) + " asked): nothing to add"));
        // The glass shared out by the free stretches' lengths: a longer stretch gets wider windows.
        double freeLen = 0;
        for (const Free& f : free) freeLen += f.n > 0 ? f.s1 - f.s0 : 0;
        for (Free& f : free)
            if (f.n > 0) f.w = need * (f.s1 - f.s0) / freeLen / (f.n * height);
        a.lines.push_back("wwr " + fmt3(wv->n) + " of " + fmt(gross * 1e-6 / (m.mm * m.mm)) + " m2 of facade: " + std::to_string(total) + " windows " +
                          fmt(height) + " high (" + fmt(need * 1e-6 / (m.mm * m.mm)) + " m2 more glass, shared by the free wall's length)");
    }
    for (Free& f : free)
        if (f.w <= 0) f.w = width;
    const double gap = mm(doc, 100);
    for (const Free& f : free)
        if (f.n > 0 && f.n * f.w + (f.n - 1) * gap > f.s1 - f.s0 + 1e-6) {
            if (const Value* wv = args.get("wwr"); wv && wv->isNumber()) {
                a.lines.clear();
                return grow();
            }
            return void(fail(a, std::to_string(f.n) + " windows " + fmt(f.w) + " wide do not fit in the free " + fmt(f.s1 - f.s0) + " of wall " +
                                    idText(P.m.items[P.m.walls[f.span.wall].item].id) + " (fewer, narrower or taller windows; a lower wwr)"));
        }
    std::vector<ObjectId> made;
    for (const Free& f : free) {
        for (int i = 0; i < f.n; ++i) {
            const double c = f.s0 + (i + 0.5) * (f.s1 - f.s0) / f.n;
            Value p = Value::object();
            p.set("width", Value::number(f.w));
            p.set("height", Value::number(height));
            p.set("sill", Value::number(sill));
            p.set("along", Value::number(c));
            const ObjectId wall = P.m.items[P.m.walls[f.span.wall].item].id;
            const ObjectId id = addOpening(doc, Kind::Window, wall, p, std::nullopt, &why);
            if (!id) return void(fail(a, "window in wall " + idText(wall) + ": " + why));
            made.push_back(id);
            a.made.push_back(id);
        }
    }
    a.lines.push_back(std::to_string(made.size()) + " windows made, " + fmt(height) + " high, sill " + fmt(sill) + ":");
    for (ObjectId id : made) openingLines(doc, id, a);
}

// Card 37E: the part of a loop on one side of a line x = c (axis 0) or y = c (axis 1): keep >= c when `high`.
Loop clipLoop(const Loop& in, int axis, double c, bool high)
{
    Loop out;
    auto v = [&](const ON_2dPoint& p) { return (axis == 0 ? p.x : p.y) - c; };
    auto keep = [&](const ON_2dPoint& p) { return high ? v(p) >= 0 : v(p) <= 0; };
    for (size_t i = 0; i < in.size(); ++i) {
        const ON_2dPoint& p = in[i];
        const ON_2dPoint& q = in[(i + 1) % in.size()];
        if (keep(p)) out.push_back(p);
        if (keep(p) != keep(q)) {
            const double t = v(p) / (v(p) - v(q));
            out.push_back(p + t * (q - p));
        }
    }
    return out;
}

// Card 37E: a room split in two by a new wall across it (split_room): room=, the wall's line x= or y= (or at=[x, y] with
// direction=NS / EW, or area= m2 for the new part with side=); the new part (on side=, default E or N) becomes a new room
// (name=, use=), the room keeps the rest (its point moved there, so it follows correctly); door_to= a room (or
// "outside") puts a door from the new room into it.
void opSplitRoom(Document& doc, const Value& args, Answer& a)
{
    std::string why;
    const Value* rv = args.get("room");
    if (!rv) return void(fail(a, "room= the room to split (name or id)"));
    const ObjectId roomId = resolve(doc, *rv, &why);
    if (!roomId) return void(fail(a, "room: " + why));
    Plan2 P(doc);
    const int item = P.itemOf(roomId);
    const detail::RoomR* R = nullptr;
    for (const auto& r : P.m.rooms)
        if (item >= 0 && r.item == size_t(item)) R = &r;
    if (!R || R->outline.size() < 3) return void(fail(a, "object " + idText(roomId) + " is not a room with an outline (intent room makes one)"));
    const Loop outline = R->outline;
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const auto& q : outline) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
    // The wall's thickness: thickness=, else the thinnest wall round the room.
    double t = args.num("thickness", 0);
    if (t <= 0) {
        t = 1e300;
        for (const WallR& W : P.m.walls) {
            if (W.level != R->level) continue;
            for (const auto& q : outline) {
                const double s = (q - W.a) * W.d, h = (q - W.a) * W.n;
                if (s >= -W.t && s <= W.len + W.t && h >= -W.offR - mm(doc, 1) && h <= W.offL + mm(doc, 1)) t = std::min(t, W.t);
            }
        }
        if (t > 1e299) t = mm(doc, 100);
    }
    int axis = -1;  // 0: the wall runs north-south (x = c); 1: east-west (y = c)
    double c = 0;
    std::string side = sideWord(args.str("side"));
    if (args.get("side") && side != "N" && side != "S" && side != "E" && side != "W") return void(fail(a, "side is N, S, E or W: where the new room goes"));
    if (const Value* x = args.get("x"); x && x->isNumber()) axis = 0, c = x->n;
    else if (const Value* y = args.get("y"); y && y->isNumber()) axis = 1, c = y->n;
    else if (auto at = pointOf(args.get("at"))) {
        const std::string d = lowerText(args.str("direction"));
        if (d == "ns" || d == "n" || d == "s" || d == "north-south") axis = 0, c = at->x;
        else if (d == "ew" || d == "e" || d == "w" || d == "east-west") axis = 1, c = at->y;
        else return void(fail(a, "with at=, direction= NS (the wall runs north-south) or EW"));
    } else if (const Value* ar = args.get("area"); ar && ar->isNumber()) {
        if (side.empty()) return void(fail(a, "with area=, side= N, S, E or W: the new room's side"));
        axis = side == "E" || side == "W" ? 0 : 1;
        const bool high = side == "E" || side == "N";
        const double want = ar->n * 1e6 * mm(doc, 1) * mm(doc, 1);
        double lo = axis == 0 ? x0 : y0, hi = axis == 0 ? x1 : y1;
        auto partArea = [&](double cc) { return std::abs(signedArea(clipLoop(outline, axis, high ? cc + t / 2 : cc - t / 2, high))); };
        if (partArea(high ? lo : hi) < want) return void(fail(a, "the room is not that big: " + fmt(std::round(signedArea(outline) * 1e-6 / (mm(doc, 1) * mm(doc, 1)) * 100) / 100) + " m2"));
        for (int it = 0; it < 80; ++it) {
            const double mid = (lo + hi) / 2;
            const double ar2 = partArea(mid);
            if ((ar2 > want) == high) lo = mid;
            else hi = mid;
        }
        c = (lo + hi) / 2;
    } else {
        return void(fail(a, "say where the wall goes: x= or y= (its line), at=[x, y] with direction=NS or EW, or area= (m2, the new room) with side="));
    }
    if (side.empty()) side = axis == 0 ? "E" : "N";
    if ((axis == 0) != (side == "E" || side == "W")) return void(fail(a, "side= must be across the wall: E or W for a north-south wall, N or S for an east-west one"));
    const bool newHigh = side == "E" || side == "N";
    const double lo = axis == 0 ? x0 : y0, hi = axis == 0 ? x1 : y1;
    if (c - t / 2 <= lo + mm(doc, 1) || c + t / 2 >= hi - mm(doc, 1))
        return void(fail(a, "the wall at " + fmt(c) + " is not inside the room (it runs " + fmt(lo) + " to " + fmt(hi) + (axis == 0 ? " in x)" : " in y)")));
    const Loop newPart = clipLoop(outline, axis, newHigh ? c + t / 2 : c - t / 2, newHigh);
    const Loop keepPart = clipLoop(outline, axis, newHigh ? c - t / 2 : c + t / 2, !newHigh);
    // The wall's line across the room, its ends carried into the walls round it (to their location lines: a T).
    ON_2dPoint e0 = axis == 0 ? ON_2dPoint(c, y0) : ON_2dPoint(x0, c), e1 = axis == 0 ? ON_2dPoint(c, y1) : ON_2dPoint(x1, c);
    const ON_2dVector dir = axis == 0 ? ON_2dVector(0, 1) : ON_2dVector(1, 0);
    auto intoWall = [&](ON_2dPoint p, double sgn) {
        for (int k = 1; k <= 400; ++k) {
            const ON_2dPoint q = p + sgn * k * mm(doc, 5) * dir;
            for (const WallR& W : P.m.walls) {
                if (W.level != R->level || !insideLoop(W.plan(), q)) continue;
                const double den = dir * W.n;
                if (std::abs(den) < 1e-9) return q;
                const double s = ((W.a - p) * W.n) / den;  // p + s dir on W's location line
                return p + s * dir;
            }
        }
        return p;
    };
    e0 = intoWall(e0, -1), e1 = intoWall(e1, 1);
    // The room keeps the other part: its point moved into it before the wall comes.
    if (const Object* ro = doc.find(roomId)) {
        if (auto d = dataOf(*ro); d && !d->pts.empty() && keepPart.size() >= 3) {
            const ON_2dPoint k = pointInside(keepPart);
            d->pts[0] = ON_3dPoint(k.x, k.y, d->pts[0].z);
            std::unique_ptr<ON_Geometry> g(ro->geometry->Duplicate());
            setData(*g, *d);
            doc.replace(roomId, *g);
        }
    }
    Value wp = Value::object();
    wp.set("thickness", Value::number(t));
    wp.set("level", Value::string(R->level));
    const double z = R->z;
    const auto walls = addWalls(doc, {ON_3dPoint(e0.x, e0.y, z), ON_3dPoint(e1.x, e1.y, z)}, false, wp, &why);
    if (walls.empty()) return void(fail(a, "the wall could not be made: " + why));
    a.made.insert(a.made.end(), walls.begin(), walls.end());
    a.lines.push_back("wall " + idText(walls[0]) + " across " + nameOf(doc, roomId) + " at " + (axis == 0 ? "x " : "y ") + fmt(c) + ", " + fmt(t) + " thick");
    Value rp = Value::object();
    const std::string newName = args.get("name") ? args.str("name") : nameOf(doc, roomId) + " B";
    rp.set("name", Value::string(newName));
    if (args.get("use")) rp.set("use", *args.get("use"));
    const ON_2dPoint np = pointInside(newPart);
    const ObjectId newRoom = addRoomAt(doc, ON_3dPoint(np.x, np.y, z), rp, &why);
    if (!newRoom) return void(fail(a, "the new room could not be made: " + why));
    a.made.push_back(newRoom);
    update(doc);
    roomLines(doc, roomId, a);
    roomLines(doc, newRoom, a);
    if (const Value* dt = args.get("door_to")) {
        Value dargs = Value::object();
        Value between = Value::array();
        between.push(Value::number(double(newRoom)));
        between.push(*dt);
        dargs.set("between", between);
        if (const Value* w = args.get("door_width")) dargs.set("width", *w);
        opOpening(doc, dargs, a, Kind::Door);
        if (!a.ok()) return;
    }
}

// Card 37E: a wall's windows spaced evenly in one call: wall=, room= (with side=) or side= (every outside wall looking
// that way). mode=gaps (default): equal clear gaps between them and to the stretch's ends; mode=centres: their middles
// equally apart, each in the middle of its share. The stretch is the wall's outside run (per=wall, default) or each room's
// part of it (per=room); doors stay where they are and split the stretch. Widths, heights and sills are kept.
void opSpaceWindows(Document& doc, const Value& args, Answer& a)
{
    Plan2 P(doc);
    std::string why;
    const std::string side = sideWord(args.str("side"));
    if (args.get("side") && side.empty()) return void(fail(a, "side is N, S, E, W (or NE, SE, SW, NW)"));
    const std::string mode = lowerText(args.str("mode", "gaps"));
    if (mode != "gaps" && mode != "centres" && mode != "centers") return void(fail(a, "mode is gaps (equal clear gaps) or centres (equal spacing of the middles)"));
    const std::string by = lowerText(args.str("per", "wall"));
    if (by != "wall" && by != "room") return void(fail(a, "per is wall (the wall's whole outside run) or room (each room's part of it)"));
    std::optional<int> roomItem, onlyWall;
    if (const Value* r = args.get("room")) {
        const ObjectId id = resolve(doc, *r, &why);
        const int it = id ? P.itemOf(id) : -1;
        if (it < 0 || P.m.items[size_t(it)].d.kind != Kind::Room) return void(fail(a, id ? "object " + idText(id) + " is not a room" : "room: " + why));
        roomItem = it;
    }
    if (const Value* w = args.get("wall")) {
        const ObjectId id = resolve(doc, *w, &why);
        if (!id) return void(fail(a, "wall: " + why));
        onlyWall = P.wallIndexOf(id);
        if (*onlyWall < 0) return void(fail(a, "object " + idText(id) + " is not a wall"));
    }
    if (!onlyWall && !roomItem && side.empty()) return void(fail(a, "say where: wall=, room= (with side=), or side= (every outside wall looking that way)"));
    // The stretches: per wall, its outside-facing spans (wall= alone: any span with a window), joined unless by=room.
    struct Stretch {
        size_t wall;
        double s0, s1;
    };
    std::vector<Stretch> stretches;
    for (size_t wi = 0; wi < P.m.walls.size(); ++wi) {
        if (onlyWall && int(wi) != *onlyWall) continue;
        const WallR& W = P.m.walls[wi];
        std::vector<Stretch> mine;
        for (const Span& s : P.spans(wi)) {
            const bool leftOut = s.left == kOutside, rightOut = s.right == kOutside;
            const bool outside = leftOut != rightOut;
            if (!outside && !onlyWall) continue;
            if (outside) {
                const int inside = leftOut ? s.right : s.left;
                const ON_2dVector out = leftOut ? W.n : -W.n;
                if (roomItem && inside != *roomItem) continue;
                if (!side.empty() && compass8(out) != side) continue;
            } else if (s.left < 0 && s.right < 0) {
                continue;  // in another wall (a corner), no room either side
            }
            if (by == "wall" && !mine.empty() && std::abs(mine.back().s1 - s.s0) < mm(doc, 1)) mine.back().s1 = s.s1;
            else mine.push_back({wi, s.s0, s.s1});
        }
        stretches.insert(stretches.end(), mine.begin(), mine.end());
    }
    if (stretches.empty()) return void(fail(a, "no wall stretch there (windows are spaced on walls between a room and the outside, or on wall=)"));
    const auto before = objectNumbers(doc);
    const double margin = mm(doc, 1);
    int moved = 0, spaced = 0;
    for (const Stretch& st : stretches) {
        // Doors split the stretch; each part's windows are spaced in it.
        std::vector<std::pair<double, double>> parts{{st.s0, st.s1}};
        for (const OpeningR& o : P.m.openings) {
            if (!o.door || o.wall != int(st.wall) || o.along < st.s0 || o.along > st.s1) continue;
            std::vector<std::pair<double, double>> next;
            for (const auto& [x0, x1] : parts) {
                if (o.along < x0 || o.along > x1) {
                    next.push_back({x0, x1});
                    continue;
                }
                next.push_back({x0, o.along - o.w / 2});
                next.push_back({o.along + o.w / 2, x1});
            }
            parts = next;
        }
        for (const auto& [x0, x1] : parts) {
            std::vector<const OpeningR*> wins;
            for (const OpeningR& o : P.m.openings)
                if (!o.door && o.wall == int(st.wall) && o.along > x0 - margin && o.along < x1 + margin) wins.push_back(&o);
            if (wins.empty()) continue;
            std::sort(wins.begin(), wins.end(), [](const OpeningR* x, const OpeningR* y) { return x->along < y->along; });
            const double L = x1 - x0;
            double sumW = 0;
            for (const OpeningR* o : wins) sumW += o->w;
            const int n = int(wins.size());
            const double gap = (L - sumW) / (n + 1);
            if (gap < 0) return void(fail(a, std::to_string(n) + " windows " + fmt(sumW) + " wide together do not fit in the " + fmt(L) + " of wall " +
                                             idText(P.m.items[P.m.walls[st.wall].item].id) + " between " + fmt(x0) + " and " + fmt(x1)));
            double cursor = x0;
            for (int k = 0; k < n; ++k) {
                const OpeningR* o = wins[size_t(k)];
                double c;
                if (mode == "gaps") {
                    c = cursor + gap + o->w / 2;
                    cursor = c + o->w / 2;
                } else {
                    c = x0 + (k + 0.5) * L / n;
                }
                ++spaced;
                const ObjectId id = P.m.items[o->item].id;
                if (std::abs(c - o->along) <= mm(doc, 0.5)) continue;
                Value pp = Value::object();
                pp.set("along", Value::number(c));
                Report rep;
                if (!setParams(doc, id, pp, &why, &rep)) return void(fail(a, nameOf(doc, id) + ": " + why));
                ++moved;
                a.lines.push_back(nameOf(doc, id) + " along " + fmt(o->along) + " -> " + fmt(c));
            }
            a.lines.push_back("wall " + idText(P.m.items[P.m.walls[st.wall].item].id) + " from " + fmt(x0) + " to " + fmt(x1) + ": " + std::to_string(n) +
                              " window(s), " + (mode == "gaps" ? "clear gaps " + fmt(gap) : "middles " + fmt(L / n) + " apart"));
        }
    }
    if (spaced == 0) return void(fail(a, "no windows there to space (intent windows adds a row)"));
    a.lines.insert(a.lines.begin(), std::to_string(spaced) + " window(s) spaced evenly, " + std::to_string(moved) + " moved (widths, heights and sills kept):");
    if (by == "wall")
        for (const std::string& c : clashes(doc))
            if (c.find(" ends inside Window") != std::string::npos) {
                a.notes.push_back("a window now crosses the end of a wall joining this one (see the clash): per=room spaces each room's part of the wall on its own");
                break;
            }
    for (const auto& c : numberChanges(before, objectNumbers(doc))) a.changes.push_back(c);
}

void opSlab(Document& doc, const Value& args, Answer& a)
{
    Value p = paramsFrom(args, Kind::Slab, {"room", "mode", "loops"});
    std::string why;
    std::vector<ObjectId> made;
    std::vector<Value> rooms;
    if (const Value* r = args.get("room")) rooms.push_back(*r);
    if (const Value* rs = args.get("rooms"); rs && rs->isArray())
        for (const Value& r : rs->items) rooms.push_back(r);
    if (!rooms.empty()) {
        for (const Value& r : rooms) {
            const ObjectId room = resolve(doc, r, &why);
            if (!room) return void(fail(a, "room: " + why));
            Value q = p;
            q.set("room", Value::number(double(room)));
            const ObjectId id = create(doc, Kind::Slab, q, {}, &why);
            if (!id) return void(fail(a, why));
            made.push_back(id);
        }
    } else if (auto o = pointsOf(args.get("outline")); o && o->size() >= 3) {
        const ObjectId id = create(doc, Kind::Slab, p, *o, &why);
        if (!id) return void(fail(a, why));
        made.push_back(id);
    } else {
        // The whole floor: the outline round the level's walls.
        Model m = readModel(doc, false);
        detail::resolve(m);
        const LevelR* L = args.get("level") && args.get("level")->isString() ? findLevel(m, args.str("level")) : (m.levels.empty() ? nullptr : &m.levels.front());
        if (!L) return void(fail(a, args.get("level") ? "there is no level " + args.str("level") : "no levels: give outline= or room="));
        const auto outs = outerOutlines(wallPlans(m, L->key), m.tol);
        if (outs.empty()) return void(fail(a, "level " + L->name + " has no walls to take the outline from: give outline= or room="));
        if (!p.get("level")) p.set("level", Value::string(L->name));
        const ObjectId id = create(doc, Kind::Slab, p, at(outs.front(), L->elev), &why);
        if (!id) return void(fail(a, why));
        made.push_back(id);
        a.lines.push_back("outline: round the walls of " + L->name + " (" + std::to_string(outs.front().size()) + " corners)");
    }
    const double sq = 1e-6 / (mm(doc, 1) * mm(doc, 1));
    for (ObjectId id : made) {
        a.made.push_back(id);
        a.lines.push_back("slab " + idText(id) + ": area " + fmt(std::round(facts(doc, id, "area") * sq * 100) / 100) + " m2, thickness " +
                          fmt(facts(doc, id, "thickness")) + ", top at " + fmt(facts(doc, id, "top")) + ", holes " + fmt(facts(doc, id, "holes")) +
                          (facts(doc, id, "holes_left_out") > 0 ? ", holes left out (past its edge) " + fmt(facts(doc, id, "holes_left_out")) : ""));
    }
}

void opStair(Document& doc, const Value& args, Answer& a)
{
    Value p = paramsFrom(args, Kind::Stair, {"from_level", "to_level"});
    if (const Value* f = args.get("from")) p.set("from_level", *f);
    if (const Value* t = args.get("to")) p.set("to_level", *t);
    if (const Value* f = args.get("from_level")) p.set("from_level", *f);
    if (const Value* t = args.get("to_level")) p.set("to_level", *t);
    auto start = pointOf(args.get("at"));
    if (!start) return void(fail(a, "at=[x, y] is the first riser's left end"));
    std::optional<ON_3dPoint> toward = pointOf(args.get("toward"));
    if (!toward) {
        const ON_2dVector d = compassVector(args.str("direction"));
        if (d.IsZero()) return void(fail(a, "toward=[x, y] (a point the stair goes up towards) or direction=N, S, E or W"));
        const double L = mm(doc, 1000);
        toward = *start + ON_3dVector(L * d.x, L * d.y, 0);
    }
    // On the from level's floor.
    Model m = readModel(doc, false);
    resolveLevels(m);
    const Value* fl = p.get("from_level");
    const LevelR* L = fl && fl->isString() ? findLevel(m, fl->s) : (m.levels.empty() ? nullptr : &m.levels.front());
    if (L) start->z = toward->z = L->elev;
    std::string why;
    const ObjectId id = create(doc, Kind::Stair, p, {*start, *toward}, &why);
    if (!id) return void(fail(a, why));
    a.made.push_back(id);
    const double R = facts(doc, id, "riser"), G = facts(doc, id, "going"), run = facts(doc, id, "run");
    a.lines.push_back("stair " + idText(id) + ": " + fmt(facts(doc, id, "risers")) + " risers of " + fmt(R) + ", going " + fmt(G) + ", 2R+G " +
                      fmt(2 * R + G) + ", run " + fmt(run) + ", width " + fmt(facts(doc, id, "width")) + ", flights " + fmt(facts(doc, id, "flights")) +
                      ", slope " + fmt(G > 0 ? R / G : 0) + " (" + fmt(G > 0 ? std::atan(R / G) * 180 / ON_PI : 0) + " degrees)");
}

void opRoof(Document& doc, const Value& args, Answer& a)
{
    Value p = paramsFrom(args, Kind::Roof, {"walls"});
    std::string why;
    std::vector<ON_3dPoint> pts;
    if (const Value* w = args.get("walls"); w && w->isArray()) {
        Value keys = Value::array();
        for (const Value& r : w->items) {
            const ObjectId id = resolve(doc, r, &why);
            if (!id) return void(fail(a, "walls: " + why));
            keys.push(Value::number(double(id)));
        }
        p.set("walls", keys);
    } else if (auto o = pointsOf(args.get("outline")); o && o->size() >= 3) {
        pts = *o;
    } else {
        // The top level's walls (the highest level that has any).
        Model m = readModel(doc, false);
        detail::resolve(m);
        std::string top;
        double z = -1e300;
        for (const WallR& W : m.walls)
            if (W.z0 > z + m.tol) z = W.z0, top = W.level;
        if (top.empty()) return void(fail(a, "no walls: give walls=[ids] or outline=[[x, y], ...]"));
        Value keys = Value::array();
        for (const WallR& W : m.walls)
            if (W.level == top) keys.push(Value::number(double(m.items[W.item].id)));
        p.set("walls", keys);
        a.lines.push_back("on the " + std::to_string(keys.items.size()) + " walls of the top level");
    }
    const ObjectId id = create(doc, Kind::Roof, p, pts, &why);
    if (!id) return void(fail(a, why));
    a.made.push_back(id);
    const Object* o = doc.find(id);
    const auto d = o ? dataOf(*o) : std::nullopt;
    const double sq = 1e-6 / (mm(doc, 1) * mm(doc, 1));
    a.lines.push_back("roof " + idText(id) + ": " + (d ? d->params.str("type") : std::string("?")) + ", pitch " + fmt(d ? d->params.num("pitch", 0) : 0) +
                      " degrees, overhang " + fmt(d ? d->params.num("overhang", 0) : 0) + ", from " + fmt(facts(doc, id, "base")) + " up to " +
                      fmt(facts(doc, id, "ridge_height")) + ", plan area " + fmt(std::round(facts(doc, id, "plan_area") * sq * 100) / 100) + " m2");
}

// Each architecture object's numeric parameters and worked-out facts ("Wall 3 thickness", "Living area m2" ...).
std::map<std::string, std::string> objectNumbers(const Document& doc)
{
    std::map<std::string, std::string> out;
    const double sq = 1e-6 / (mm(doc, 1) * mm(doc, 1));
    for (const Object& o : doc.objects()) {
        const auto d = dataOf(o);
        if (!d) continue;
        const std::string who = nameOf(doc, o.id);
        auto put = [&](const std::string& k, const Value& v) {
            if (!v.isNumber() || k == "loops") return;
            if (k == "area" || k == "plan_area") out[who + " " + k + " m2"] = fmt(std::round(v.n * sq * 100) / 100);
            else out[who + " " + k] = fmt(v.n);
        };
        for (const auto& [k, v] : d->params.fields) put(k, v);
        for (const auto& [k, v] : d->facts.fields) put(k, v);
    }
    return out;
}

// Card 37E: each architecture object's word parameters (a roof's type, a wall's location ...), not names (set reports
// them itself) nor the lasting ids other objects are kept by: set reports the ones that changed, before -> after.
std::map<std::string, std::string> objectWords(const Document& doc)
{
    std::map<std::string, std::string> out;
    for (const Object& o : doc.objects()) {
        const auto d = dataOf(o);
        if (!d) continue;
        for (const auto& [k, v] : d->params.fields)
            if (v.isString() && k != "name" && v.s.size() < 24 && std::count(v.s.begin(), v.s.end(), '-') < 4) out[nameOf(doc, o.id) + " " + k] = v.s;
    }
    return out;
}

void opSet(Document& doc, const Value& args, Answer& a)
{
    std::vector<ObjectId> ids;
    std::string why;
    if (const Value* id = args.get("id")) {
        const ObjectId x = resolve(doc, *id, &why);
        if (!x) return void(fail(a, why));
        ids.push_back(x);
    }
    if (const Value* l = args.get("ids"); l && l->isArray())
        for (const Value& r : l->items) {
            const ObjectId x = resolve(doc, r, &why);
            if (!x) return void(fail(a, why));
            ids.push_back(x);
        }
    if (args.get("kind")) {
        const Kind k = kindFromName(args.str("kind"));
        if (k == Kind::None) return void(fail(a, "kind is level, grid, wall, door, window, room, slab, stair or roof"));
        for (const Object& o : doc.objects())
            if (kindOf(o) == k) ids.push_back(o.id);
    }
    if (ids.empty()) return void(fail(a, "give id= (or a name), ids=[...] or kind= (every object of that kind)"));
    const Value* params = args.get("params");
    if (!params || !params->isObject() || params->fields.empty())
        return void(fail(a, "params={...}: the parameters to change, e.g. {\"thickness\": 250} or {\"storey_height\": 3600}"));
    // Every architecture object's parameters and worked-out numbers before and after: one before -> after each, however
    // many objects were set one after another.
    const auto before = objectNumbers(doc);
    const auto wordsBefore = objectWords(doc);
    // Card 36A: a wall's place: start= / end= (its location line's ends) or offset= (square to itself, + to its left,
    // the left of start -> end). Its joined walls, doors and windows follow as with Move.
    Value rest = Value::object();
    std::optional<ON_3dPoint> newStart, newEnd;
    std::optional<double> offset;
    for (const auto& [k, v] : params->fields) {
        if (k == "start" || k == "end") {
            auto pt = pointOf(&v);
            if (!pt) return void(fail(a, k + " is a point [x, y]"));
            (k == "start" ? newStart : newEnd) = *pt;
        } else if (k == "offset") {
            if (!v.isNumber()) return void(fail(a, "offset is a number (square to the wall, + to its left)"));
            offset = v.n;
        } else {
            rest.set(k, v);
        }
    }
    if (newStart || newEnd || offset) {
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (!o || kindOf(*o) != Kind::Wall) return void(fail(a, "start, end and offset place walls; " + nameOf(doc, id) + " is not one (intent move moves anything)"));
            auto d = dataOf(*o);
            if (!d || d->pts.size() < 2) return void(fail(a, nameOf(doc, id) + " has no line"));
            Data nd = *d;
            if (offset) {
                ON_2dVector u(nd.pts[1].x - nd.pts[0].x, nd.pts[1].y - nd.pts[0].y);
                if (!u.Unitize()) return void(fail(a, nameOf(doc, id) + " has no length"));
                const ON_3dVector off(-u.y * *offset, u.x * *offset, 0);
                nd.pts[0] += off, nd.pts[1] += off;
            }
            if (newStart) nd.pts[0] = ON_3dPoint(newStart->x, newStart->y, nd.pts[0].z);
            if (newEnd) nd.pts[1] = ON_3dPoint(newEnd->x, newEnd->y, nd.pts[1].z);
            if (nd.pts[0].DistanceTo(nd.pts[1]) <= doc.absoluteTolerance()) return void(fail(a, nameOf(doc, id) + ": its start and end would meet"));
            nd.moved = true;
            std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
            setData(*g, nd);
            if (!doc.replace(id, *g)) return void(fail(a, nameOf(doc, id) + " could not be changed"));
            const Report r = update(doc);
            for (const auto& n : r.notes) a.notes.push_back(n);
        }
        if (rest.fields.empty()) {
            for (const auto& c : numberChanges(before, objectNumbers(doc))) a.changes.push_back(c);
            a.lines.push_back(std::to_string(ids.size()) + " wall(s) placed anew; the walls joined to them, their doors and windows and the rooms beside them followed.");
            return;
        }
        params = &rest;
    }
    // Card 37E: a window's sill changed with keep_head=true keeps its head (its top) where it was: its height takes the
    // difference. head= sets the top itself (the sill stays, the height follows).
    bool keepHead = args.get("keep_head") && args.get("keep_head")->isBool() && args.get("keep_head")->b;
    if (const Value* kh = params->get("keep_head"); kh && kh->isBool()) keepHead = kh->b;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !isArch(*o)) return void(fail(a, "object " + idText(id) + " is no architecture object (intent walls, room, door ... make them)"));
        Value patch = Value::object();
        for (const auto& [k, v] : params->fields)
            if (k != "keep_head" && k != "head") patch.set(k, v);
        const Value* head = params->get("head");
        if ((keepHead || head) && (kindOf(*o) == Kind::Window || kindOf(*o) == Kind::Door)) {
            const auto d = dataOf(*o);
            const double oldSill = d ? d->params.num("sill", 0) : 0, oldHeight = d ? d->params.num("height", 0) : 0;
            const double sill = patch.get("sill") && patch.get("sill")->isNumber() ? patch.get("sill")->n : oldSill;
            const double top = head && head->isNumber() ? head->n : oldSill + oldHeight;
            if (top - sill <= 0) return void(fail(a, nameOf(doc, id) + ": its head " + fmt(top) + " would be at or below its sill " + fmt(sill)));
            patch.set("height", Value::number(top - sill));
            a.lines.push_back(nameOf(doc, id) + ": head kept at " + fmt(top) + ", sill " + fmt(sill) + ", height " + fmt(oldHeight) + " -> " + fmt(top - sill));
        } else if (keepHead || head) {
            return void(fail(a, (head ? std::string("head") : std::string("keep_head")) + " is for windows and doors; " + nameOf(doc, id) + " is not one"));
        }
        if (patch.fields.empty()) continue;
        Report rep;
        if (!setParams(doc, id, patch, &why, &rep)) return void(fail(a, nameOf(doc, id) + ": " + why));
        for (const auto& c : rep.changes)
            if (c.find(" name: ") != std::string::npos) a.changes.push_back(c);
        for (const auto& n : rep.notes) a.notes.push_back(n);
    }
    for (const auto& c : numberChanges(before, objectNumbers(doc))) a.changes.push_back(c);
    const auto wordsAfter = objectWords(doc);
    for (const auto& [k, v] : wordsBefore)
        if (auto it = wordsAfter.find(k); it != wordsAfter.end() && it->second != v) a.changes.push_back(k + ": " + v + " -> " + it->second);
    a.lines.push_back(std::to_string(ids.size()) + " object(s) changed; what hangs on them followed.");
}

// ---- card 36A: moving and deleting objects ------------------------------------------------------------------------------
// A wall by where it is: between=[room, room] (the one they share most; "outside" for an outer wall), or room= side= (the
// room's wall looking that way, an outside one first). -1 with the answer's error.
int wallBy(Document& doc, Plan2& P, const Value& args, Answer& a)
{
    std::string why;
    auto roomRef = [&](const Value& v) -> std::optional<int> {
        if (v.isString() && lowerText(v.s) == "outside") return kOutside;
        const ObjectId id = resolve(doc, v, &why);
        const int it = id ? P.itemOf(id) : -1;
        if (it < 0 || P.m.items[size_t(it)].d.kind != Kind::Room) {
            fail(a, id ? "object " + idText(id) + " is not a room" : why);
            return std::nullopt;
        }
        return it;
    };
    std::map<size_t, double> shared;  // wall -> length
    if (const Value* b = args.get("between")) {
        if (!b->isArray() || b->items.size() != 2) return fail(a, "between is two rooms: [\"Living\", \"Study\"] (or \"outside\")"), -1;
        const auto A = roomRef(b->items[0]), B = roomRef(b->items[1]);
        if (!A || !B) return -1;
        for (size_t wi = 0; wi < P.m.walls.size(); ++wi)
            for (const Span& s : P.spans(wi))
                if ((s.left == *A && s.right == *B) || (s.left == *B && s.right == *A)) shared[wi] += s.s1 - s.s0;
        if (shared.empty())
            return fail(a, P.sideName(*A) + " and " + P.sideName(*B) + " share no wall (read_building include=[\"adjacency\"] shows which rooms do)"), -1;
    } else if (const Value* r = args.get("room")) {
        const auto R = roomRef(*r);
        if (!R) return -1;
        const std::string side = sideWord(args.str("side"));
        if (side.empty()) return fail(a, "room= needs side= (N, S, E, W, or NE ...): the room's wall looking that way"), -1;
        std::map<size_t, double> outside;
        for (size_t wi = 0; wi < P.m.walls.size(); ++wi) {
            const WallR& W = P.m.walls[wi];
            for (const Span& s : P.spans(wi)) {
                if (s.left != *R && s.right != *R) continue;
                const ON_2dVector out = s.left == *R ? -W.n : W.n;
                if (compass8(out) != side) continue;
                const int other = s.left == *R ? s.right : s.left;
                (other == kOutside ? outside : shared)[wi] += s.s1 - s.s0;
            }
        }
        if (!outside.empty()) shared = outside;
        if (shared.empty()) return fail(a, P.sideName(*R) + " has no wall on its " + side + " side"), -1;
    } else {
        return fail(a, "say which wall: id= (or wall=), between=[room, room], or room= with side="), -1;
    }
    size_t best = shared.begin()->first;
    for (const auto& [wi, len] : shared)
        if (len > shared[best]) best = wi;
    return int(best);
}

// Moves objects by v (as Move does: a wall's joined walls follow, its doors and windows stay in it, the rooms beside it
// change; a door or window slides along its wall), then brings everything up to date. Notes into the answer.
bool translate(Document& doc, const std::vector<ObjectId>& ids, const ON_3dVector& v, Answer& a)
{
    const ON_Xform xf = ON_Xform::TranslationTransformation(v);
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) return fail(a, "there is no object " + idText(id));
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        if (!g || !g->Transform(xf) || !doc.replace(id, *g, &xf)) return fail(a, nameOf(doc, id) + " could not be moved");
    }
    const Report r = update(doc);
    for (const auto& n : r.notes)
        if (std::find(a.notes.begin(), a.notes.end(), n) == a.notes.end()) a.notes.push_back(n);
    return true;
}

double roomArea(const Document& doc, ObjectId room) { return facts(doc, room, "area", 0); }

void opMove(Document& doc, const Value& args, Answer& a)
{
    std::string why;
    std::vector<ObjectId> ids;
    for (const char* k : {"id", "wall"})
        if (const Value* id = args.get(k)) {
            const ObjectId x = resolve(doc, *id, &why);
            if (!x) return void(fail(a, why));
            ids.push_back(x);
        }
    if (const Value* l = args.get("ids"); l && l->isArray())
        for (const Value& r : l->items) {
            const ObjectId x = resolve(doc, r, &why);
            if (!x) return void(fail(a, why));
            ids.push_back(x);
        }
    if (ids.empty()) {
        Plan2 P(doc);
        const int wi = wallBy(doc, P, args, a);
        if (wi < 0) return;
        ids.push_back(P.m.items[P.m.walls[size_t(wi)].item].id);
    }
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !isArch(*o)) return void(fail(a, "object " + idText(id) + " is no architecture object (Move moves plain ones)"));
    }
    const auto before = objectNumbers(doc);
    const bool oneWall = ids.size() == 1 && kindOf(*doc.find(ids[0])) == Kind::Wall;
    // A wall's line: its centre line's start and its normal (left of start -> end).
    ON_2dPoint c0;
    ON_2dVector n;
    double len = 0;
    if (oneWall) {
        Plan2 P(doc);
        const int wi = P.wallIndexOf(ids[0]);
        if (wi < 0) return void(fail(a, "wall " + idText(ids[0]) + " could not be read"));
        const WallR& W = P.m.walls[size_t(wi)];
        c0 = ON_2dPoint((W.aL.x + W.aR.x) / 2, (W.aL.y + W.aR.y) / 2);
        n = W.n;
        len = W.len;
    }
    std::string how;
    if (auto by = pointOf(args.get("by"))) {
        if (!translate(doc, ids, ON_3dVector(by->x, by->y, by->z), a)) return;
        how = "by (" + fmt(by->x) + ", " + fmt(by->y) + (std::abs(by->z) > 0 ? ", " + fmt(by->z) : std::string()) + ")";
    } else if (auto to = pointOf(args.get("through"))) {
        if (!oneWall) return void(fail(a, "through= moves one wall (square to itself, its centre line through the point); by=[dx, dy] moves anything"));
        const double d = (ON_2dPoint(to->x, to->y) - c0) * n;
        if (!translate(doc, ids, ON_3dVector(d * n.x, d * n.y, 0), a)) return;
        how = fmt(std::abs(d)) + " square to itself, its centre line through (" + fmt(to->x) + ", " + fmt(to->y) + ")";
    } else if (const Value* t = args.get("target"); t && t->isObject()) {
        // Square to itself until a room beside it has an area: the room's area changes by the wall's shared length for
        // each unit moved (a few steps when the plan is not plain rectangles).
        if (!oneWall) return void(fail(a, "target= moves one wall until a room beside it has an area: {\"room\": \"Living\", \"area\": 30}"));
        const Value* rr = t->get("room");
        const double want = t->num("area", -1);
        const ObjectId room = rr ? resolve(doc, *rr, &why) : 0;
        if (!room || kindOf(*doc.find(room)) != Kind::Room) return void(fail(a, "target: room= " + (why.empty() ? std::string("a room") : why)));
        if (want <= 0) return void(fail(a, "target: area= in m2, more than 0"));
        const double sq = mm(doc, 1) * mm(doc, 1) * 1e6;  // model units squared per m2
        const double goal = want * sq;
        double now = roomArea(doc, room);
        // Which side the room is on: a step to its left grows a room on its right.
        Plan2 P(doc);
        const int wi = P.wallIndexOf(ids[0]), ri = P.itemOf(room);
        double side = 0;
        for (const Span& s : P.spans(size_t(wi))) {
            if (s.left == ri) side -= s.s1 - s.s0;
            if (s.right == ri) side += s.s1 - s.s0;
        }
        if (side == 0) return void(fail(a, nameOf(doc, room) + " is not beside wall " + idText(ids[0]) + " (pick a wall of that room)"));
        double slope = side;  // area per unit moved along n
        double moved = 0;
        for (int k = 0; k < 4 && std::abs(now - goal) > 1e-4 * goal; ++k) {
            const double d = (goal - now) / slope;
            if (std::abs(d) > 2 * len + mm(doc, 50000)) return void(fail(a, "that area needs the wall moved " + fmt(std::abs(d)) + ": too far"));
            if (!translate(doc, ids, ON_3dVector(d * n.x, d * n.y, 0), a)) return;
            const double after = roomArea(doc, room);
            if (std::abs(d) > 1e-9 && std::abs(after - now) > 1e-9) slope = (after - now) / d;
            moved += d;
            now = after;
        }
        how = fmt(std::abs(moved)) + " square to itself (" + compass8(moved * n) + "), " + nameOf(doc, room) + " now " +
              fmt(std::round(now / sq * 100) / 100) + " m2";
        if (std::abs(now - goal) > 0.005 * goal) a.notes.push_back(nameOf(doc, room) + " came to " + fmt(std::round(now / sq * 100) / 100) + " m2, not " + fmt(want));
    } else {
        return void(fail(a, "say how: by=[dx, dy] (anything), through=[x, y] (one wall, square to itself) or target={\"room\": ..., \"area\": m2} (one wall)"));
    }
    std::string names;
    for (ObjectId id : ids) names += (names.empty() ? "" : ", ") + nameOf(doc, id);
    a.lines.push_back(names + " moved " + how + "; what is joined to or hangs on it followed.");
    for (const auto& c : numberChanges(before, objectNumbers(doc))) a.changes.push_back(c);
}

void opDelete(Document& doc, const Value& args, Answer& a)
{
    std::string why;
    std::vector<ObjectId> ids;
    if (const Value* id = args.get("id")) {
        const ObjectId x = resolve(doc, *id, &why);
        if (!x) return void(fail(a, why));
        ids.push_back(x);
    }
    if (const Value* l = args.get("ids"); l && l->isArray())
        for (const Value& r : l->items) {
            const ObjectId x = resolve(doc, r, &why);
            if (!x) return void(fail(a, why));
            ids.push_back(x);
        }
    if (args.get("between")) {
        Plan2 P(doc);
        const int wi = wallBy(doc, P, args, a);
        if (wi < 0) return;
        ids.push_back(P.m.items[P.m.walls[size_t(wi)].item].id);
    }
    if (args.get("kind")) {
        const Kind k = kindFromName(args.str("kind"));
        if (k == Kind::None) return void(fail(a, "kind is wall, door, window, room, slab, stair, roof, grid or level"));
        const std::string side = sideWord(args.str("side"));
        if (args.get("side") && side.empty()) return void(fail(a, "side is N, S, E, W (or NE, SE, SW, NW)"));
        ObjectId inRoom = 0;
        if (const Value* r = args.get("room")) {
            inRoom = resolve(doc, *r, &why);
            if (!inRoom) return void(fail(a, "room: " + why));
        }
        for (const Object& o : doc.objects()) {
            if (kindOf(o) != k) continue;
            const Info d = details(doc, o);
            if (!side.empty()) {
                // Doors and windows on the outside looking that way; walls with their outside that way.
                if (k == Kind::Door || k == Kind::Window) {
                    bool out = false;
                    if (const Info* c = d.get("connects"))
                        for (const Info& x : c->list) out = out || x.text == "outside";
                    const Info* f = d.get("facing");
                    if (!out || !f || sideWord(f->text) != side) continue;
                } else if (k != Kind::Wall) {
                    return void(fail(a, "side= picks doors, windows or walls"));
                }
            }
            if (inRoom) {
                bool in = false;
                if (const Info* c = d.get("connects"))
                    for (const Info& x : c->list) in = in || lowerText(x.text) == lowerText(nameOf(doc, inRoom));
                if (!in) continue;
            }
            ids.push_back(o.id);
        }
        if (k == Kind::Wall && !side.empty()) {
            // Walls by side: the outer walls looking that way.
            ids.erase(std::remove_if(ids.begin(), ids.end(),
                                     [&](ObjectId id) {
                                         const Object* o = doc.find(id);
                                         if (!o || kindOf(*o) != Kind::Wall) return false;
                                         Plan2 P(doc);
                                         const int wi = P.wallIndexOf(id);
                                         if (wi < 0) return true;
                                         const WallR& W = P.m.walls[size_t(wi)];
                                         for (const Span& s : P.spans(size_t(wi))) {
                                             if (s.left == kOutside && s.right != kOutside && compass8(W.n) == side) return false;
                                             if (s.right == kOutside && s.left != kOutside && compass8(-W.n) == side) return false;
                                         }
                                         return true;
                                     }),
                      ids.end());
        }
    }
    if (!args.get("id") && !args.get("ids") && !args.get("between") && !args.get("kind"))
        return void(fail(a, "say what: id= (or a name), ids=[...], between=[room, room] (the wall they share), or kind= (with side= or room=)"));
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    if (ids.empty()) return void(fail(a, "nothing meets that (no object to delete)"));
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !isArch(*o)) return void(fail(a, "object " + idText(id) + " is no architecture object (Delete deletes plain ones)"));
    }
    // A level with objects on it that are not deleted too is refused (they would lose their floor).
    {
        Model m = readModel(doc, false);
        resolveLevels(m);
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (kindOf(*o) != Kind::Level) continue;
            const std::string k = key(o->uuid);
            int on = 0;
            for (const Item& it : m.items) {
                if (std::find(ids.begin(), ids.end(), it.id) != ids.end()) continue;
                for (const char* p : {"level", "from_level", "to_level"})
                    if (str(it.d, p) == k) {
                        ++on;
                        break;
                    }
            }
            if (on) return void(fail(a, nameOf(doc, id) + " holds " + std::to_string(on) + " objects (walls, rooms, stairs ...): delete them with it (ids=[...]) or keep the level"));
        }
    }
    // Slabs following a deleted room go with it.
    std::vector<ObjectId> with;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (kindOf(*o) != Kind::Room) continue;
        const std::string k = key(o->uuid);
        for (const Object& s : doc.objects())
            if (kindOf(s) == Kind::Slab)
                if (auto d = dataOf(s); d && str(*d, "room") == k && str(*d, "mode", "outline") == "room" &&
                                        std::find(ids.begin(), ids.end(), s.id) == ids.end() && std::find(with.begin(), with.end(), s.id) == with.end())
                    with.push_back(s.id);
    }
    const auto before = objectNumbers(doc);
    std::vector<std::string> said;
    for (ObjectId id : ids) {
        std::string what = nameOf(doc, id);
        const Object* o = doc.find(id);
        if (kindOf(*o) == Kind::Wall) {
            const Info d = details(doc, *o);
            if (const Info* r = d.get("rooms")) {
                const Info *l = r->get("left"), *rt = r->get("right");
                if (l && rt) what += " (between " + l->text + " | " + rt->text + ")";
            }
        } else if (kindOf(*o) == Kind::Door || kindOf(*o) == Kind::Window) {
            const Info d = details(doc, *o);
            std::string c;
            if (const Info* x = d.get("connects"))
                for (const Info& t : x->list) c += (c.empty() ? "" : " | ") + t.text;
            if (!c.empty()) what += " (" + c + ")";
        }
        said.push_back(what);
    }
    for (ObjectId id : with) said.push_back(nameOf(doc, id) + " (the slab of a room deleted)");
    for (ObjectId id : ids) doc.remove(id);
    for (ObjectId id : with) doc.remove(id);
    const Report r = update(doc);
    a.lines.push_back(std::to_string(said.size()) + " deleted:");
    for (const auto& w : said) a.lines.push_back("  " + w);
    for (const auto& n : r.notes) a.notes.push_back(n);
    if (!r.removed.empty()) a.lines.push_back(std::to_string(r.removed.size()) + " more taken out with them (doors and windows of a deleted wall, rooms merged): see the notes");
    for (const auto& c : numberChanges(before, objectNumbers(doc)))
        if (c.size() < 7 || c.compare(c.size() - 7, 7, " -> gone") != 0) a.changes.push_back(c);
}

// ---- batch naming -----------------------------------------------------------------------------------------------------
std::string pad2(int n) { return n < 10 ? "0" + std::to_string(n) : std::to_string(n); }
std::string letters(int n)
{
    std::string s;
    int k = n - 1;
    do {
        s.insert(s.begin(), char('A' + k % 26));
        k = k / 26 - 1;
    } while (k >= 0);
    return s;
}

void opNameMany(Document& doc, const Value& args, Answer& a)
{
    std::string why;
    std::vector<ObjectId> ids;
    if (const Value* l = args.get("ids"); l && l->isArray())
        for (const Value& r : l->items) {
            const ObjectId x = resolve(doc, r, &why);
            if (!x) return void(fail(a, why));
            ids.push_back(x);
        }
    const std::string kind = lowerText(args.str("kind"));
    const std::string has = lowerText(args.str("name_has"));
    if (ids.empty()) {
        if (kind.empty() && has.empty()) return void(fail(a, "say which: ids=[...], kind= (room, wall, door, window, level, slab, stair, roof, solid) or name_has="));
        const Kind k = kindFromName(kind);
        if (!kind.empty() && k == Kind::None && kind != "solid" && kind != "any") return void(fail(a, "kind is room, wall, door, window, level, grid, slab, stair, roof, solid or any"));
        for (const Object& o : doc.objects()) {
            if (!o.geometry || !ON_UuidIsNil(o.space)) continue;
            if (!kind.empty() && kind != "any") {
                if (kind == "solid") {
                    if (isArch(o) || !(ON_Brep::Cast(o.geometry.get()) || ON_Extrusion::Cast(o.geometry.get()) || ON_Mesh::Cast(o.geometry.get()))) continue;
                } else if (kindOf(o) != k) {
                    continue;
                }
            }
            if (!has.empty() && lowerText(o.name).find(has) == std::string::npos) continue;
            ids.push_back(o.id);
        }
    }
    if (ids.empty()) return void(fail(a, "no objects meet that"));
    std::string rule = args.str("rule");
    if (rule.empty()) rule = kind == "room" || kind.empty() ? "Room {n}" : "{Kind} {n}";
    const std::string order = lowerText(args.str("order", "rows"));
    const bool perLevel = args.flag("per_level", false);
    const int start = int(args.num("start", 1));
    // Each one's middle, level and the rest.
    Model m = readModel(doc, false);
    detail::resolve(m);
    struct Row {
        ObjectId id;
        ON_3dPoint c;
        double h = 0, w = 0, area = 0;
        int level = 0;
        std::string levelName, use, kind, old;
    };
    std::vector<Row> rows;
    ON_BoundingBox all;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        Row r;
        r.id = id;
        r.old = o->name;
        ON_BoundingBox b = objectBox(doc, *o);
        r.kind = kindNameOf(*o);
        if (r.kind.empty()) r.kind = "object";
        const auto d = dataOf(*o);
        if (d && d->kind == Kind::Room) {
            for (const auto& [rid, outline] : roomOutlines(doc))
                if (rid == id) {
                    b = ON_BoundingBox();
                    for (const auto& q : outline) b.Set(q, b.IsValid());
                }
            r.area = d->facts.num("area", 0);
            r.use = d->params.str("use");
        }
        if (!b.IsValid()) continue;
        r.c = b.Center();
        r.h = b.m_max.y - b.m_min.y;
        r.w = b.m_max.x - b.m_min.x;
        if (r.area <= 0) r.area = r.w * r.h;
        // Its level: its own, else the one at its bottom.
        const LevelR* L = nullptr;
        if (d) {
            const std::string lk = d->params.str("level", d->params.str("from_level"));
            if (!lk.empty()) L = levelByKey(m, lk);
            if (d->kind == Kind::Level) L = levelByKey(m, key(o->uuid));
        }
        if (!L) L = levelAtHeight(m, b.m_min.z);
        if (L) {
            for (size_t i = 0; i < m.levels.size(); ++i)
                if (&m.levels[i] == L) r.level = int(i) + 1;
            r.levelName = L->name;
        } else {
            r.level = 1;
            r.levelName = "Level 1";
        }
        all.Union(b);
        rows.push_back(r);
    }
    if (rows.empty()) return void(fail(a, "none of them has a size to place it by"));
    // Order: rows north to south, west to east (default), columns, along x / y, by level, area or id.
    std::vector<double> hs;
    for (const Row& r : rows) hs.push_back(r.h);
    std::sort(hs.begin(), hs.end());
    const double rowTol = std::max(hs[hs.size() / 2] / 2, mm(doc, 10));
    std::vector<double> ws;
    for (const Row& r : rows) ws.push_back(r.w);
    std::sort(ws.begin(), ws.end());
    const double colTol = std::max(ws[ws.size() / 2] / 2, mm(doc, 10));
    auto band = [](double v, double tol) { return std::floor(v / tol + 0.5); };
    std::function<bool(const Row&, const Row&)> less;
    if (order == "rows") less = [&](const Row& x, const Row& y) {
        const double bx = band(-x.c.y, rowTol), by = band(-y.c.y, rowTol);
        return bx != by ? bx < by : x.c.x < y.c.x;
    };
    else if (order == "columns") less = [&](const Row& x, const Row& y) {
        const double bx = band(x.c.x, colTol), by = band(y.c.x, colTol);
        return bx != by ? bx < by : x.c.y > y.c.y;
    };
    else if (order == "x") less = [](const Row& x, const Row& y) { return x.c.x < y.c.x; };
    else if (order == "-x") less = [](const Row& x, const Row& y) { return x.c.x > y.c.x; };
    else if (order == "y") less = [](const Row& x, const Row& y) { return x.c.y < y.c.y; };
    else if (order == "-y") less = [](const Row& x, const Row& y) { return x.c.y > y.c.y; };
    else if (order == "area") less = [](const Row& x, const Row& y) { return x.area < y.area; };
    else if (order == "-area") less = [](const Row& x, const Row& y) { return x.area > y.area; };
    else if (order == "id") less = [](const Row& x, const Row& y) { return x.id < y.id; };
    else if (order == "level") less = [&](const Row& x, const Row& y) {
        if (x.level != y.level) return x.level < y.level;
        const double bx = band(-x.c.y, rowTol), by = band(-y.c.y, rowTol);
        return bx != by ? bx < by : x.c.x < y.c.x;
    };
    else return void(fail(a, "order is rows (north to south, west to east), columns, x, -x, y, -y, level, area, -area or id"));
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& x, const Row& y) {
        if (perLevel && x.level != y.level) return x.level < y.level;
        return less(x, y);
    });
    const ON_3dPoint mid = all.Center();
    std::map<int, int> counter;
    std::set<std::string> seen;
    std::vector<std::pair<ObjectId, std::string>> names;
    for (const Row& r : rows) {
        const int n = start + counter[perLevel ? r.level : 0]++;
        std::string kindCap = r.kind;
        if (!kindCap.empty()) kindCap[0] = char(std::toupper(static_cast<unsigned char>(kindCap[0])));
        const ON_2dVector off(r.c.x - mid.x, r.c.y - mid.y);
        const std::string side = off.Length() < mm(doc, 1) ? "C" : compass4(off);
        std::string out;
        for (size_t i = 0; i < rule.size(); ++i) {
            if (rule[i] != '{') {
                out += rule[i];
                continue;
            }
            const size_t e = rule.find('}', i);
            if (e == std::string::npos) return void(fail(a, "rule: a { without its }"));
            const std::string k = rule.substr(i + 1, e - i - 1);
            if (k == "n") out += std::to_string(n);
            else if (k == "nn") out += pad2(n);
            else if (k == "letter") out += letters(n);
            else if (k == "level") out += std::to_string(r.level);
            else if (k == "level_name") out += r.levelName;
            else if (k == "level_n") out += std::to_string(r.level * 100 + n);  // 101, 102 ... 201
            else if (k == "side") out += side;
            else if (k == "use") out += r.use;
            else if (k == "kind") out += r.kind;
            else if (k == "Kind") out += kindCap;
            else if (k == "old") out += r.old;
            else return void(fail(a, "rule: {" + k + "} is not known ({n}, {nn}, {letter}, {level}, {level_name}, {level_n}, {side}, {use}, {kind}, {Kind}, {old})"));
            i = e;
        }
        if (seen.count(lowerText(out))) a.notes.push_back("\"" + out + "\" is given twice (add {n} or per_level=false)");
        seen.insert(lowerText(out));
        names.push_back({r.id, out});
    }
    // Levels must keep unique names: refused before anything is renamed.
    for (const auto& [id, nm] : names) {
        const Object* o = doc.find(id);
        if (kindOf(*o) != Kind::Level) continue;
        for (const Object& x : doc.objects())
            if (kindOf(x) == Kind::Level && x.id != id && lowerText(x.name) == lowerText(nm) &&
                std::none_of(names.begin(), names.end(), [&](const auto& p) { return p.first == x.id; }))
                return void(fail(a, "there is a level named " + nm + " already"));
    }
    for (const auto& [id, nm] : names) {
        const std::string old = doc.find(id)->name;
        doc.setObjectName(id, nm);
        a.lines.push_back("id " + idText(id) + ": " + (old.empty() ? std::string("(no name)") : old) + " -> " + nm);
    }
    a.lines.insert(a.lines.begin(), std::to_string(names.size()) + " named by \"" + rule + "\", in order " + order + (perLevel ? " per level" : "") + ":");
}

void opLayout(Document& doc, const Value& args, Answer& a)
{
    std::string why;
    if (args.get("storeys")) {
        // Card 36A: one programme a storey, the stairs at the same place.
        if (args.get("rooms")) return void(fail(a, "give rooms= in each storey (storeys=[{\"rooms\": [...]}, ...]), not beside storeys"));
        layout::StoreysResult r = layout::buildStoreys(doc, args);
        if (!r.error.empty()) return void(fail(a, r.error));
        a.lines = r.lines;
        a.notes = r.notes;
        a.made = r.made;
        int met = 0;
        std::vector<std::string> lines;
        for (const layout::Requirement& q : r.requirements) {
            if (q.met) ++met;
            lines.push_back(std::string(q.met ? "  met: " : "  NOT met: ") + q.what + " (" + q.measured + ")");
        }
        a.lines.push_back("programmes checked on what was built (read_building's semantics, stairs joining the storeys): " + std::to_string(met) + " of " +
                          std::to_string(r.requirements.size()) + " met");
        a.lines.insert(a.lines.end(), lines.begin(), lines.end());
        return;
    }
    const layout::Programme p = layout::programmeOf(args, mm(doc, 1), why);
    if (!why.empty()) return void(fail(a, why));
    const layout::Arrangement ar = layout::arrange(p, mm(doc, 1));
    if (!ar.error.empty()) return void(fail(a, ar.error));
    for (const auto& l : layout::describe(ar, mm(doc, 1))) a.lines.push_back(l);
    for (const auto& n : ar.notes) a.notes.push_back(n);
    const auto ids = layout::build(doc, p, ar, why);
    if (!why.empty()) return void(fail(a, why));
    for (const auto& [n, id] : ids) a.made.push_back(id);
    int met = 0, all = 0;
    std::vector<std::string> lines;
    for (const layout::Requirement& r : layout::check(doc, p)) {
        ++all;
        if (r.met) ++met;
        lines.push_back(std::string(r.met ? "  met: " : "  NOT met: ") + r.what + " (" + r.measured + ")");
    }
    a.lines.push_back("programme checked on what was built (read_building's semantics): " + std::to_string(met) + " of " + std::to_string(all) + " met");
    a.lines.insert(a.lines.end(), lines.begin(), lines.end());
}

const std::vector<std::pair<std::string, Op>>& table()
{
    static const std::vector<std::pair<std::string, Op>> t = {
        {"levels", opLevels}, {"walls", opWalls},   {"room", opRoom}, {"door", opDoor}, {"window", opWindow},       {"windows", opWindows},
        {"slab", opSlab},     {"stair", opStair},   {"roof", opRoof}, {"set", opSet},   {"move", opMove},          {"delete", opDelete},
        {"name_many", opNameMany}, {"layout", opLayout}, {"space_windows", opSpaceWindows}, {"split_room", opSplitRoom},
        {"openings", [](Document& d, const Value& args, Answer& a) { dn::place::say::run(d, args, a); }},  // card 50D: doors and windows as said
        {"mass", [](Document& d, const Value& args, Answer& a) { massOp(d, args, a); }},  // card 59E-2: curved masses as said
    };
    return t;
}

}  // namespace

const std::vector<std::string>& opNames()
{
    static const std::vector<std::string> n = [] {
        std::vector<std::string> v;
        for (const auto& [k, f] : table()) v.push_back(k);
        return v;
    }();
    return n;
}

// Card 37E: one shape for parameters in every op. A making op (door, window, walls ...) also takes them as params={...}
// (the arguments beside it win); set also takes them beside id= (width=, sill= ... go into params).
static Value normalArgs(const std::string& op, const Value& args)
{
    Value out = args;
    const Value* p = args.get("params");
    if (op == "set") {
        Value params = p && p->isObject() ? *p : Value::object();
        Value rest = Value::object();
        for (const auto& [k, v] : args.fields) {
            if (k == "id" || k == "ids" || k == "kind" || k == "params" || k == "keep_head") rest.set(k, v);
            else if (!params.get(k)) params.set(k, v);
        }
        if (!params.fields.empty()) rest.set("params", params);
        return rest;
    }
    if (p && p->isObject()) {
        Value rest = Value::object();
        for (const auto& [k, v] : args.fields)
            if (k != "params") rest.set(k, v);
        for (const auto& [k, v] : p->fields)
            if (!rest.get(k)) rest.set(k, v);
        return rest;
    }
    return out;
}

Answer run(Document& doc, const std::string& op, const json::Value& args)
{
    Answer a;
    const Op* f = nullptr;
    for (const auto& [k, fn] : table())
        if (k == op) f = &fn;
    if (!f) {
        a.error = "no architecture op " + op;
        return a;
    }
    const auto before = buildingNumbers(doc);
    const std::vector<std::string> clashesBefore = clashes(doc);
    (*f)(doc, normalArgs(op, args.isObject() ? args : Value::object()), a);
    if (!a.ok()) return a;
    update(doc);
    refreshRoomVolumes(doc);
    // Card 37E: the clashes this op brought (a moved wall ending in a window, a longer stair running into a wall).
    {
        const std::vector<std::string> now = clashes(doc);
        int old = 0;
        for (const std::string& c : now) {
            if (std::find(clashesBefore.begin(), clashesBefore.end(), c) == clashesBefore.end()) a.notes.push_back("clash: " + c);
            else ++old;
        }
        if (old > 0) a.notes.push_back(std::to_string(old) + " clash(es) from before are still there (check checks=[\"building\"] lists them)");
    }
    // The building's numbers that moved; many new ones (a whole plan made) are counted rather than listed.
    std::vector<std::string> moved, fresh;
    for (const auto& c : numberChanges(before, buildingNumbers(doc)))
        (c.size() > 6 && c.compare(c.size() - 6, 6, " (new)") == 0 ? fresh : moved).push_back(c);
    if (fresh.size() > 10) fresh = {std::to_string(fresh.size()) + " new readings (each room's area, depth from outside and daylight, the facades' wwr): read_building lists them"};
    for (const auto* list : {&moved, &fresh})
        for (const auto& c : *list)
            if (std::find(a.changes.begin(), a.changes.end(), c) == a.changes.end()) a.changes.push_back(c);
    return a;
}

}  // namespace dn::arch::intent
