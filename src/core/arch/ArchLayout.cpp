// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35B (docs/commands/arch_objects_semantics.md): intent layout (core/arch/ArchLayout.h).
#include "core/arch/ArchLayout.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ArchObjectModel.h"

namespace dn::arch::layout {

namespace {

using json::Value;

std::string lowerText(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmt(double v)
{
    if (std::abs(v - std::round(v)) < 1e-6) return std::to_string(static_cast<long long>(std::llround(v)));
    char b[64];
    std::snprintf(b, sizeof b, "%.2f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string sideWord(std::string s)
{
    s = lowerText(s);
    if (s == "n" || s == "north") return "N";
    if (s == "s" || s == "south") return "S";
    if (s == "e" || s == "east") return "E";
    if (s == "w" || s == "west") return "W";
    return {};
}

std::vector<std::string> names(const Value* v)
{
    std::vector<std::string> out;
    if (!v) return out;
    if (v->isString()) out.push_back(v->s);
    if (v->isArray())
        for (const Value& x : v->items)
            if (x.isString()) out.push_back(x.s);
    return out;
}

int indexOf(const Programme& p, const std::string& name)
{
    for (size_t i = 0; i < p.rooms.size(); ++i)
        if (lowerText(p.rooms[i].name) == lowerText(name)) return int(i);
    return -1;
}

bool wants(const RoomReq& r, const std::vector<std::string> RoomReq::*list, const std::string& other)
{
    for (const auto& n : r.*list)
        if (lowerText(n) == lowerText(other)) return true;
    return false;
}

// Either asks for the other (adjacent or connect).
bool tied(const Programme& p, int a, int b)
{
    const RoomReq &A = p.rooms[size_t(a)], &B = p.rooms[size_t(b)];
    return wants(A, &RoomReq::adjacent, B.name) || wants(B, &RoomReq::adjacent, A.name) || wants(A, &RoomReq::connect, B.name) ||
           wants(B, &RoomReq::connect, A.name);
}
bool mustConnect(const Programme& p, int a, int b)
{
    const RoomReq &A = p.rooms[size_t(a)], &B = p.rooms[size_t(b)];
    return wants(A, &RoomReq::connect, B.name) || wants(B, &RoomReq::connect, A.name);
}

}  // namespace

Programme programmeOf(const Value& args, double mm, std::string& why)
{
    Programme p;
    why.clear();
    const Value* rs = args.get("rooms");
    if (!rs || !rs->isArray() || rs->items.empty()) {
        why = "rooms=[{\"name\": \"Living\", \"area\": 25, \"adjacent\": [\"Kitchen\"], \"connect\": [\"Hall\"], \"orientation\": \"S\"}, ...]: the programme";
        return p;
    }
    for (const Value& r : rs->items) {
        if (!r.isObject() || r.str("name").empty()) {
            why = "each room is {\"name\": ..., \"area\": m2, ...}";
            return p;
        }
        for (const auto& [k, v] : r.fields) {
            static const std::set<std::string> known = {"name", "area", "max_area", "use", "adjacent", "connect", "orientation", "corridor", "width", "stair"};
            if (!known.count(k)) {
                why = "room " + r.str("name") + ": " + k + " is not known (name, area, max_area, use, adjacent, connect, orientation, corridor, width, stair)";
                return p;
            }
        }
        RoomReq q;
        q.name = r.str("name");
        q.use = r.str("use");
        q.area = r.num("area", 0);
        q.maxArea = r.num("max_area", 0);
        q.adjacent = names(r.get("adjacent"));
        q.connect = names(r.get("connect"));
        q.orientation = sideWord(r.str("orientation"));
        if (r.get("orientation") && q.orientation.empty()) {
            why = "room " + q.name + ": orientation is N, S, E or W";
            return p;
        }
        q.corridor = r.flag("corridor", lowerText(q.use) == "corridor" || lowerText(q.name).find("corridor") != std::string::npos);
        q.width = r.num("width", 0);
        q.stair = r.flag("stair", false);
        if (q.area < 0 || q.width < 0) {
            why = "room " + q.name + ": area and width are 0 or more";
            return p;
        }
        if (indexOf(p, q.name) >= 0) {
            why = "two rooms are named " + q.name;
            return p;
        }
        p.rooms.push_back(q);
    }
    int corridors = 0;
    for (const RoomReq& q : p.rooms) {
        if (q.corridor) ++corridors;
        for (const auto* list : {&q.adjacent, &q.connect})
            for (const auto& n : *list)
                if (lowerText(n) != "outside" && indexOf(p, n) < 0) {
                    why = "room " + q.name + " names " + n + ", which is not in the programme";
                    return p;
                }
    }
    if (corridors > 1) {
        why = "one corridor at most (the spine the rooms open onto)";
        return p;
    }
    // Card 36A: the plan's shape.
    p.shape = lowerText(args.str("plan", "bar"));
    if (p.shape == "l") p.shape = "L";
    if (p.shape != "bar" && p.shape != "L" && p.shape != "courtyard") {
        why = "plan is bar (default), L or courtyard";
        return p;
    }
    p.wing = args.num("wing", 0);
    if (p.wing < 0) {
        why = "wing (a wing's outer depth) is more than 0";
        return p;
    }
    if (p.shape != "bar" && corridors) {
        why = "plan " + p.shape + " places the rooms in a chain round its wings, each opening into the next: no corridor (use plan=bar for a corridor plan)";
        return p;
    }
    if (p.shape != "bar" && p.rooms.size() < 2) {
        why = "plan " + p.shape + " needs two rooms or more";
        return p;
    }
    if (const Value* o = args.get("origin"); o && o->isArray() && o->items.size() >= 2) p.origin = ON_2dPoint(o->items[0].n, o->items[1].n);
    if (const Value* s = args.get("size"); s && s->isArray() && s->items.size() >= 2) {
        p.length = s->items[0].n;
        p.depth = s->items[1].n;
        if (p.length <= 0 || p.depth <= 0) {
            why = "size=[x, y] is the footprint's outer size, both more than 0";
            return p;
        }
    }
    p.wallThickness = args.num("wall_thickness", 200 * mm);
    p.innerThickness = args.num("inner_thickness", p.wallThickness);
    p.storey = args.num("storey_height", 3000 * mm);
    p.doorWidth = args.num("door_width", 900 * mm);
    p.doorHeight = args.num("door_height", 2100 * mm);
    p.exitWidth = args.num("exit_width", 1200 * mm);
    p.exits = int(args.num("exits", -1));
    p.entrance = args.str("entrance");
    p.level = args.str("level");
    p.volumes = args.flag("volumes", false);
    if (const Value* w = args.get("windows")) {
        p.windows = !w->isBool() || w->b;
        if (w->isObject()) {
            p.windowWidth = w->num("width", 0);
            p.windowHeight = w->num("height", 0);
            p.windowSill = w->num("sill", 0);
        }
    }
    if (p.windowWidth <= 0) p.windowWidth = 1200 * mm;
    if (p.windowHeight <= 0) p.windowHeight = 1500 * mm;
    if (p.windowSill <= 0) p.windowSill = 900 * mm;
    if (p.wallThickness <= 0 || p.innerThickness <= 0 || p.storey <= 0 || p.doorWidth <= 0 || p.doorHeight <= 0 || p.exitWidth <= 0) {
        why = "wall_thickness, inner_thickness, storey_height, door_width, door_height and exit_width are more than 0";
        return p;
    }
    if (!p.entrance.empty() && indexOf(p, p.entrance) < 0) {
        why = "entrance " + p.entrance + " is not in the programme";
        return p;
    }
    return p;
}

// ---- card 36A: L and courtyard plans ------------------------------------------------------------------------------------
// The rooms in a chain round the wings (in the programme's order, the entrance first), each with a door into the next and
// the entrance with the door out. A wing's clear strip runs between the outer wall and the inner one (the re-entrant
// walls of the L, the court's walls); the rooms share the chain's length by their areas; a partition never falls in a
// corner square (it moves to the corner's edge, the corner going with one of the rooms).
namespace {

struct Leg {
    // Clear strip: along `dir` from `from`, `len` long; cut walls run across it from `c0` to `c1` (offsets across, on
    // the walls' centre lines); its mid-line at `mid` across; its outer wall's centre line at `outer` across, the inner
    // one's at `inner` (no inner wall: NaN). Cuts are allowed for positions in [lo, hi] along it.
    ON_2dPoint from;
    ON_2dVector dir, across;
    double len = 0, c0 = 0, c1 = 0, mid = 0, outer = 0, inner = 0, lo = 0, hi = 0;
    std::string outSide, inSide;
};

}  // namespace

static Arrangement arrangeChain(const Programme& p, double mm)
{
    Arrangement a;
    a.shape = p.shape;
    const double t = p.wallThickness, ti = p.innerThickness;
    const double m2 = 1e6 * mm * mm;
    const bool court = p.shape == "courtyard";
    const size_t n = p.rooms.size();
    double sumArea = 0;
    int withArea = 0;
    for (const RoomReq& r : p.rooms)
        if (r.area > 0) sumArea += r.area, ++withArea;
    const double meanArea = withArea ? sumArea / withArea : 12;
    auto areaOf = [&](size_t i) { return (p.rooms[i].area > 0 ? p.rooms[i].area : meanArea) * m2; };
    double total = 0;
    for (size_t i = 0; i < n; ++i) total += areaOf(i);
    // The wing's depth: given, or about the rooms' mean side (at least 3000 mm clear).
    double d = p.wing;
    if (d <= 0) d = std::max(3000 * mm, std::round(0.8 * std::sqrt(total / double(n)) / (100 * mm)) * 100 * mm) + 2 * t;  // corners stay small
    const double clearD = d - 2 * t;
    double X = p.length, Y = p.depth;
    if (X <= 0 || Y <= 0) {
        // Square arms long enough for the areas (chain length = area / clear depth, plus the partitions).
        const double chain = 1.1 * total / clearD + double(n) * ti;  // a tenth to spare: corner squares go whole to one room
        const double side = court ? (chain / 4 + d) : (chain + d + 2 * t) / 2;
        X = Y = std::ceil(side / (100 * mm)) * 100 * mm;
    }
    if (X < 2 * d + (court ? 2000 * mm : 1000 * mm) || Y < 2 * d + (court ? 2000 * mm : 1000 * mm)) {
        a.error = "the footprint " + fmt(X) + " x " + fmt(Y) + " is too small for wings " + fmt(d) + " deep" + (court ? " round a court" : "");
        return a;
    }
    a.origin = p.origin;
    a.length = X;
    a.depth = Y;
    const ON_2dPoint o = p.origin;
    auto P = [&](double x, double y) { return ON_2dPoint(o.x + x, o.y + y); };
    std::vector<Leg> legs;
    if (!court) {
        // L: the south wing along x (east end first), then the west wing up y; the south-west corner square goes with the
        // south wing.
        a.rings.push_back({P(0, 0), P(X, 0), P(X, d), P(d, d), P(d, Y), P(0, Y)});
        Leg s;
        s.from = P(X - t, 0);
        s.dir = ON_2dVector(-1, 0);
        s.across = ON_2dVector(0, 1);
        s.len = X - 2 * t;
        s.c0 = t / 2, s.c1 = d - t / 2, s.mid = d / 2, s.outer = t / 2, s.inner = d - t / 2;
        s.lo = ti / 2, s.hi = X - t - d - ti / 2;  // not in the corner square (x < d)
        s.outSide = "S", s.inSide = "N";
        legs.push_back(s);
        Leg w;
        w.from = P(0, d - t);
        w.dir = ON_2dVector(0, 1);
        w.across = ON_2dVector(1, 0);
        w.len = Y - d;
        w.c0 = t / 2, w.c1 = d - t / 2, w.mid = d / 2, w.outer = t / 2, w.inner = d - t / 2;
        w.lo = t + ti / 2, w.hi = Y - d - ti / 2;  // past the corner square's edge (y > d)
        w.outSide = "W", w.inSide = "E";
        legs.push_back(w);
    } else {
        // Courtyard: the outer ring counterclockwise, the court's clockwise (its walls on the building's side); the chain
        // runs east along the south wing, north up the east wing, west along the north wing, south down the west wing.
        // The south and north wings hold the corner squares.
        a.rings.push_back({P(0, 0), P(X, 0), P(X, Y), P(0, Y)});
        a.rings.push_back({P(d, d), P(d, Y - d), P(X - d, Y - d), P(X - d, d)});
        Leg s;
        s.from = P(t, 0), s.dir = ON_2dVector(1, 0), s.across = ON_2dVector(0, 1), s.len = X - 2 * t;
        s.c0 = t / 2, s.c1 = d - t / 2, s.mid = d / 2, s.outer = t / 2, s.inner = d - t / 2;
        s.lo = d - t + ti / 2, s.hi = X - d - t - ti / 2, s.outSide = "S", s.inSide = "N";
        Leg e;
        e.from = P(X, d - t), e.dir = ON_2dVector(0, 1), e.across = ON_2dVector(-1, 0), e.len = Y - 2 * d + 2 * t;
        e.c0 = t / 2, e.c1 = d - t / 2, e.mid = d / 2, e.outer = t / 2, e.inner = d - t / 2;
        e.lo = t + ti / 2, e.hi = Y - 2 * d + t - ti / 2, e.outSide = "E", e.inSide = "W";
        Leg nn;
        nn.from = P(X - t, Y), nn.dir = ON_2dVector(-1, 0), nn.across = ON_2dVector(0, -1), nn.len = X - 2 * t;
        nn.c0 = t / 2, nn.c1 = d - t / 2, nn.mid = d / 2, nn.outer = t / 2, nn.inner = d - t / 2;
        nn.lo = d - t + ti / 2, nn.hi = X - d - t - ti / 2, nn.outSide = "N", nn.inSide = "S";
        Leg w;
        w.from = P(0, Y - d + t), w.dir = ON_2dVector(0, -1), w.across = ON_2dVector(1, 0), w.len = Y - 2 * d + 2 * t;
        w.c0 = t / 2, w.c1 = d - t / 2, w.mid = d / 2, w.outer = t / 2, w.inner = d - t / 2;
        w.lo = t + ti / 2, w.hi = Y - 2 * d + t - ti / 2, w.outSide = "W", w.inSide = "E";
        legs = {s, e, nn, w};
    }
    // Chain positions: s in [0, S); leg k covers [start_k, start_k + len_k).
    std::vector<double> start;
    double S = 0;
    for (const Leg& L : legs) start.push_back(S), S += L.len;
    auto legAt = [&](double s, double& along) {
        s = court ? std::fmod(std::fmod(s, S) + S, S) : std::clamp(s, 0.0, S);
        size_t k = 0;
        while (k + 1 < legs.size() && s >= start[k + 1]) ++k;
        along = s - start[k];
        return k;
    };
    auto pointAt = [&](size_t k, double along, double acrossAt) { return legs[k].from + along * legs[k].dir + acrossAt * legs[k].across; };
    // A cut's place moved off the corner squares, onto the nearest allowed position (this leg's or the neighbour's).
    auto snap = [&](double s) {
        double along = 0;
        const size_t k = legAt(s, along);
        const double base = s - (start[k] + along);  // whole turns round a court
        const Leg& L = legs[k];
        if (along >= L.lo && along <= L.hi) return s;
        const double here = along < L.lo ? start[k] + L.lo : start[k] + L.hi;
        double there = here;
        if (along < L.lo && (court || k > 0)) {
            const size_t j = (k + legs.size() - 1) % legs.size();
            there = start[j] + legs[j].hi - (court && j > k ? S : 0);
        } else if (along > L.hi && (court || k + 1 < legs.size())) {
            const size_t j = (k + 1) % legs.size();
            there = start[j] + legs[j].lo + (court && j < k ? S : 0);
        }
        return base + (std::abs(there - (s - base)) < std::abs(here - (s - base)) ? there : here);
    };
    // Lengths by area (each room's clear chain length), the partitions between. L: n - 1 cuts, the chain open at both
    // ends; courtyard: n cuts round the ring, the first at the south wing's first allowed place.
    const double clearS = S - double(court ? n : n - 1) * ti;
    std::vector<double> cutAt;
    std::vector<std::pair<double, double>> spans;
    if (court) {
        const double s0 = start[0] + legs[0].lo;
        cutAt.push_back(s0);
        // Each cut aimed at where the areas so far put it (a snapped cut does not push the ones after it).
        double ideal = s0;
        for (size_t i = 0; i + 1 < n; ++i) {
            ideal += ti + clearS * areaOf(i) / total;
            cutAt.push_back(snap(ideal));
        }
        for (size_t i = 0; i < n; ++i) spans.push_back({cutAt[i] + ti / 2, (i + 1 < n ? cutAt[i + 1] : s0 + S) - ti / 2});
    } else {
        double ideal = 0;
        for (size_t i = 0; i + 1 < n; ++i) {
            ideal += clearS * areaOf(i) / total + (i ? ti : ti / 2);
            cutAt.push_back(snap(ideal));
        }
        for (size_t i = 0; i < n; ++i) spans.push_back({i == 0 ? 0.0 : cutAt[i - 1] + ti / 2, i + 1 < n ? cutAt[i] - ti / 2 : S});
    }
    for (size_t i = 0; i < n; ++i)
        if (spans[i].second - spans[i].first < 1500 * mm) {
            a.error = "too many rooms (or one too small) for the wings: " + p.rooms[i].name + " gets " + fmt(std::max(0.0, spans[i].second - spans[i].first)) +
                      " along them (give size= or wing= larger, or fewer rooms)";
            return a;
        }
    // A room's middle: the middle of its longest piece on one leg (a room round a corner is seeded in its larger wing,
    // where its window and door out fit).
    auto middleOf = [&](size_t i) {
        double best = -1, at = (spans[i].first + spans[i].second) / 2;
        for (int turn = -1; turn <= 1; ++turn)
            for (size_t k = 0; k < legs.size(); ++k) {
                const double l0 = start[k] + turn * S, l1 = l0 + legs[k].len;
                const double a0 = std::max(l0, spans[i].first), a1 = std::min(l1, spans[i].second);
                if (a1 - a0 > best) best = a1 - a0, at = (a0 + a1) / 2;
            }
        return at;
    };
    // Partitions.
    for (double c : cutAt) {
        double along = 0;
        const size_t k = legAt(c, along);
        a.walls.push_back({pointAt(k, along, legs[k].c0), pointAt(k, along, legs[k].c1), false});
    }
    // Rooms: a seed in the middle of its chain stretch (on the wings' mid-line), its box, its clear area.
    for (size_t i = 0; i < n; ++i) {
        PlacedRoom r;
        r.name = p.rooms[i].name;
        r.band = 0;
        double along = 0;
        const size_t k = legAt(middleOf(i), along);
        r.seed = pointAt(k, along, legs[k].mid);
        ON_BoundingBox b;
        for (double q = spans[i].first; q <= spans[i].second + 1e-9; q += std::max((spans[i].second - spans[i].first) / 16, 1.0)) {
            const size_t kk = legAt(q, along);
            for (double ac : {legs[kk].outer + t / 2, legs[kk].inner - t / 2}) {
                const ON_2dPoint pt = pointAt(kk, along, ac);
                b.Set(ON_3dPoint(pt.x, pt.y, 0), b.IsValid());
            }
        }
        r.lo = ON_2dPoint(b.m_min.x, b.m_min.y);
        r.hi = ON_2dPoint(b.m_max.x, b.m_max.y);
        r.area = (spans[i].second - spans[i].first) * clearD;
        a.rooms.push_back(r);
    }
    // Doors: each room into the next (on the cut between them), the entrance's door out on its outer wall.
    const double dw = p.doorWidth, dh = p.doorHeight;
    auto addDoor = [&](const std::string& x, const std::string& y, ON_2dPoint at, double w, const std::string& why) {
        PlacedDoor dd;
        dd.a = x, dd.b = y, dd.at = at, dd.width = w, dd.height = dh, dd.why = why;
        a.doors.push_back(dd);
    };
    if (clearD < dw + 200 * mm) {
        a.error = "the wings are too shallow for a " + fmt(dw) + " door across them";
        return a;
    }
    for (size_t i = 0; i < cutAt.size(); ++i) {
        double along = 0;
        const size_t k = legAt(cutAt[i], along);
        // L: cut i is between rooms i and i + 1; courtyard: between i - 1 and i (cut 0 closes the ring).
        const size_t x = court ? (i + n - 1) % n : i, y = court ? i : i + 1;
        addDoor(p.rooms[x].name, p.rooms[y].name, pointAt(k, along, legs[k].mid), dw, "to the next room");
    }
    const int ent = p.entrance.empty() ? 0 : indexOf(p, p.entrance);
    auto outerAt = [&](size_t i, bool inner, std::string& side) {
        double along = 0;
        const size_t k = legAt(middleOf(i), along);
        side = inner ? legs[k].inSide : legs[k].outSide;
        return std::optional<ON_2dPoint>(pointAt(k, along, inner ? legs[k].inner : legs[k].outer));
    };
    if (!p.upper) {
        std::string side;
        if (auto at = outerAt(size_t(ent), false, side)) addDoor(p.rooms[size_t(ent)].name, "outside", *at, p.exitWidth, "entrance");
    }
    for (size_t i = 0; i < n; ++i)
        for (const auto& c : p.rooms[i].connect) {
            if (lowerText(c) == "outside") {
                if (int(i) == ent) continue;
                std::string side;
                if (auto at = outerAt(i, false, side)) addDoor(p.rooms[i].name, "outside", *at, p.exitWidth, "connect");
                continue;
            }
            const int j = indexOf(p, c);
            if (j < 0) continue;
            const bool next = size_t(j) == (i + 1) % n || i == (size_t(j) + 1) % n;
            if (!next || (!court && (std::max(size_t(j), i) - std::min(size_t(j), i) != 1)))
                a.notes.push_back(p.rooms[i].name + " and " + c + " are not next to each other in the chain: no door between them");
        }
    // Windows: the orientation's wall when the room has one that way, else the outer wall (the entrance: the inner one).
    if (p.windows) {
        for (size_t i = 0; i < n; ++i) {
            std::string outS, inS;
            const auto out = outerAt(i, false, outS), in = outerAt(i, true, inS);
            bool inner = int(i) == ent && !p.upper;
            if (!p.rooms[i].orientation.empty()) inner = p.rooms[i].orientation == inS && in;
            if (inner && in) a.windows.push_back({p.rooms[i].name, *in, inS});
            else if (out) a.windows.push_back({p.rooms[i].name, *out, outS});
        }
    }
    return a;
}

Arrangement arrange(const Programme& p, double mm)
{
    if (p.shape != "bar") return arrangeChain(p, mm);
    Arrangement a;
    const double t = p.wallThickness, ti = p.innerThickness;
    const double m2 = 1e6 * mm * mm;  // model units squared per square metre
    int corr = -1;
    std::vector<int> others;
    for (size_t i = 0; i < p.rooms.size(); ++i)
        if (p.rooms[i].corridor) corr = int(i);
        else others.push_back(int(i));
    if (others.empty()) {
        a.error = "the programme has no rooms besides a corridor";
        return a;
    }
    a.alongY = p.length > 0 && p.depth > 0 && p.depth > p.length;
    const std::string lowSide = a.alongY ? "W" : "S", highSide = a.alongY ? "E" : "N";
    const std::string startEnd = a.alongY ? "S" : "W", endEnd = a.alongY ? "N" : "E";
    const int nb = corr >= 0 || others.size() > 3 ? 2 : 1;
    // Areas: rooms without one get the others' mean.
    double sumAsked = 0;
    int withArea = 0;
    for (int i : others)
        if (p.rooms[size_t(i)].area > 0) sumAsked += p.rooms[size_t(i)].area, ++withArea;
    const double meanArea = withArea ? sumAsked / withArea : 12;
    auto areaOf = [&](int i) { return (p.rooms[size_t(i)].area > 0 ? p.rooms[size_t(i)].area : meanArea) * m2; };
    // ---- bands: oriented rooms first, the rest to the lighter band (next to what they are tied to).
    std::vector<int> band(p.rooms.size(), -1);
    std::vector<double> load(2, 0);
    for (int i : others) {
        const std::string& o = p.rooms[size_t(i)].orientation;
        if (nb == 1) band[size_t(i)] = 0;
        else if (p.rooms[size_t(i)].stair) band[size_t(i)] = 0;  // card 36A: the stair room at the low band's start
        else if (o == lowSide) band[size_t(i)] = 0;
        else if (o == highSide) band[size_t(i)] = 1;
        if (band[size_t(i)] >= 0) load[size_t(band[size_t(i)])] += areaOf(i);
    }
    std::vector<int> free;
    for (int i : others)
        if (band[size_t(i)] < 0) free.push_back(i);
    std::stable_sort(free.begin(), free.end(), [&](int x, int y) { return areaOf(x) > areaOf(y); });
    for (int i : free) {
        int b = load[0] <= load[1] ? 0 : 1;
        // With a corridor, rooms that must share a wall go in the same band.
        if (corr >= 0)
            for (int j : others)
                if (band[size_t(j)] >= 0 && tied(p, i, j) && !mustConnect(p, i, corr)) {
                    b = band[size_t(j)];
                    break;
                }
        band[size_t(i)] = b;
        load[size_t(b)] += areaOf(i);
    }
    // ---- order in each band: the start end's rooms, a chain of tied rooms, the far end's rooms.
    std::vector<std::vector<int>> order(2);
    for (int b = 0; b < nb; ++b) {
        std::vector<int> first, middle, last;
        for (int i : others) {
            if (band[size_t(i)] != b) continue;
            const std::string& o = p.rooms[size_t(i)].orientation;
            if (p.rooms[size_t(i)].stair) first.insert(first.begin(), i);
            else (o == startEnd ? first : o == endEnd ? last : middle).push_back(i);
        }
        std::vector<int> seq = first;
        std::vector<int> left = middle;
        while (!left.empty()) {
            size_t pick = 0;
            if (!seq.empty())
                for (size_t k = 0; k < left.size(); ++k)
                    if (tied(p, seq.back(), left[k])) {
                        pick = k;
                        break;
                    }
            seq.push_back(left[pick]);
            left.erase(left.begin() + long(pick));
        }
        seq.insert(seq.end(), last.begin(), last.end());
        order[size_t(b)] = seq;
    }
    if (nb == 2 && (order[0].empty() || order[1].empty())) {
        // Every room on one side: a single band is plainer (the corridor still runs along it).
        if (corr < 0) {
            order[0].insert(order[0].end(), order[1].begin(), order[1].end());
            order[1].clear();
        }
    }
    const int bands = (nb == 2 && !order[1].empty()) ? 2 : 1;
    // ---- sizes
    double L = 0, D = 0;  // along the bands, across
    double cw = 0;
    if (corr >= 0) {
        const RoomReq& c = p.rooms[size_t(corr)];
        cw = c.width > 0 ? c.width : 0;
    }
    std::vector<double> bd(2, 0);
    if (p.length > 0 && p.depth > 0) {
        L = a.alongY ? p.depth : p.length;
        D = a.alongY ? p.length : p.depth;
        if (corr >= 0 && cw <= 0) {
            const RoomReq& c = p.rooms[size_t(corr)];
            cw = c.area > 0 ? c.area * m2 / (L - 2 * t) : 1800 * mm;
        }
        const double across = D - 2 * t - (corr >= 0 ? cw + (bands == 2 ? 2 : 1) * ti : (bands == 2 ? ti : 0));
        if (across <= 0) {
            a.error = "the footprint is too shallow for its bands" + std::string(corr >= 0 ? " and the corridor" : "") + " (" + fmt(D) + " across)";
            return a;
        }
        if (bands == 2) {
            // Split the depth by what each band asks for (as near equal as the areas allow).
            const double share = load[0] + load[1] > 0 ? load[0] / (load[0] + load[1]) : 0.5;
            const double s = p.bandShare >= 0 ? p.bandShare : std::clamp(share, 0.35, 0.65);
            a.share = s;
            bd[0] = std::round(across * s / (10 * mm)) * 10 * mm;
            bd[1] = across - bd[0];
        } else {
            bd[0] = across;
        }
    } else {
        double mean = 0;
        for (int i : others) mean += areaOf(i);
        mean /= double(others.size());
        const double depth = std::max(3000 * mm, std::round(std::sqrt(mean) / (100 * mm)) * 100 * mm);
        if (corr >= 0 && cw <= 0) cw = 1800 * mm;
        double need = 0;
        for (int b = 0; b < bands; ++b) {
            double sum = 0;
            for (int i : order[size_t(b)]) sum += areaOf(i);
            const double n = double(order[size_t(b)].size());
            need = std::max(need, sum / depth + std::max(0.0, n - 1) * ti);
            bd[size_t(b)] = depth;
        }
        L = std::ceil((need + 2 * t) / (100 * mm)) * 100 * mm;
        D = 2 * t + bd[0] + bd[1] + (corr >= 0 ? cw + (bands == 2 ? 2 : 1) * ti : (bands == 2 ? ti : 0));
        if (corr >= 0 && cw <= 0) {
            const RoomReq& c = p.rooms[size_t(corr)];
            cw = c.area > 0 ? c.area * m2 / (L - 2 * t) : 1800 * mm;
        }
    }
    a.length = a.alongY ? D : L;
    a.depth = a.alongY ? L : D;
    a.origin = p.origin;
    auto W = [&](double u, double v) { return a.alongY ? ON_2dPoint(p.origin.x + v, p.origin.y + u) : ON_2dPoint(p.origin.x + u, p.origin.y + v); };
    // Band and corridor extents across (clear, inside the walls).
    double v0[2] = {0, 0}, v1[2] = {0, 0}, cv0 = 0, cv1 = 0;
    std::vector<double> longWalls;  // the partitions along the bands (centre lines, across)
    v0[0] = t;
    v1[0] = t + bd[0];
    if (corr >= 0) {
        longWalls.push_back(v1[0] + ti / 2);
        cv0 = v1[0] + ti;
        cv1 = cv0 + cw;
        if (bands == 2) {
            longWalls.push_back(cv1 + ti / 2);
            v0[1] = cv1 + ti;
            v1[1] = D - t;
        } else if (cv1 > D - t + 1e-6) {
            a.error = "the corridor does not fit";
            return a;
        } else {
            cv1 = D - t;
        }
    } else if (bands == 2) {
        longWalls.push_back(v1[0] + ti / 2);
        v0[1] = v1[0] + ti;
        v1[1] = D - t;
    } else {
        v1[0] = D - t;
    }
    // ---- the outer walls (counterclockwise from the origin, world) and the partitions.
    const ON_2dPoint o = p.origin;
    const double X = a.length, Y = a.depth;
    a.walls.push_back({o, ON_2dPoint(o.x + X, o.y), true});
    a.walls.push_back({ON_2dPoint(o.x + X, o.y), ON_2dPoint(o.x + X, o.y + Y), true});
    a.walls.push_back({ON_2dPoint(o.x + X, o.y + Y), ON_2dPoint(o.x, o.y + Y), true});
    a.walls.push_back({ON_2dPoint(o.x, o.y + Y), o, true});
    for (double v : longWalls) a.walls.push_back({W(t / 2, v), W(L - t / 2, v), false});
    // ---- rooms along each band; cross partitions between them.
    struct Cell {
        int room;
        double u0, u1;
        int b;
    };
    std::vector<Cell> cells;
    for (int b = 0; b < bands; ++b) {
        const auto& seq = order[size_t(b)];
        if (seq.empty()) continue;
        // Card 36A: the stair room first with its own length (the same on every storey).
        const bool fixedFirst = b == 0 && p.stairLength > 0 && p.rooms[size_t(seq.front())].stair;
        double sum = 0;
        for (size_t k = fixedFirst ? 1 : 0; k < seq.size(); ++k) sum += areaOf(seq[k]);
        const double clear = L - 2 * t - double(seq.size() - 1) * ti - (fixedFirst ? p.stairLength : 0);
        if (clear <= 0 || (fixedFirst && seq.size() > 1 && clear < 1500 * mm)) {
            a.error = "the footprint is too short for " + std::to_string(seq.size()) + " rooms side by side" + (fixedFirst ? " and the stair" : "");
            return a;
        }
        double u = t;
        for (size_t k = 0; k < seq.size(); ++k) {
            double w = fixedFirst && k == 0 ? p.stairLength : clear * areaOf(seq[k]) / sum;
            if (k + 1 == seq.size()) w = L - t - u;  // no rounding left over
            else w = std::round(w / (10 * mm)) * 10 * mm;
            cells.push_back({seq[k], u, u + w, b});
            if (k + 1 < seq.size()) {
                const double wallV0 = b == 0 ? t / 2 : (corr >= 0 || bands == 2 ? longWalls.back() : t / 2);
                const double wallV1 = b == 0 ? (longWalls.empty() ? D - t / 2 : longWalls.front()) : D - t / 2;
                a.walls.push_back({W(u + w + ti / 2, wallV0), W(u + w + ti / 2, wallV1), false});
            }
            u += w + ti;
        }
    }
    auto rect = [&](double u0, double u1, double va, double vb) {
        PlacedRoom r;
        const ON_2dPoint p0 = W(u0, va), p1 = W(u1, vb);
        r.lo = ON_2dPoint(std::min(p0.x, p1.x), std::min(p0.y, p1.y));
        r.hi = ON_2dPoint(std::max(p0.x, p1.x), std::max(p0.y, p1.y));
        return r;
    };
    if (corr >= 0) {
        PlacedRoom r = rect(t, L - t, cv0, cv1);
        r.name = p.rooms[size_t(corr)].name;
        r.band = -1;
        a.rooms.push_back(r);
    }
    for (const Cell& c : cells) {
        PlacedRoom r = rect(c.u0, c.u1, v0[c.b], v1[c.b]);
        r.name = p.rooms[size_t(c.room)].name;
        r.band = c.b;
        a.rooms.push_back(r);
    }
    auto cellOf = [&](int room) -> const Cell* {
        for (const Cell& c : cells)
            if (c.room == room) return &c;
        return nullptr;
    };
    // ---- doors
    const double dw = p.doorWidth, dh = p.doorHeight;
    const double margin = 100 * mm;
    auto addDoor = [&](const std::string& x, const std::string& y, ON_2dPoint at, double w, const std::string& why) {
        PlacedDoor d;
        d.a = x;
        d.b = y;
        d.at = at;
        d.width = w;
        d.height = dh;
        d.why = why;
        a.doors.push_back(d);
    };
    auto outerV = [&](int b) { return b == 0 ? t / 2 : D - t / 2; };
    std::set<std::pair<int, int>> joined;  // room pairs with a door
    auto join = [&](int x, int y) { joined.insert({std::min(x, y), std::max(x, y)}); };
    // Two cells next to each other: (the wall between them's door point, room width there) or none.
    auto between = [&](const Cell& x, const Cell& y, double w) -> std::optional<ON_2dPoint> {
        if (x.b == y.b) {
            if (std::abs(x.u1 + ti - y.u0) < 1e-6 || std::abs(y.u1 + ti - x.u0) < 1e-6) {
                const double u = x.u1 < y.u0 ? x.u1 + ti / 2 : y.u1 + ti / 2;
                if (v1[x.b] - v0[x.b] < w + 2 * margin) return std::nullopt;
                return W(u, (v0[x.b] + v1[x.b]) / 2);
            }
            return std::nullopt;
        }
        if (corr >= 0) return std::nullopt;  // across the corridor
        const double lo = std::max(x.u0, y.u0), hi = std::min(x.u1, y.u1);
        if (hi - lo < w + 2 * margin) return std::nullopt;
        return W((lo + hi) / 2, longWalls.front());
    };
    if (corr >= 0) {
        const std::string cn = p.rooms[size_t(corr)].name;
        for (const Cell& c : cells) {
            const double v = c.b == 0 ? longWalls.front() : longWalls.back();
            if (c.u1 - c.u0 < dw + 2 * margin) {
                a.notes.push_back(p.rooms[size_t(c.room)].name + " is too narrow for its door to the corridor");
                continue;
            }
            addDoor(p.rooms[size_t(c.room)].name, cn, W((c.u0 + c.u1) / 2, v), dw, "to the corridor");
            join(c.room, corr);
        }
        int exits = p.upper ? 0 : p.exits < 0 ? 2 : p.exits;
        double ew = p.exitWidth;
        if (ew > cw - 2 * margin) {
            ew = cw - 2 * margin;
            a.notes.push_back("exit doors narrowed to " + fmt(ew) + " to fit the corridor's width");
        }
        if (exits >= 1) addDoor(cn, "outside", W(t / 2, (cv0 + cv1) / 2), ew, "exit");
        if (exits >= 2) addDoor(cn, "outside", W(L - t / 2, (cv0 + cv1) / 2), ew, "exit");
        if (exits > 2) a.notes.push_back("only the corridor's two ends get exits");
        if (exits >= 1) joined.insert({-1, corr});
    }
    // Doors the programme asks for between rooms that are side by side; and doors out.
    for (int i : others)
        for (const auto& n : p.rooms[size_t(i)].connect) {
            const Cell* x = cellOf(i);
            if (!x) continue;
            if (lowerText(n) == "outside") {
                if (joined.count({-1, i})) continue;
                if (p.upper) {
                    a.notes.push_back(p.rooms[size_t(i)].name + ": no door out on an upper storey");
                    continue;
                }
                if (bands == 2 && corr >= 0) {
                    addDoor(p.rooms[size_t(i)].name, "outside", W((x->u0 + x->u1) / 2, outerV(x->b)), p.exitWidth, "connect");
                } else {
                    addDoor(p.rooms[size_t(i)].name, "outside", W((x->u0 + x->u1) / 2, outerV(bands == 2 ? x->b : 0)), p.exitWidth, "connect");
                }
                joined.insert({-1, i});
                continue;
            }
            const int j = indexOf(p, n);
            if (j == corr || j < 0) continue;  // the corridor door is there
            if (joined.count({std::min(i, j), std::max(i, j)})) continue;
            const Cell* y = cellOf(j);
            if (!y) continue;
            if (auto at = between(*x, *y, dw)) {
                addDoor(p.rooms[size_t(i)].name, p.rooms[size_t(j)].name, *at, dw, "connect");
                join(i, j);
            } else {
                a.notes.push_back(p.rooms[size_t(i)].name + " and " + n + " are not side by side here: no door between them");
            }
        }
    if (corr < 0) {
        // The entrance's door out, then doors until every room is reached.
        int ent = p.entrance.empty() ? others.front() : indexOf(p, p.entrance);
        if (p.upper) {
            // Card 36A: an upper storey is entered from its stair room (no door out).
            for (int i : others)
                if (p.rooms[size_t(i)].stair) ent = i;
            joined.insert({-1, ent});
        }
        if (!joined.count({-1, ent})) {
            const Cell* c = cellOf(ent);
            const int ob = c->b;
            addDoor(p.rooms[size_t(ent)].name, "outside", W((c->u0 + c->u1) / 2, outerV(bands == 2 ? ob : 0)), p.exitWidth, "entrance");
            joined.insert({-1, ent});
        }
        for (int round = 0; round < int(others.size()); ++round) {
            std::set<int> reached{-1};
            bool grew = true;
            while (grew) {
                grew = false;
                for (const auto& [x, y] : joined) {
                    if (reached.count(x) && !reached.count(y)) reached.insert(y), grew = true;
                    if (reached.count(y) && !reached.count(x)) reached.insert(x), grew = true;
                }
            }
            bool added = false;
            for (int i : others) {
                if (reached.count(i)) continue;
                for (int j : others) {
                    if (!reached.count(j)) continue;
                    if (auto at = between(*cellOf(i), *cellOf(j), dw)) {
                        addDoor(p.rooms[size_t(j)].name, p.rooms[size_t(i)].name, *at, dw, "to reach it");
                        join(i, j);
                        added = true;
                        break;
                    }
                }
                if (added) break;
            }
            if (!added) break;
        }
    }
    // ---- windows: each room's outside wall, its orientation's first.
    if (p.windows) {
        for (const Cell& c : cells) {
            const RoomReq& r = p.rooms[size_t(c.room)];
            std::vector<std::pair<std::string, ON_2dPoint>> sides;  // (side, where on the wall's centre line)
            const double um = (c.u0 + c.u1) / 2, vm = (v0[c.b] + v1[c.b]) / 2;
            if (c.b == 0) sides.push_back({lowSide, W(um, t / 2)});
            if (c.b == 1 || bands == 1) sides.push_back({highSide, W(um, D - t / 2)});
            if (c.u0 <= t + 1e-6) sides.push_back({startEnd, W(t / 2, vm)});
            if (c.u1 >= L - t - 1e-6) sides.push_back({endEnd, W(L - t / 2, vm)});
            std::stable_sort(sides.begin(), sides.end(), [&](const auto& x, const auto& y) { return (x.first == r.orientation) > (y.first == r.orientation); });
            if (sides.empty()) continue;
            const bool alongWall = sides.front().first == lowSide || sides.front().first == highSide;
            const double room = alongWall ? c.u1 - c.u0 : v1[c.b] - v0[c.b];
            if (room < p.windowWidth + 2 * margin) {
                a.notes.push_back(r.name + ": no room for its window");
                continue;
            }
            a.windows.push_back({r.name, sides.front().second, sides.front().first});
        }
    }
    return a;
}

std::vector<std::string> describe(const Arrangement& a, double mm)
{
    std::vector<std::string> out;
    const double m2 = 1e6 * mm * mm;
    size_t outer = 0;
    for (const auto& ring : a.rings) outer += ring.size();
    const size_t walls = a.rings.empty() ? a.walls.size() : a.walls.size() + outer;
    if (a.rings.empty()) outer = 4;
    out.push_back("arrangement: footprint " + fmt(a.length) + " x " + fmt(a.depth) + " from (" + fmt(a.origin.x) + ", " + fmt(a.origin.y) + "), " +
                  (a.shape == "bar" ? std::string("bands along ") + (a.alongY ? "y" : "x")
                                    : a.shape == "L" ? std::string("L: a south wing and a west wing, rooms in a chain round them")
                                                     : std::string("courtyard: four wings round an open court, rooms in a ring")) +
                  "; " + std::to_string(a.rooms.size()) + " rooms, " + std::to_string(walls) + " walls (" + std::to_string(outer) + " outer), " +
                  std::to_string(a.doors.size()) + " doors" + (a.windows.empty() ? "" : ", " + std::to_string(a.windows.size()) + " windows"));
    for (const PlacedRoom& r : a.rooms) {
        if (r.seed) {
            out.push_back("  " + r.name + ": " + fmt(std::round(r.area / m2 * 100) / 100) + " m2, round (" + fmt(r.seed->x) + ", " + fmt(r.seed->y) + "), within (" +
                          fmt(r.lo.x) + ", " + fmt(r.lo.y) + ") to (" + fmt(r.hi.x) + ", " + fmt(r.hi.y) + ")");
            continue;
        }
        const double w = r.hi.x - r.lo.x, h = r.hi.y - r.lo.y;
        out.push_back("  " + r.name + (r.band < 0 ? " (corridor)" : "") + ": " + fmt(w) + " x " + fmt(h) + " = " + fmt(std::round(w * h / m2 * 100) / 100) +
                      " m2, from (" + fmt(r.lo.x) + ", " + fmt(r.lo.y) + ") to (" + fmt(r.hi.x) + ", " + fmt(r.hi.y) + ")");
    }
    for (const PlacedDoor& d : a.doors)
        out.push_back("  door " + fmt(d.width) + " x " + fmt(d.height) + ": " + d.a + " | " + d.b + " at (" + fmt(d.at.x) + ", " + fmt(d.at.y) + ") (" + d.why + ")");
    return out;
}

std::vector<std::pair<std::string, ObjectId>> build(Document& doc, const Programme& p, const Arrangement& a, std::string& why)
{
    std::vector<std::pair<std::string, ObjectId>> rooms;
    why.clear();
    // The level.
    detail::Model m = detail::readModel(doc, false);
    detail::resolveLevels(m);
    std::string level = p.level;
    double z = 0;
    if (!level.empty()) {
        const detail::LevelR* L = detail::findLevel(m, level);
        if (!L) {
            why = "there is no level " + level + " (intent levels makes them)";
            return rooms;
        }
        level = L->name;
        z = L->elev;
    } else if (m.levels.empty()) {
        const auto ids = addLevels(doc, 1, 0, p.storey, {}, &why);
        if (ids.empty()) return rooms;
        level = doc.find(ids[0])->name;
    } else {
        level = m.levels.front().name;
        z = m.levels.front().elev;
    }
    auto P3 = [&](const ON_2dPoint& q) { return ON_3dPoint(q.x, q.y, z); };
    Value outer = Value::object();
    outer.set("thickness", Value::number(p.wallThickness));
    outer.set("location", Value::string("inside"));
    outer.set("level", Value::string(level));
    // The rings of outer walls (card 36A: an L's six, a court's too); the bar's are its first four walls.
    std::vector<std::vector<ON_2dPoint>> rings = a.rings;
    size_t firstPartition = 0;
    if (rings.empty()) {
        rings.push_back({a.walls[0].a, a.walls[1].a, a.walls[2].a, a.walls[3].a});
        firstPartition = 4;
    }
    std::vector<std::pair<PlacedWall, ObjectId>> walls;
    for (const auto& r2 : rings) {
        std::vector<ON_3dPoint> ring;
        for (const auto& q : r2) ring.push_back(P3(q));
        const auto outerIds = addWalls(doc, ring, true, outer, &why);
        if (outerIds.size() != ring.size()) {
            if (why.empty()) why = "the outer walls could not be made";
            return rooms;
        }
        for (size_t k = 0; k < r2.size(); ++k) walls.push_back({PlacedWall{r2[k], r2[(k + 1) % r2.size()], true}, outerIds[k]});
    }
    Value inner = Value::object();
    inner.set("thickness", Value::number(p.innerThickness));
    inner.set("level", Value::string(level));
    for (size_t k = firstPartition; k < a.walls.size(); ++k) {
        const auto ids = addWalls(doc, {P3(a.walls[k].a), P3(a.walls[k].b)}, false, inner, &why);
        if (ids.size() != 1) {
            if (why.empty()) why = "a partition could not be made";
            return rooms;
        }
        walls.push_back({a.walls[k], ids[0]});
    }
    for (const PlacedRoom& r : a.rooms) {
        Value rp = Value::object();
        rp.set("name", Value::string(r.name));
        const int i = indexOf(p, r.name);
        if (i >= 0 && !p.rooms[size_t(i)].use.empty()) rp.set("use", Value::string(p.rooms[size_t(i)].use));
        else if (r.band < 0) rp.set("use", Value::string("corridor"));
        rp.set("level", Value::string(level));
        const ObjectId id = addRoomAt(doc, P3(r.seed ? *r.seed : ON_2dPoint((r.lo.x + r.hi.x) / 2, (r.lo.y + r.hi.y) / 2)), rp, &why);
        if (!id) {
            why = "room " + r.name + ": " + why;
            return rooms;
        }
        rooms.push_back({r.name, id});
    }
    // An opening at a point: the wall whose centre line runs through it.
    auto wallAt = [&](const ON_2dPoint& q, double& along) -> ObjectId {
        double best = 1e300;
        ObjectId id = 0;
        for (const auto& [w, wid] : walls) {
            const ON_2dVector d = w.b - w.a;
            const double len = d.Length();
            if (len <= 0) continue;
            const ON_2dVector u = d / len;
            const double s = (q - w.a) * u;
            if (s < -1e-6 || s > len + 1e-6) continue;
            const double off = std::abs((q - w.a).x * u.y - (q - w.a).y * u.x);
            if (off < best) best = off, id = wid, along = s;
        }
        return best <= std::max(p.wallThickness, p.innerThickness) ? id : 0;
    };
    for (const PlacedDoor& d : a.doors) {
        double along = 0;
        const ObjectId wall = wallAt(d.at, along);
        if (!wall) {
            why = "the door " + d.a + " | " + d.b + " has no wall";
            return rooms;
        }
        Value dp = Value::object();
        dp.set("along", Value::number(along));
        dp.set("width", Value::number(d.width));
        dp.set("height", Value::number(d.height));
        if (!addOpening(doc, Kind::Door, wall, dp, std::nullopt, &why)) {
            why = "door " + d.a + " | " + d.b + ": " + why;
            return rooms;
        }
    }
    for (const PlacedWindow& w : a.windows) {
        double along = 0;
        const ObjectId wall = wallAt(w.at, along);
        if (!wall) continue;
        Value wp = Value::object();
        wp.set("along", Value::number(along));
        wp.set("width", Value::number(p.windowWidth));
        wp.set("height", Value::number(p.windowHeight));
        wp.set("sill", Value::number(p.windowSill));
        if (!addOpening(doc, Kind::Window, wall, wp, std::nullopt, &why)) {
            why = "window of " + w.room + ": " + why;
            return rooms;
        }
    }
    if (p.volumes)
        for (const auto& [n, id] : rooms)
            if (!intent::addRoomVolume(doc, id, &why)) {
                why = "volume of " + n + ": " + why;
                return rooms;
            }
    why.clear();
    return rooms;
}

std::vector<Requirement> check(const Document& doc, const Programme& p)
{
    std::vector<Requirement> out;
    const BuildingModel m = recognize(doc, {});
    const double sq = m.mm > 0 ? 1e-6 / (m.mm * m.mm) : 1e-6;
    auto roomNamed = [&](const std::string& n) -> const Room* {
        for (const Room& r : m.rooms)
            if (lowerText(r.label) == lowerText(n) || lowerText(r.name) == lowerText(n)) return &r;
        return nullptr;
    };
    const double maxT = std::max(p.wallThickness, p.innerThickness) + 50 * m.mm;
    auto sideBySide = [&](const Room& a, const Room& b, std::string& said) {
        const double gx = std::max(a.box.m_min.x - b.box.m_max.x, b.box.m_min.x - a.box.m_max.x);
        const double gy = std::max(a.box.m_min.y - b.box.m_max.y, b.box.m_min.y - a.box.m_max.y);
        const double ox = std::min(a.box.m_max.x, b.box.m_max.x) - std::max(a.box.m_min.x, b.box.m_min.x);
        const double oy = std::min(a.box.m_max.y, b.box.m_max.y) - std::max(a.box.m_min.y, b.box.m_min.y);
        if (gx >= -1 && gx <= maxT && oy > 0) {
            said = "a wall " + fmt(gx) + " thick between them, " + fmt(oy) + " shared";
            return true;
        }
        if (gy >= -1 && gy <= maxT && ox > 0) {
            said = "a wall " + fmt(gy) + " thick between them, " + fmt(ox) + " shared";
            return true;
        }
        said = "not side by side (" + fmt(std::max(gx, gy)) + " apart)";
        return false;
    };
    const Circulation c = circulation(m, {});
    auto doorBetween = [&](ObjectId x, ObjectId y) {
        for (const Door& d : c.doors) {
            const bool hx = std::find(d.rooms.begin(), d.rooms.end(), x) != d.rooms.end();
            if (y == 0 ? hx && d.exit : hx && std::find(d.rooms.begin(), d.rooms.end(), y) != d.rooms.end()) return true;
        }
        return false;
    };
    ON_BoundingBox all = m.box;
    for (const RoomReq& q : p.rooms) {
        const Room* r = roomNamed(q.name);
        if (!r) {
            out.push_back({q.name + " is there", false, "no room of that name"});
            continue;
        }
        const double area = r->area * sq;
        if (q.area > 0) out.push_back({q.name + " area >= " + fmt(q.area) + " m2", area >= q.area * 0.97, fmt(std::round(area * 100) / 100) + " m2"});
        if (q.maxArea > 0) out.push_back({q.name + " area <= " + fmt(q.maxArea) + " m2", area <= q.maxArea * 1.03, fmt(std::round(area * 100) / 100) + " m2"});
        if (q.corridor && q.width > 0)
            out.push_back({q.name + " width " + fmt(q.width), std::abs(r->shortSide - q.width) <= m.mm * 5, "width " + fmt(r->shortSide) + ", length " + fmt(r->longSide)});
        for (const auto& n : q.adjacent) {
            const Room* o = roomNamed(n);
            std::string said = "no room " + n;
            const bool ok = o && sideBySide(*r, *o, said);
            out.push_back({q.name + " next to " + n, ok, said});
        }
        for (const auto& n : q.connect) {
            if (lowerText(n) == "outside") {
                const bool ok = doorBetween(r->id, 0);
                out.push_back({q.name + " has a door out", ok, ok ? "a door to the outside" : "no door to the outside"});
                continue;
            }
            const Room* o = roomNamed(n);
            const bool ok = o && doorBetween(r->id, o->id);
            out.push_back({q.name + " door to " + n, ok, ok ? "a door between them" : "no door between them"});
        }
        if (!q.orientation.empty() && all.IsValid()) {
            const double slack = maxT + 1;
            bool ok = false;
            if (q.orientation == "S") ok = r->box.m_min.y - all.m_min.y <= slack;
            if (q.orientation == "N") ok = all.m_max.y - r->box.m_max.y <= slack;
            if (q.orientation == "W") ok = r->box.m_min.x - all.m_min.x <= slack;
            if (q.orientation == "E") ok = all.m_max.x - r->box.m_max.x <= slack;
            std::string sides;
            if (r->box.m_min.y - all.m_min.y <= slack) sides += "S";
            if (all.m_max.y - r->box.m_max.y <= slack) sides += "N";
            if (r->box.m_min.x - all.m_min.x <= slack) sides += "W";
            if (all.m_max.x - r->box.m_max.x <= slack) sides += "E";
            out.push_back({q.name + " looks " + q.orientation, ok, "on the outside wall " + (sides.empty() ? std::string("of no side") : sides)});
        }
    }
    std::string unreached;
    for (ObjectId id : c.unreached)
        for (const Room& r : m.rooms)
            if (r.id == id) unreached += (unreached.empty() ? "" : ", ") + r.label;
    out.push_back({"every room reached from outside through doors", c.unreached.empty(),
                   std::to_string(c.reached.size()) + " of " + std::to_string(m.rooms.size()) + " reached, " + std::to_string(c.exits) + " doors out" +
                       (unreached.empty() ? "" : "; not reached: " + unreached)});
    return out;
}


// ---- card 36A: storeys ------------------------------------------------------------------------------------------------
StoreysResult buildStoreys(Document& doc, const json::Value& args)
{
    StoreysResult r;
    const double mm = arch::mm(doc, 1);
    const Value* st = args.get("storeys");
    if (!st || !st->isArray() || st->items.empty()) {
        r.error = "storeys=[{\"rooms\": [...]}, {\"rooms\": [...]}]: one programme a storey, the lowest first";
        return r;
    }
    // The keys every storey shares; a storey's own keys (rooms, entrance, windows ...) over them.
    Value base = Value::object();
    for (const auto& [k, v] : args.fields)
        if (k != "storeys" && k != "stair" && k != "rooms") base.set(k, v);
    if (lowerText(base.str("plan", "bar")) != "bar") {
        r.error = "storeys work with plan=bar (the stair room at the same place on every storey); L and courtyard are one storey";
        return r;
    }
    const double H = args.num("storey_height", 3000 * mm);
    // The stair (35A's rules): risers of at most 175, going 630 - 2R; U-shaped unless shape=straight.
    const Value* sa = args.get("stair");
    const double w = sa ? sa->num("width", 1000 * mm) : 1000 * mm;
    const std::string sshape = lowerText(sa ? sa->str("shape", "u") : std::string("u"));
    if (w <= 0 || (sshape != "u" && sshape != "straight")) {
        r.error = "stair={\"width\": more than 0, \"shape\": \"u\" or \"straight\"}";
        return r;
    }
    const int n = std::max(2, int(std::ceil(H / (175 * mm) - 1e-9)));
    const double R = H / n, G = std::clamp(630 * mm - 2 * R, 220 * mm, 400 * mm), gap = 100 * mm;
    double run = 0, across = w;
    if (sshape == "u") {
        run = ((n + 1) / 2) * G + w;
        across = 2 * w + gap;
    } else {
        run = n > 16 ? ((n + 1) / 2) * G + w + (n - (n + 1) / 2) * G : n * G;
    }
    const double foot = 1200 * mm;                                   // clear floor before the first riser
    const double stairLength = foot + run + (sshape == "u" ? 300 * mm : 1200 * mm);  // a straight one lands at the far end
    // The programmes.
    std::vector<Programme> ps;
    for (size_t i = 0; i < st->items.size(); ++i) {
        const Value& sv = st->items[i];
        if (!sv.isObject()) {
            r.error = "storey " + std::to_string(i + 1) + ": {\"rooms\": [...], ...}";
            return r;
        }
        Value merged = base;
        for (const auto& [k, v] : sv.fields) merged.set(k, v);
        std::string why;
        Programme p = programmeOf(merged, mm, why);
        if (!why.empty()) {
            r.error = "storey " + std::to_string(i + 1) + ": " + why;
            return r;
        }
        int stairs = 0;
        for (const RoomReq& q : p.rooms) stairs += q.stair ? 1 : 0;
        if (stairs > 1) {
            r.error = "storey " + std::to_string(i + 1) + ": one room with stair=true at most";
            return r;
        }
        if (!stairs && st->items.size() > 1) {
            RoomReq q;
            q.name = "Stair " + std::to_string(i + 1);
            q.use = "stair";
            q.stair = true;
            q.area = stairLength * (across + 400 * mm) / (1e6 * mm * mm);
            q.connect.clear();
            p.rooms.push_back(q);
            r.notes.push_back("storey " + std::to_string(i + 1) + ": no room has stair=true, so room " + q.name + " was added for the stair");
        }
        for (RoomReq& q : p.rooms)
            if (q.stair) q.area = std::max(q.area, stairLength * (across + 400 * mm) / (1e6 * mm * mm));
        p.stairLength = st->items.size() > 1 ? stairLength : 0;
        p.upper = i > 0;
        ps.push_back(p);
    }
    // Room names are the building's: the same name on two storeys is refused (checks find rooms by name).
    std::set<std::string> names;
    for (size_t i = 0; i < ps.size(); ++i)
        for (const RoomReq& q : ps[i].rooms)
            if (!names.insert(lowerText(q.name)).second) {
                r.error = "room " + q.name + " is on two storeys: give each storey's rooms their own names (Bed 1, Bed 2 ...)";
                return r;
            }
    // The footprint and the low band's share: the lowest storey's (its size given, or worked out from its areas and
    // then given to every storey, the lowest too, so all run the same way), kept on the others.
    if (ps[0].length <= 0 || ps[0].depth <= 0) {
        const Arrangement a0 = arrange(ps[0], mm);
        if (!a0.error.empty()) {
            r.error = "storey 1: " + a0.error;
            return r;
        }
        for (Programme& p : ps) p.length = a0.length, p.depth = a0.depth;
    }
    std::vector<Arrangement> as;
    for (size_t i = 0; i < ps.size(); ++i) {
        if (i > 0) {
            ps[i].length = as[0].length;
            ps[i].depth = as[0].depth;
            ps[i].origin = as[0].origin;
            if (as[0].share >= 0) ps[i].bandShare = as[0].share;
        }
        Arrangement a = arrange(ps[i], mm);
        if (!a.error.empty()) {
            r.error = "storey " + std::to_string(i + 1) + ": " + a.error;
            return r;
        }
        if (i > 0 && a.alongY != as[0].alongY) {
            r.error = "storey " + std::to_string(i + 1) + ": its bands run the other way";
            return r;
        }
        as.push_back(a);
    }
    // Every storey's stair room holds the stair at the same place: from the band's start, 100 in from the outer wall.
    const bool alongY = as[0].alongY;
    const PlacedRoom* first = nullptr;
    std::vector<const PlacedRoom*> stairRooms;
    for (size_t i = 0; i < as.size(); ++i) {
        const PlacedRoom* sr = nullptr;
        for (const PlacedRoom& pr : as[i].rooms)
            for (const RoomReq& q : ps[i].rooms)
                if (q.stair && q.name == pr.name) sr = &pr;
        stairRooms.push_back(sr);
        if (i == 0) first = sr;
    }
    if (ps.size() > 1) {
        if (!first) {
            r.error = "the stair room could not be placed";
            return r;
        }
        const double u0 = alongY ? first->lo.y : first->lo.x, v0 = alongY ? first->lo.x : first->lo.y;
        // The stair's footprint (u along the band, v across).
        const double su0 = u0 + foot, su1 = su0 + run, sv0 = v0 + 100 * mm, sv1 = sv0 + across;
        for (size_t i = 0; i < as.size(); ++i) {
            const PlacedRoom* sr = stairRooms[i];
            if (!sr) continue;
            const double ru0 = alongY ? sr->lo.y : sr->lo.x, ru1 = alongY ? sr->hi.y : sr->hi.x;
            const double rv0 = alongY ? sr->lo.x : sr->lo.y, rv1 = alongY ? sr->hi.x : sr->hi.y;
            if (su0 < ru0 - 1 || su1 > ru1 + 1 || sv0 < rv0 - 1 || sv1 > rv1 - 100 * mm + 1) {
                r.error = "storey " + std::to_string(i + 1) + ": its stair room " + sr->name + " (" + fmt(rv1 - rv0) + " across) does not hold the stair (" +
                          fmt(stairLength) + " x " + fmt(across + 200 * mm) + "): a deeper footprint, a narrower stair (stair={\"width\": ...}) or stair={\"shape\": \"straight\"}";
                return r;
            }
        }
    }
    // The levels: the existing ones from the lowest (or level=), more made on top.
    detail::Model m = detail::readModel(doc, false);
    detail::resolveLevels(m);
    std::vector<std::pair<std::string, double>> levels;  // name, elevation
    size_t from = 0;
    if (!base.str("level").empty()) {
        const detail::LevelR* L = detail::findLevel(m, base.str("level"));
        if (!L) {
            r.error = "there is no level " + base.str("level");
            return r;
        }
        while (from < m.levels.size() && &m.levels[from] != L) ++from;
    }
    for (size_t k = from; k < m.levels.size() && levels.size() < ps.size(); ++k) levels.push_back({m.levels[k].name, m.levels[k].elev});
    if (levels.size() < ps.size()) {
        const double elev = levels.empty() ? (m.levels.empty() ? 0 : m.levels.back().elev + m.levels.back().storey) : m.levels.back().elev + m.levels.back().storey;
        std::string why;
        const auto ids = addLevels(doc, int(ps.size() - levels.size()), elev, H, {}, &why);
        if (ids.size() != ps.size() - levels.size()) {
            r.error = why.empty() ? "the levels could not be made" : why;
            return r;
        }
        for (ObjectId id : ids) {
            r.made.push_back(id);
            const auto d = dataOf(*doc.find(id));
            levels.push_back({doc.find(id)->name, d ? d->params.num("elevation", 0) : 0});
        }
    }
    // Each storey built on its level.
    for (size_t i = 0; i < ps.size(); ++i) {
        ps[i].level = levels[i].first;
        r.lines.push_back("storey " + std::to_string(i + 1) + " on " + levels[i].first + " (at " + fmt(levels[i].second) + "):");
        for (const auto& l : describe(as[i], mm)) r.lines.push_back("  " + l);
        for (const auto& nt : as[i].notes) r.notes.push_back("storey " + std::to_string(i + 1) + ": " + nt);
        std::string why;
        const auto ids = build(doc, ps[i], as[i], why);
        if (!why.empty()) {
            r.error = "storey " + std::to_string(i + 1) + ": " + why;
            return r;
        }
        for (const auto& [nm, id] : ids) r.made.push_back(id);
    }
    // The stairs, one a storey, and the upper floors' slabs (the stairs cut their holes).
    if (ps.size() > 1) {
        const double u0 = alongY ? first->lo.y : first->lo.x, v0 = alongY ? first->lo.x : first->lo.y;
        auto W = [&](double u, double v) { return alongY ? ON_2dPoint(v, u) : ON_2dPoint(u, v); };
        // The first riser's left end: the width lies on the stair's right (-v going +u along x; +v going +u along y).
        const ON_2dPoint s0 = alongY ? W(u0 + foot, v0 + 100 * mm) : W(u0 + foot, v0 + 100 * mm + across);
        const ON_2dPoint s1 = alongY ? W(u0 + foot + 1000 * mm, v0 + 100 * mm) : W(u0 + foot + 1000 * mm, v0 + 100 * mm + across);
        for (size_t i = 0; i + 1 < ps.size(); ++i) {
            Value sp = Value::object();
            sp.set("from_level", Value::string(levels[i].first));
            sp.set("to_level", Value::string(levels[i + 1].first));
            sp.set("width", Value::number(w));
            sp.set("shape", Value::string(sshape));
            std::string why;
            const ObjectId id = create(doc, Kind::Stair, sp, {ON_3dPoint(s0.x, s0.y, levels[i].second), ON_3dPoint(s1.x, s1.y, levels[i].second)}, &why);
            if (!id) {
                r.error = "the stair from " + levels[i].first + ": " + why;
                return r;
            }
            r.made.push_back(id);
            const auto d = dataOf(*doc.find(id));
            r.lines.push_back("stair " + std::to_string(id) + " from " + levels[i].first + " to " + levels[i + 1].first + " in " + stairRooms[i]->name + " / " +
                              (stairRooms[i + 1] ? stairRooms[i + 1]->name : std::string("?")) + ": " + fmt(d ? d->facts.num("risers", 0) : 0) + " risers of " +
                              fmt(d ? d->facts.num("riser", 0) : 0) + ", going " + fmt(d ? d->facts.num("going", 0) : 0) + ", " + sshape);
        }
        detail::Model mm2 = detail::readModel(doc, false);
        detail::resolve(mm2);
        for (size_t i = 1; i < ps.size(); ++i) {
            const detail::LevelR* L = detail::findLevel(mm2, levels[i].first);
            if (!L) continue;
            const auto outs = outerOutlines(detail::wallPlans(mm2, L->key), mm2.tol);
            if (outs.empty()) continue;
            Value sp = Value::object();
            sp.set("level", Value::string(L->name));
            sp.set("thickness", Value::number(200 * mm));
            std::string why;
            const ObjectId id = create(doc, Kind::Slab, sp, detail::at(outs.front(), L->elev), &why);
            if (!id) {
                r.notes.push_back("the floor slab of " + L->name + " could not be made: " + why);
                continue;
            }
            r.made.push_back(id);
            r.lines.push_back("slab " + std::to_string(id) + ": the floor of " + L->name + " (the stair's hole cut)");
        }
    }
    update(doc);
    for (const Programme& p : ps)
        for (const Requirement& q : check(doc, p)) r.requirements.push_back(q);
    return r;
}

}  // namespace dn::arch::layout
