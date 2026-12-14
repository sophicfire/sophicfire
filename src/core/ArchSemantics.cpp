// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35C (docs/commands/arch_objects_semantics.md): building semantics (core/ArchSemantics.h). The parts the batch 33E
// judge had (reach, room sides, the outside openings, window-to-wall, adjacency, storeys, steps, shading, grid,
// stacked) are ported from tools/eval/evallib_arch.py as they were; the judge now reads them from here.
#include "core/ArchSemantics.h"

#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <deque>
#include <limits>
#include <memory>
#include <queue>
#include <sstream>

#include "core/Document.h"
#include "core/Measure.h"
#include "core/ObjectInfo.h"

namespace dn::arch {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
const double kPi = std::acos(-1.0);

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool hasPart(const std::string& name, const std::string& part) { return lower(name).find(lower(part)) != std::string::npos; }

std::string num(double v)
{
    std::ostringstream s;
    s.precision(6);
    s << sig6(v);
    return s.str();
}

ON_2dVector compass(const std::string& side)
{
    const ON_2dVector v = compassVector(side);
    return v.IsZero() ? ON_2dVector(-1, 0) : v;
}

// Card 36A: the side an upright face looks to, in 8 compass directions (35C took only faces within a degree of N, S, E
// or W).
std::string facingOf(const ON_3dVector& n)
{
    if (std::hypot(n.x, n.y) < 1e-6) return {};
    return compass8(ON_2dVector(n.x, n.y));
}

// The opposite compass direction.
std::string opposite(const std::string& side) { return compass8(-compass(side)); }

// Along a facade looking `d`: the unit vector across it with x > 0 (or, square to x, y > 0): N and S facades run along x,
// E and W along y, as card 35C measured them.
ON_2dVector runOf(const ON_2dVector& d)
{
    ON_2dVector t(d.y, -d.x);
    if (t.x < -1e-9 || (std::abs(t.x) <= 1e-9 && t.y < 0)) t = -t;
    return t;
}

const Room* roomById(const BuildingModel& m, ObjectId id)
{
    for (const Room& r : m.rooms)
        if (r.id == id) return &r;
    return nullptr;
}
std::string roomName(const BuildingModel& m, ObjectId id)
{
    const Room* r = roomById(m, id);
    if (!r) return "outside";
    return r->name.empty() ? "id " + std::to_string(id) : r->name;
}
double planDist(const ON_3dPoint& a, const ON_3dPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

Info ids(const std::vector<ObjectId>& v)
{
    Info l = Info::listOf({});
    for (ObjectId id : v) l.list.push_back(Info::of(double(id)));
    return l;
}
Info nums(const std::vector<double>& v)
{
    Info l = Info::listOf({});
    for (double x : v) l.list.push_back(Info::of(x));
    return l;
}
Info texts(const std::vector<std::string>& v)
{
    Info l = Info::listOf({});
    for (const auto& x : v) l.list.push_back(Info::of(x));
    return l;
}

std::string openingLabel(const BuildingModel& m, int i)
{
    const Opening& op = m.openings[size_t(i)];
    std::string s = std::string(op.door ? "door " : "window ") + num(op.width) + "x" + num(op.height);
    if (!op.door) s += " sill " + num(op.sillAboveFloor);
    std::vector<std::string> sides;
    for (ObjectId id : op.low) sides.push_back(roomName(m, id));
    for (ObjectId id : op.high) sides.push_back(roomName(m, id));
    if (op.low.empty() || op.high.empty()) sides.push_back("outside");
    s += " (";
    for (size_t k = 0; k < sides.size(); ++k) s += (k ? " | " : "") + sides[k];
    return s + ")";
}

}  // namespace

// ---- Range -------------------------------------------------------------------------------------------------------------
bool Range::contains(double v) const
{
    if (lo && hi && *lo == *hi) return std::abs(v - *lo) <= 1e-6 * std::max(1.0, std::abs(*lo));
    return (!lo || v >= *lo - 1e-9) && (!hi || v <= *hi + 1e-9);
}
std::string Range::text() const
{
    if (lo && hi && *lo == *hi) return num(*lo);
    return (lo ? num(*lo) : std::string()) + ".." + (hi ? num(*hi) : std::string());
}

// ---- stairs between levels (card 36A) -----------------------------------------------------------------------------------
std::vector<StairLink> stairLinks(const BuildingModel& m)
{
    std::vector<StairLink> out;
    const double narrow = 100 * m.mm;  // a level face narrower than this is a handrail's top (as stairs() reads them)
    auto roomAt = [&](const ON_3dPoint& p, double zlo, double zhi) -> const Room* {
        const Room* best = nullptr;
        const double slack = 20 * m.mm;
        for (const Room& r : m.rooms) {
            const ON_BoundingBox& b = r.box;
            if (!b.IsValid() || b.m_min.z < zlo || b.m_min.z > zhi || !r.holds(ON_2dPoint(p.x, p.y), slack)) continue;
            if (!best || r.area < best->area) best = &r;
        }
        return best;
    };
    for (const Solid& o : m.others) {
        if (!o.box.IsValid() || o.faces.empty()) continue;
        // Tread levels, each with its plan middle (area-weighted over its faces' boxes).
        std::map<double, std::pair<ON_2dPoint, double>> levels;
        for (const Face& f : o.faces) {
            if (!f.plane || !f.box.IsValid() || f.normal.z <= 0.999) continue;
            const double sx = f.box.m_max.x - f.box.m_min.x, sy = f.box.m_max.y - f.box.m_min.y;
            if (std::min(sx, sy) < narrow) continue;
            const double z = std::round(f.box.m_min.z * 10) / 10;
            const ON_3dPoint c = f.box.Center();
            auto& [mid, w] = levels[z];
            const double a = sx * sy;
            mid = ON_2dPoint((mid.x * w + c.x * a) / (w + a), (mid.y * w + c.y * a) / (w + a));
            w += a;
        }
        if (levels.size() < 3 && !(levels.size() >= 2 && hasPart(o.name, "stair"))) continue;
        std::vector<double> zs;
        std::vector<ON_2dPoint> cs;
        for (const auto& [z, mw] : levels) zs.push_back(z), cs.push_back(mw.first);
        const double z0 = o.box.m_min.z, zTop = zs.back();
        const double meanRise = (zTop - z0) / double(zs.size());
        // Stepped onto one going before the first tread, off one going past the last (the going: the next tread's
        // distance, between 200 and 600 mm).
        auto stepPast = [&](const ON_2dPoint& from, const ON_2dPoint& to) {
            ON_2dVector u = to - from;
            double g = u.Length();
            if (g < 1e-9) return to;
            u = u / g;
            g = std::clamp(g, 200 * m.mm, 600 * m.mm);
            return to + g * u;
        };
        const ON_2dPoint foot = stepPast(cs[1], cs[0]), top = stepPast(cs[cs.size() - 2], cs.back());
        StairLink L;
        L.stair = o.id;
        L.foot = ON_3dPoint(foot.x, foot.y, z0);
        L.walk = (cs[0] - foot).Length() + (top - cs.back()).Length();
        for (size_t k = 1; k < cs.size(); ++k) L.walk += (cs[k] - cs[k - 1]).Length();
        // The room it starts in: its floor at the stair's foot; the room it comes up into: its floor at or just above
        // the top tread.
        const double slack = std::max(meanRise, 50 * m.mm);
        const Room* from = roomAt(L.foot, z0 - slack, z0 + slack);
        const Room* to = roomAt(ON_3dPoint(top.x, top.y, zTop), zTop - slack, zTop + 1.5 * slack);
        const double upper = to ? to->box.m_min.z : zTop + meanRise;
        L.top = ON_3dPoint(top.x, top.y, upper);
        L.rise = upper - z0;
        if (from) L.from = from->id;
        if (to && (!from || to->id != from->id)) L.to = to->id;
        if (!L.from) L.why = "no room at its foot";
        if (!L.to) L.why += std::string(L.why.empty() ? "" : "; ") + "no room where it comes up";
        out.push_back(L);
    }
    return out;
}

// ---- circulation -------------------------------------------------------------------------------------------------------
Circulation circulation(const BuildingModel& m, const RouteOptions& o)
{
    Circulation c;
    const double floorTol = o.floorTol.value_or(100 * m.mm);
    const ObjectId kOutside = 0;
    std::map<ObjectId, std::set<ObjectId>> links;
    links[kOutside];
    for (const Room& r : m.rooms) links[r.id];
    for (size_t i = 0; i < m.openings.size(); ++i) {
        const Opening& op = m.openings[i];
        std::vector<ObjectId> sides = op.low;
        sides.insert(sides.end(), op.high.begin(), op.high.end());
        bool doorFor = false;
        for (ObjectId id : sides)
            if (const Room* r = roomById(m, id); r && op.sill <= r->box.m_min.z + floorTol) doorFor = true;
        if (sides.empty() || !doorFor) continue;
        if ((o.doorWidth.lo || o.doorWidth.hi) && !o.doorWidth.contains(op.width)) {
            c.narrow.push_back(int(i));
            continue;
        }
        Door d;
        d.opening = int(i);
        d.rooms = sides;
        d.exit = op.low.empty() || op.high.empty();
        if (d.exit) ++c.exits;
        std::vector<ObjectId> ends = sides;
        if (d.exit) ends.push_back(kOutside);
        for (ObjectId x : ends)
            for (ObjectId y : ends)
                if (x != y) links[x].insert(y);
        c.doors.push_back(d);
    }
    // Card 36A: stairs join the room at their foot to the room they come up into.
    c.stairs = stairLinks(m);
    for (const StairLink& s : c.stairs)
        if (s.from && s.to) links[s.from].insert(s.to), links[s.to].insert(s.from);
    // Depth (fewest doors from outside) and the path that way.
    std::map<ObjectId, ObjectId> parent;
    std::map<ObjectId, int> depth{{kOutside, 0}};
    std::deque<ObjectId> todo{kOutside};
    while (!todo.empty()) {
        const ObjectId x = todo.front();
        todo.pop_front();
        for (ObjectId y : links[x]) {
            if (depth.count(y)) continue;
            depth[y] = depth[x] + 1;
            parent[y] = x;
            todo.push_back(y);
        }
    }
    for (const Room& r : m.rooms) {
        if (depth.count(r.id)) {
            c.reached.push_back(r.id);
            c.depth[r.id] = depth[r.id];
        } else {
            c.unreached.push_back(r.id);
        }
    }
    // Walking: from the exits (or the entrance room's), door to door through the rooms (straight lines in plan), to each
    // room's middle. Card 36A: a stair is two more places, its foot and its top, walked between along the stair.
    const Room* entrance = nullptr;
    if (!o.entrance.empty())
        for (const Room& r : m.rooms)
            if (hasPart(r.name, o.entrance)) {
                entrance = &r;
                break;
            }
    struct Node {
        ON_3dPoint at;
        std::vector<ObjectId> rooms;
        bool exit = false;
        int pair = -1;      // a stair's other end
        double walk = 0;    // to it, along the stair
    };
    std::vector<Node> nodes;
    for (const Door& d : c.doors) nodes.push_back({m.openings[size_t(d.opening)].centre, d.rooms, d.exit});
    for (const StairLink& s : c.stairs) {
        if (!s.from || !s.to) continue;
        const int a = int(nodes.size());
        nodes.push_back({s.foot, {s.from}, false, a + 1, s.walk});
        nodes.push_back({s.top, {s.to}, false, a, s.walk});
    }
    const size_t nd = nodes.size();
    std::vector<double> dist(nd, kInf);
    using Item = std::pair<double, size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
    auto holds = [](const Node& n, ObjectId r) { return std::find(n.rooms.begin(), n.rooms.end(), r) != n.rooms.end(); };
    for (size_t d = 0; d < nd; ++d) {
        double start = kInf;
        if (entrance) {
            if (holds(nodes[d], entrance->id)) start = nodes[d].exit ? 0.0 : planDist(entrance->box.Center(), nodes[d].at);
        } else if (nodes[d].exit) {
            start = 0;
        }
        if (start < kInf) dist[d] = start, pq.push({start, d});
    }
    while (!pq.empty()) {
        const auto [dd, d] = pq.top();
        pq.pop();
        if (dd > dist[d]) continue;
        for (size_t e = 0; e < nd; ++e) {
            if (e == d) continue;
            double step = kInf;
            if (nodes[d].pair == int(e)) step = nodes[d].walk;
            for (ObjectId r : nodes[d].rooms)
                if (holds(nodes[e], r)) step = std::min(step, planDist(nodes[d].at, nodes[e].at));
            if (step == kInf) continue;
            if (dd + step < dist[e]) dist[e] = dd + step, pq.push({dd + step, e});
        }
    }
    for (const Room& r : m.rooms) {
        if (entrance && r.id == entrance->id) {
            c.distance[r.id] = 0;
            continue;
        }
        double best = kInf;
        for (size_t d = 0; d < nd; ++d)
            if (dist[d] < kInf && holds(nodes[d], r.id)) best = std::min(best, dist[d] + planDist(nodes[d].at, r.box.Center()));
        if (best < kInf) c.distance[r.id] = best;
    }
    for (ObjectId id : c.reached) {
        std::vector<ObjectId> p;
        for (ObjectId x = id; x != kOutside; x = parent[x]) p.push_back(x);
        std::reverse(p.begin(), p.end());
        c.path[id] = p;
    }
    for (ObjectId id : c.unreached) {
        std::vector<int> miss;
        for (size_t i = 0; i < m.openings.size(); ++i) {
            const Opening& op = m.openings[i];
            if (std::find(op.low.begin(), op.low.end(), id) != op.low.end() || std::find(op.high.begin(), op.high.end(), id) != op.high.end())
                miss.push_back(int(i));
        }
        c.missingDoor[id] = miss;
    }
    return c;
}

// ---- outlook -----------------------------------------------------------------------------------------------------------
std::vector<Outlook> outlooks(const BuildingModel& m)
{
    std::vector<Outlook> out;
    for (const Room& r : m.rooms) {
        Outlook o;
        o.room = r.id;
        out.push_back(o);
    }
    auto at = [&](ObjectId id) -> Outlook* {
        for (Outlook& o : out)
            if (o.room == id) return &o;
        return nullptr;
    };
    for (size_t i = 0; i < m.openings.size(); ++i) {
        const Opening& op = m.openings[i];
        // The way through it from the low side to the high side (card 36A: a wall's own normal off the axes).
        ON_2dVector n = op.normal;
        if (!(std::hypot(n.x, n.y) > 1e-9)) n = op.axis == 1 ? ON_2dVector(0, 1) : ON_2dVector(1, 0);
        if (!op.low.empty() && op.high.empty()) {
            for (ObjectId id : op.low)
                if (Outlook* o = at(id)) o->exterior.emplace_back(int(i), compass8(n));
        } else if (!op.high.empty() && op.low.empty()) {
            for (ObjectId id : op.high)
                if (Outlook* o = at(id)) o->exterior.emplace_back(int(i), compass8(-n));
        }
    }
    static const char* const order[] = {"E", "N", "NE", "NW", "S", "SE", "SW", "W"};
    for (Outlook& o : out) {
        std::set<std::string> sides;
        for (const auto& [i, side] : o.exterior) {
            sides.insert(side);
            const Opening& op = m.openings[size_t(i)];
            if (!op.door) o.daylight = true, o.windowArea += op.area;
        }
        for (const char* s : order)
            if (sides.count(s)) o.sides += s;
        for (const std::string& s : sides)
            if (sides.count(opposite(s))) o.crossVent = true;
    }
    return out;
}

// ---- facades -----------------------------------------------------------------------------------------------------------
std::string rhythmOf(const std::vector<double>& bays, double tol)
{
    if (bays.empty()) return "single";
    double lo = kInf, hi = -kInf;
    for (double b : bays) lo = std::min(lo, b), hi = std::max(hi, b);
    if (hi - lo <= tol) return "equal";
    bool mirror = true, alternate = bays.size() >= 4;
    for (size_t i = 0; i < bays.size(); ++i) {
        if (std::abs(bays[i] - bays[bays.size() - 1 - i]) > tol) mirror = false;
        if (i + 2 < bays.size() && std::abs(bays[i] - bays[i + 2]) > tol) alternate = false;
    }
    if (mirror) return "symmetric";
    if (alternate) return "alternating";
    return "irregular";
}

std::vector<Facade> facades(const BuildingModel& m, double depth)
{
    std::vector<Facade> out;
    if (m.walls.empty() || !m.box.IsValid()) return out;
    const ON_3dPoint mid = m.box.Center();
    const double tol = 20 * m.mm;
    double zlo = kInf, zhi = -kInf;
    for (const Wall& w : m.walls)
        if (w.solid.box.IsValid()) zlo = std::min(zlo, w.solid.box.m_min.z), zhi = std::max(zhi, w.solid.box.m_max.z);
    // The storey an opening is on: the highest level at or below its sill.
    auto storeyOf = [&](const Opening& op) {
        int best = -1;
        for (size_t k = 0; k < m.levels.size(); ++k)
            if (m.levels[k].z <= op.sill + tol && (best < 0 || m.levels[k].z > m.levels[size_t(best)].z)) best = int(k);
        if (best < 0 && !m.levels.empty()) best = 0;
        return best;
    };
    // N, E, S, W always (as card 35C); NE, SE, SW, NW when walls or openings look that way (card 36A).
    for (const char* side : {"N", "E", "S", "W", "NE", "SE", "SW", "NW"}) {
        const bool main = std::string(side).size() == 1;
        Facade f;
        f.side = side;
        const ON_2dVector d = compass(side);
        f.direction = d;
        const ON_2dVector run = runOf(d);
        std::vector<std::pair<double, const Face*>> outer;
        for (const Wall& w : m.walls)
            for (const Face& fc : w.solid.faces) {
                if (!fc.plane || fc.normal.IsZero() || std::abs(fc.normal.z) > 1e-3 || facingOf(fc.normal) != side) continue;
                // A face more than a degree off the side's direction counts when it is a wall's face, not the slanted end
                // where two walls meet (a mitred corner's end is a wall's thickness wide): at least a metre along.
                const double cosOff = (fc.normal.x * d.x + fc.normal.y * d.y) / std::hypot(fc.normal.x, fc.normal.y);
                if (!main || cosOff < std::cos(kPi / 180)) {
                    const ON_2dVector along(-fc.normal.y, fc.normal.x);
                    double lo = kInf, hi = -kInf;
                    for (int k = 0; k < 4; ++k) {
                        const double u = (k & 1 ? fc.box.m_max.x : fc.box.m_min.x) * along.x + (k & 2 ? fc.box.m_max.y : fc.box.m_min.y) * along.y;
                        lo = std::min(lo, u), hi = std::max(hi, u);
                    }
                    if ((hi - lo) / along.Length() < 1000 * m.mm) continue;
                }
                const ON_3dPoint c = fc.box.Center();
                outer.emplace_back((c.x - mid.x) * d.x + (c.y - mid.y) * d.y, &fc);
            }
        double far = 0;
        if (!outer.empty()) {
            far = -kInf;
            for (const auto& [pos, fc] : outer) far = std::max(far, pos);
        }
        double runLo = kInf, runHi = -kInf;  // the facade's extent along it (for its middle off the axes)
        for (const auto& [pos, fc] : outer)
            if (pos >= far - depth) {
                f.wallArea += fc->area;
                for (int k = 0; k < 4; ++k) {
                    const double x = k & 1 ? fc->box.m_max.x : fc->box.m_min.x, y = k & 2 ? fc->box.m_max.y : fc->box.m_min.y;
                    const double u = x * run.x + y * run.y;
                    runLo = std::min(runLo, u), runHi = std::max(runHi, u);
                }
            }
        std::vector<int> mine;
        double lower = 0;
        for (size_t i = 0; i < m.openings.size(); ++i) {
            const Opening& op = m.openings[i];
            if (op.facing != side) continue;
            // Card 35D: a door or window with a room on both sides is inside the building, not on a facade (a partition's
            // door was counted in the facade it looks to).
            if (!op.low.empty() && !op.high.empty()) continue;
            mine.push_back(int(i));
            if (op.door) f.doorArea += op.area, ++f.doors;
            else f.windowArea += op.area, ++f.windows;
            if (op.centre.z < (zlo + zhi) / 2) lower += op.area;
        }
        if (!main && outer.empty() && mine.empty()) continue;
        const double open = f.windowArea + f.doorArea;
        const double total = f.wallArea + open;
        f.wwr = total > 0 ? open / total : 0;
        f.wwrWindows = f.wallArea + f.windowArea > 0 ? f.windowArea / (f.wallArea + f.windowArea) : 0;
        f.lowerShare = open > 0 ? lower / open : 0;
        // Along the facade: an opening's middle (x on N and S, y on E and W; the run's direction off the axes).
        auto colOf = [&](const Opening& op) {
            if (main && !op.angled) return (op.along[0] + op.along[1]) / 2;
            return op.centre.x * run.x + op.centre.y * run.y;
        };
        std::vector<double> along, sills;
        for (int i : mine) {
            const Opening& op = m.openings[size_t(i)];
            along.push_back(colOf(op));
            sills.push_back(op.sill);
        }
        f.columns = clusters(along, tol);
        f.rows = clusters(sills, tol);
        for (size_t k = 0; k < mine.size(); ++k) f.openingsAlong.push_back({mine[k], along[k]});
        std::sort(f.openingsAlong.begin(), f.openingsAlong.end(), [](const auto& x, const auto& y) { return x.second < y.second; });
        for (size_t k = 1; k < f.columns.size(); ++k) f.bays.push_back(f.columns[k] - f.columns[k - 1]);
        f.rhythm = mine.empty() ? "none" : rhythmOf(f.bays, tol);
        // Card 36A: storey by storey.
        std::map<int, std::vector<int>> byStorey;
        for (int i : mine) byStorey[storeyOf(m.openings[size_t(i)])].push_back(i);
        for (const auto& [lv, list] : byStorey) {
            Facade::Storey st;
            st.level = lv;
            st.name = lv >= 0 ? m.levels[size_t(lv)].name : std::string();
            st.openings = int(list.size());
            std::vector<double> a, r;
            const double floor = lv >= 0 ? m.levels[size_t(lv)].z : 0;
            for (int i : list) a.push_back(colOf(m.openings[size_t(i)])), r.push_back(m.openings[size_t(i)].sill - floor);
            st.columns = clusters(a, tol);
            st.rows = clusters(r, tol);
            f.storeys.push_back(st);
        }
        if (!mine.empty()) {
            if (!m.levels.empty()) {
                // Openings on a storey above the lowest one with openings need one in their column on a storey below.
                const int lowestStorey = byStorey.begin()->first;
                for (int i : mine) {
                    const Opening& op = m.openings[size_t(i)];
                    const int lv = storeyOf(op);
                    if (lv == lowestStorey) continue;
                    bool under = false;
                    for (int j : mine) {
                        const Opening& p = m.openings[size_t(j)];
                        if (j != i && storeyOf(p) < lv && std::abs(colOf(p) - colOf(op)) <= tol) under = true;
                    }
                    if (under) ++f.aligned;
                    else f.unaligned.push_back(i);
                }
            } else {
                // No levels: above the facade's lowest row (card 35C).
                double lowest = kInf;
                for (int i : mine) lowest = std::min(lowest, m.openings[size_t(i)].sill);
                for (int i : mine) {
                    const Opening& op = m.openings[size_t(i)];
                    if (op.sill <= lowest + tol) continue;
                    bool under = false;
                    for (int j : mine) {
                        const Opening& p = m.openings[size_t(j)];
                        if (j != i && p.head <= op.sill + tol && std::abs(colOf(p) - colOf(op)) <= tol) under = true;
                    }
                    if (under) ++f.aligned;
                    else f.unaligned.push_back(i);
                }
            }
            // Mirrored about the middle of the facade's run (the walls' box that way; off the axes, the facade's own).
            const int runAxis = std::string(side) == "N" || std::string(side) == "S" ? 0 : 1;
            const double c = main ? (m.box.m_min[runAxis] + m.box.m_max[runAxis]) / 2 : (runLo < runHi ? (runLo + runHi) / 2 : 0);
            auto posOf = [&](const Opening& op) { return main ? op.centre[runAxis] : op.centre.x * run.x + op.centre.y * run.y; };
            double worst = 0;
            for (int i : mine) {
                const Opening& op = m.openings[size_t(i)];
                double best = kInf;
                for (int j : mine) {
                    const Opening& p = m.openings[size_t(j)];
                    if (p.door != op.door) continue;
                    const double mirrored = 2 * c - posOf(op);
                    best = std::min(best, std::abs(mirrored - posOf(p)) + std::abs(op.centre.z - p.centre.z) + std::abs(op.width - p.width) +
                                              std::abs(op.height - p.height));
                }
                worst = std::max(worst, best);
            }
            f.symmetry = worst;
        }
        out.push_back(f);
    }
    return out;
}

// ---- adjacency ---------------------------------------------------------------------------------------------------------
std::vector<Adjacency> adjacency(const BuildingModel& m, const std::vector<ObjectId>& among)
{
    std::vector<Adjacency> out;
    std::vector<const Room*> rs;
    for (const Room& r : m.rooms)
        if (among.empty() || std::find(among.begin(), among.end(), r.id) != among.end()) rs.push_back(&r);
    for (size_t i = 0; i < rs.size(); ++i)
        for (size_t j = i + 1; j < rs.size(); ++j) {
            const ON_BoundingBox &a = rs[i]->box, &b = rs[j]->box;
            Adjacency p;
            p.a = rs[i]->id;
            p.b = rs[j]->id;
            p.sameLevel = std::min(a.m_max.z, b.m_max.z) - std::max(a.m_min.z, b.m_min.z) > 0;
            for (int k = 0; k < 2; ++k) {
                p.gap[k] = std::max(b.m_min[k] - a.m_max[k], a.m_min[k] - b.m_max[k]);
                p.shared[k] = std::min(a.m_max[1 - k], b.m_max[1 - k]) - std::max(a.m_min[1 - k], b.m_min[1 - k]);
            }
            for (size_t o = 0; o < m.openings.size(); ++o) {
                const Opening& op = m.openings[o];
                auto in = [](const std::vector<ObjectId>& v, ObjectId id) { return std::find(v.begin(), v.end(), id) != v.end(); };
                if ((in(op.low, p.a) && in(op.high, p.b)) || (in(op.low, p.b) && in(op.high, p.a))) p.doors.push_back(int(o));
            }
            if (!among.empty()) {
                out.push_back(p);
                continue;
            }
            // Read for the client: side by side at the same level (a wall's thickness apart at most 600 mm) sharing a side.
            bool next = false;
            for (int k = 0; k < 2; ++k)
                if (p.gap[k] >= -1e-6 && p.gap[k] <= 600 * m.mm && p.shared[k] > 0) next = true;
            if (p.sameLevel && next) out.push_back(p);
        }
    return out;
}

// ---- order -------------------------------------------------------------------------------------------------------------
std::vector<double> valuesAlong(const std::vector<Solid>& solids, int axis, const std::string& at)
{
    std::vector<double> v;
    for (const Solid& s : solids) {
        if (!s.box.IsValid()) continue;
        if (at == "min") v.push_back(s.box.m_min[axis]);
        else if (at == "max") v.push_back(s.box.m_max[axis]);
        else v.push_back((s.box.m_min[axis] + s.box.m_max[axis]) / 2);
    }
    return v;
}

GridReading gridOf(const std::vector<double>& values, double tol)
{
    GridReading g;
    g.lines = clusters(values, tol);
    for (size_t k = 1; k < g.lines.size(); ++k) g.bays.push_back(g.lines[k] - g.lines[k - 1]);
    g.rhythm = g.lines.empty() ? "none" : rhythmOf(g.bays, tol);
    return g;
}

Stacked stacked(const std::vector<Solid>& solids, double tol)
{
    Stacked s;
    std::vector<const Solid*> sel;
    for (const Solid& o : solids)
        if (o.box.IsValid()) sel.push_back(&o);
    s.count = int(sel.size());
    if (sel.empty()) return s;
    double low = kInf;
    for (const Solid* o : sel) low = std::min(low, o->box.m_min.z);
    for (const Solid* o : sel) {
        if (o->box.m_min.z <= low + tol) continue;
        const ON_3dPoint c = o->box.Center();
        bool under = false;
        for (const Solid* p : sel) {
            const ON_3dPoint pc = p->box.Center();
            if (p != o && p->box.m_max.z <= o->box.m_min.z + tol && std::abs(pc.x - c.x) <= tol && std::abs(pc.y - c.y) <= tol) under = true;
        }
        if (!under) s.lone.push_back(o->id);
    }
    return s;
}

std::vector<double> levelsOf(const std::vector<Solid>& solids, bool tops, double tol)
{
    std::vector<double> v;
    for (const Solid& s : solids)
        if (s.box.IsValid()) v.push_back(tops ? s.box.m_max.z : s.box.m_min.z);
    return clusters(v, tol);
}

// ---- stairs and ramps --------------------------------------------------------------------------------------------------
std::vector<Stair> stairs(const std::vector<Solid>& solids, bool together, double landing)
{
    std::vector<Solid> sel = solids;
    if (together && !sel.empty()) {
        Solid all;
        ON_BoundingBox box;
        for (const Solid& s : sel) {
            all.faces.insert(all.faces.end(), s.faces.begin(), s.faces.end());
            if (s.box.IsValid()) box.Union(s.box);
        }
        all.box = box;
        std::vector<ObjectId> idsAll;
        for (const Solid& s : sel) idsAll.push_back(s.id);
        sel = {all};
        std::vector<Stair> out = stairs(sel, false, landing);
        for (Stair& st : out) st.ids = idsAll;
        return out;
    }
    std::vector<Stair> out;
    for (const Solid& o : sel) {
        Stair st;
        st.ids = {o.id};
        std::map<double, std::vector<const Face*>> levels;
        // Card 35D: a level face narrower than an eighth of a landing (100 mm for the usual 800) is a handrail's top, not
        // a tread (35A's stairs with rails read 23 risers for 19).
        const double narrow = landing / 8;
        for (const Face& f : o.faces)
            if (f.plane && f.box.IsValid() && f.normal.z > 0.999 &&
                std::min(f.box.m_max.x - f.box.m_min.x, f.box.m_max.y - f.box.m_min.y) >= narrow)
                levels[std::round(f.box.m_min.z * 10) / 10].push_back(&f);
        if (levels.size() < 2 || !o.box.IsValid()) {
            st.error = std::to_string(levels.size()) + " treads";
            out.push_back(st);
            continue;
        }
        std::vector<double> zs;
        for (const auto& [z, fs] : levels) zs.push_back(z);
        double below = o.box.m_min.z;
        for (double z : zs) st.rises.push_back(z - below), below = z;
        for (size_t i = 0; i + 1 < zs.size(); ++i) {
            double g = 0;
            for (const Face* t : levels[zs[i]])
                g = std::max(g, std::min(t->box.m_max.x - t->box.m_min.x, t->box.m_max.y - t->box.m_min.y));
            if (g < landing) st.goings.push_back(g);
            else st.landings.push_back(g);
        }
        double sum = 0;
        for (double r : st.rises) sum += r;
        st.meanRise = sum / double(st.rises.size());
        st.rise = zs.back() - o.box.m_min.z;
        for (double g : st.goings) st.run += g;
        st.slope = st.run > 0 ? st.rise / st.run : 0;
        out.push_back(st);
    }
    return out;
}

std::vector<Ramp> ramps(const std::vector<Solid>& solids)
{
    std::vector<Ramp> out;
    for (const Solid& s : solids) {
        double steepest = 0;
        for (const Face& f : s.faces) {
            if (!f.plane || f.normal.z <= 0) continue;
            const double pitch = std::atan2(std::hypot(f.normal.x, f.normal.y), f.normal.z) * 180 / kPi;
            if (pitch < 1 || pitch > 20) continue;
            steepest = std::max(steepest, std::tan(pitch * kPi / 180));
        }
        if (steepest > 0) out.push_back({s.id, steepest});
    }
    return out;
}

// ---- sun and shading ---------------------------------------------------------------------------------------------------
ON_3dVector Sun::toward() const
{
    const double az = azimuth * kPi / 180, alt = altitude * kPi / 180;
    return ON_3dVector(std::sin(az) * std::cos(alt), std::cos(az) * std::cos(alt), std::sin(alt));
}

namespace {

// The deepest shade over a window (the judge's search): (depth past the glass, its underside).
std::optional<std::pair<double, double>> bestShade(const BuildingModel& m, const Opening& op, const std::vector<Solid>& shades,
                                                   const std::string& side)
{
    const int a = op.axis, bb = 1 - op.axis;
    const ON_2dVector d = compass(side);
    const double da = a == 0 ? d.x : d.y;
    const double face = da > 0 ? op.through[1] : op.through[0];
    const double one = 1 * m.mm;
    std::optional<std::pair<double, double>> best;
    for (const Solid& s : shades) {
        if (!s.box.IsValid()) continue;
        if (s.box.m_min[bb] > op.along[0] + one || s.box.m_max[bb] < op.along[1] - one || s.box.m_min.z < op.head - one) continue;
        const double depth = da > 0 ? s.box.m_max[a] - face : face - s.box.m_min[a];
        if (depth <= 0) continue;
        if (!best || depth > best->first) best = std::make_pair(depth, s.box.m_min.z);
    }
    return best;
}

}  // namespace

std::vector<Shade> shading(const BuildingModel& m, const std::vector<Solid>& shades, const std::string& side,
                           const std::vector<double>& altitudes)
{
    std::vector<Shade> out;
    for (size_t i = 0; i < m.openings.size(); ++i) {
        const Opening& op = m.openings[i];
        if (op.door || op.facing != side) continue;
        Shade s;
        s.opening = int(i);
        if (const auto best = bestShade(m, op, shades, side)) {
            s.depth = best->first;
            s.under = best->second;
            for (double alt : altitudes) {
                const double reach = *s.depth * std::tan(alt * kPi / 180);
                s.toSill.emplace_back(alt, reach >= s.under - op.sill - 1 * m.mm);
                s.shaded.emplace_back(alt, op.height > 0 ? std::max(0.0, reach - (s.under - op.head)) / op.height : 0.0);
            }
        }
        out.push_back(s);
    }
    return out;
}

std::vector<SunOnWindow> sunOnWindows(const BuildingModel& m, const std::vector<Solid>& shades, const Sun& sun)
{
    std::vector<SunOnWindow> out;
    const ON_3dVector t = sun.toward();
    for (size_t i = 0; i < m.openings.size(); ++i) {
        const Opening& op = m.openings[i];
        if (op.door || op.facing.empty()) continue;
        SunOnWindow w;
        w.opening = int(i);
        const ON_2dVector d = compass(op.facing);
        const double dot = t.x * d.x + t.y * d.y;
        w.facesSun = dot > 1e-9 && t.z > 0;
        if (!w.facesSun) {
            w.shaded = 1;
            out.push_back(w);
            continue;
        }
        w.profile = std::atan2(t.z, dot) * 180 / kPi;
        if (const auto best = bestShade(m, op, shades, op.facing); best && op.height > 0) {
            const double reach = best->first * std::tan(w.profile * kPi / 180);
            w.shaded = std::clamp((reach - (best->second - op.head)) / op.height, 0.0, 1.0);
        }
        out.push_back(w);
    }
    return out;
}

// ---- scale -------------------------------------------------------------------------------------------------------------
namespace {

bool corridorLike(const Room& r, double mm)
{
    for (const char* k : {"corridor", "passage", "hallway", "gallery", "walkway"})
        if (hasPart(r.name, k)) return true;
    return r.shortSide > 0 && r.longSide / r.shortSide >= 3 && r.shortSide <= 2400 * mm;
}

}  // namespace

std::vector<ScaleItem> scaleItems(const BuildingModel& m, const std::vector<Stair>& sts, const std::vector<Ramp>& rps)
{
    std::vector<ScaleItem> out;
    // lo, hi in millimetres (a slope: as is).
    auto add = [&](const std::string& what, const std::string& el, double v, double lo, double hi, bool length = true) {
        ScaleItem s;
        s.what = what;
        s.element = el;
        s.value = v;
        s.normal.lo = length ? lo * m.mm : lo;
        s.normal.hi = length ? hi * m.mm : hi;
        s.outside = !s.normal.contains(v);
        out.push_back(s);
    };
    for (size_t i = 0; i < m.openings.size(); ++i) {
        const Opening& op = m.openings[i];
        const std::string el = openingLabel(m, int(i));
        if (op.door) {
            add("door height", el, op.height, 2000, 2700);
            add("door width", el, op.width, 750, 2000);
        } else {
            add("window sill", el, op.sillAboveFloor, 300, 1500);
        }
    }
    for (const Room& r : m.rooms) {
        if (!r.spansLevels) add("clear height", r.name, r.height, 2400, 4500);
        if (corridorLike(r, m.mm)) add("corridor width", r.name, r.shortSide, 900, 3000);
    }
    for (const Stair& st : sts) {
        if (!st.error.empty() || st.rises.empty()) continue;
        std::string el = "stair";
        for (ObjectId id : st.ids) el += " " + std::to_string(id);
        add("stair rise", el, st.meanRise, 150, 190);
        for (double g : st.goings) {
            add("stair going", el, g, 250, 320);
            add("stair 2R+G", el, 2 * st.meanRise + g, 600, 650);
            break;  // one going is enough (equal goings); the rest are in the stair's own reading
        }
    }
    for (const Ramp& r : rps) add("ramp slope", "ramp " + std::to_string(r.id), r.slope, 0, 1.0 / 12, false);
    for (const Solid& s : m.others)
        for (const char* k : {"guard", "railing", "rail", "balustrade", "parapet", "handrail"})
            if (hasPart(s.name, k) && s.box.IsValid()) {
                add("guard height", s.name, s.box.m_max.z - s.box.m_min.z, 900, 1200);
                break;
            }
    return out;
}

// ---- composition -------------------------------------------------------------------------------------------------------
Composition composition(const BuildingModel& m)
{
    Composition c;
    ON_BoundingBox box = m.box;
    if (!box.IsValid())
        for (const Room& r : m.rooms) box.Union(r.box);
    if (box.IsValid() && (!m.rooms.empty() || !m.openings.empty())) {
        for (int axis = 0; axis < 2; ++axis) {
            const double mid = (box.m_min[axis] + box.m_max[axis]) / 2;
            double worst = 0;
            for (const Room& r : m.rooms) {
                ON_BoundingBox mb = r.box;
                mb.m_min[axis] = 2 * mid - r.box.m_max[axis];
                mb.m_max[axis] = 2 * mid - r.box.m_min[axis];
                double best = kInf;
                for (const Room& s : m.rooms) {
                    double dev = 0;
                    for (int k = 0; k < 3; ++k)
                        dev = std::max({dev, std::abs(mb.m_min[k] - s.box.m_min[k]), std::abs(mb.m_max[k] - s.box.m_max[k])});
                    best = std::min(best, dev);
                }
                worst = std::max(worst, best);
            }
            for (const Opening& op : m.openings) {
                ON_3dPoint mc = op.centre;
                mc[axis] = 2 * mid - mc[axis];
                double best = kInf;
                for (const Opening& p : m.openings)
                    if (p.door == op.door)
                        best = std::min(best, mc.DistanceTo(p.centre) + std::abs(op.width - p.width) + std::abs(op.height - p.height));
                worst = std::max(worst, best);
            }
            (axis == 0 ? c.symmetryX : c.symmetryY) = worst;
        }
    }
    double total = 0;
    for (const Level& l : m.levels) c.storeyHeights.push_back(l.height), total += l.height;
    if (c.storeyHeights.size() >= 2 && total > 0) {
        c.base = c.storeyHeights.front() / total;
        c.top = c.storeyHeights.back() / total;
        c.body = 1 - *c.base - *c.top;
    }
    double sum = 0, biggest = 0;
    auto mass = [&](const Solid& s) {
        if (!s.box.IsValid()) return;
        const ON_3dVector d = s.box.Diagonal();
        const double v = d.x * d.y * d.z;
        if (v <= 0) return;
        ++c.masses;
        sum += v;
        if (v > biggest) biggest = v, c.mainMassId = s.id;
    };
    for (const Wall& w : m.walls) mass(w.solid);
    for (const Solid& s : m.others)
        if (s.closed) mass(s);
    if (sum > 0) c.mainMass = biggest / sum;
    return c;
}

// ---- skin --------------------------------------------------------------------------------------------------------------
Skin skinOf(const Document& doc, const std::vector<ObjectId>& idList, double typeTol)
{
    Skin k;
    std::set<std::vector<long long>> types;
    double warpSum = 0;
    for (ObjectId id : idList) {
        const Object* o = doc.find(id);
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* b = o ? polysurfaceOf(*o, holder) : nullptr;
        if (!b || b->m_F.Count() != 1 || b->m_F[0].OuterLoop() == nullptr) {
            k.notPanels.push_back(id);
            continue;
        }
        std::vector<ON_3dPoint> pts;
        const ON_BrepLoop* loop = b->m_F[0].OuterLoop();
        for (int t = 0; t < loop->TrimCount(); ++t) {
            const ON_BrepTrim* tr = loop->Trim(t);
            if (!tr || tr->m_vi[0] < 0) continue;
            const ON_3dPoint p = b->m_V[tr->m_vi[0]].point;
            if (pts.empty() || pts.back().DistanceTo(p) > doc.absoluteTolerance()) pts.push_back(p);
        }
        if (pts.size() > 1 && pts.front().DistanceTo(pts.back()) <= doc.absoluteTolerance()) pts.pop_back();
        if (pts.size() != 3 && pts.size() != 4) {
            k.notPanels.push_back(id);
            continue;
        }
        std::vector<double> sides;
        for (size_t i = 0; i < pts.size(); ++i) sides.push_back(pts[i].DistanceTo(pts[(i + 1) % pts.size()]));
        double warp = 0;
        if (pts.size() == 4) {
            ON_3dVector n = ON_CrossProduct(pts[2] - pts[0], pts[3] - pts[1]);
            if (n.Unitize()) {
                const ON_3dPoint c = (pts[0] + pts[1] + pts[2] + pts[3]) / 4;
                for (const auto& p : pts) warp = std::max(warp, std::abs((p - c) * n));
            }
        }
        const double area = brepArea(*b).value;
        if (k.panels == 0) k.minSide = kInf, k.maxSide = 0, k.minArea = kInf, k.maxArea = 0;
        ++k.panels;
        for (double s : sides) k.minSide = std::min(k.minSide, s), k.maxSide = std::max(k.maxSide, s);
        k.minArea = std::min(k.minArea, area);
        k.maxArea = std::max(k.maxArea, area);
        k.maxWarp = std::max(k.maxWarp, warp);
        warpSum += warp;
        std::vector<double> key = sides;
        if (pts.size() == 4) key.push_back(pts[0].DistanceTo(pts[2])), key.push_back(pts[1].DistanceTo(pts[3]));
        std::sort(key.begin(), key.end());
        std::vector<long long> rounded;
        for (double v : key) rounded.push_back(std::llround(v / std::max(typeTol, 1e-9)));
        types.insert(rounded);
    }
    k.types = int(types.size());
    if (k.panels) k.meanWarp = warpSum / k.panels;
    return k;
}

// ---- read_building -----------------------------------------------------------------------------------------------------
const std::vector<std::string>& buildingSections()
{
    static const std::vector<std::string> s = {"summary", "levels", "rooms", "openings", "circulation", "facades", "adjacency",
                                               "order", "scale", "composition", "skin", "climate", "stairs",
                                               "components",  // card 50D: answered by the window (core/arch/PlacementIntent.h)
                                               "all"};
    return s;
}

namespace {

std::vector<Solid> solidsOf(const Document& doc, const std::vector<ObjectId>& list, bool faces)
{
    std::vector<Solid> out;
    for (ObjectId id : list)
        if (const Object* o = doc.find(id)) out.push_back(solidOf(doc, *o, faces));
    return out;
}

Info openingInfo(const BuildingModel& m, int i)
{
    const Opening& op = m.openings[size_t(i)];
    Info r = Info::mapOf();
    r.set("index", Info::of(i));
    r.set("kind", Info::of(op.door ? "door" : "window"));
    r.set("wall", Info::of(double(op.wall)));
    if (op.object) r.set("object", Info::of(double(op.object)));
    r.set("width", Info::of(op.width));
    r.set("height", Info::of(op.height));
    r.set("sill", Info::of(op.sill));
    r.set("sill_above_floor", Info::of(op.sillAboveFloor));
    r.set("head", Info::of(op.head));
    r.set("facing", Info::of(op.facing));
    std::vector<std::string> between;
    for (ObjectId id : op.low) between.push_back(roomName(m, id));
    for (ObjectId id : op.high) between.push_back(roomName(m, id));
    if (op.low.empty() || op.high.empty()) between.push_back("outside");
    r.set("between", texts(between));
    r.set("low", ids(op.low));
    r.set("high", ids(op.high));
    r.set("axis", Info::of(op.axis == 0 ? "x" : "y"));
    r.set("through", nums({op.through[0], op.through[1]}));
    r.set("along", nums({op.along[0], op.along[1]}));
    r.set("area", Info::of(op.area));
    r.set("centre", Info::of(op.centre));
    return r;
}

bool roomShown(const Room& r, const std::string& filter) { return filter.empty() || hasPart(r.name, filter); }

}  // namespace

Info readBuilding(const Document& doc, const BuildingQuery& q)
{
    BuildingModel m = recognize(doc, q.recognize);
    std::set<std::string> inc = q.include;
    if (inc.empty()) inc = {"summary", "levels", "rooms", "circulation", "facades"};
    if (inc.count("all"))
        for (const auto& s : buildingSections()) inc.insert(s);
    const double sq = m.mm > 0 ? 1e-6 / (m.mm * m.mm) : 1e-6;  // model units squared to square metres
    const int limit = std::max(1, q.limit);
    Info r = Info::mapOf();
    r.set("source", Info::of(m.source));
    r.set("units", Info::of(m.units));
    const std::vector<Outlook> outs = outlooks(m);
    auto outlookOf = [&](ObjectId id) -> const Outlook* {
        for (const Outlook& o : outs)
            if (o.room == id) return &o;
        return nullptr;
    };
    RouteOptions route = q.route;
    const Circulation circ = circulation(m, route);
    // Stairs and ramps: given, or found among the other solids (three or more tread levels; a sloping floor face).
    std::vector<Solid> stairSolids;
    if (!q.stairIds.empty()) stairSolids = solidsOf(doc, q.stairIds, true);
    else
        for (const Solid& s : m.others) {
            std::set<double> treadLevels;
            for (const Face& f : s.faces)
                if (f.plane && f.normal.z > 0.999 && f.box.IsValid()) treadLevels.insert(std::round(f.box.m_min.z * 10) / 10);
            if (treadLevels.size() >= 3 || hasPart(s.name, "stair")) stairSolids.push_back(s);
        }
    std::vector<Stair> sts = stairs(stairSolids, false, 800 * m.mm);
    std::vector<Ramp> rps = ramps(q.stairIds.empty() ? m.others : stairSolids);
    std::vector<Solid> shadeSolids = q.shades.empty() ? m.others : solidsOf(doc, q.shades, false);

    if (inc.count("summary")) {
        Info s = Info::mapOf();
        int doors = 0, windows = 0;
        double area = 0;
        for (const Opening& op : m.openings) (op.door ? doors : windows)++;
        for (const Room& rm : m.rooms) area += rm.area;
        s.set("rooms", Info::of(int(m.rooms.size())));
        s.set("walls", Info::of(int(m.walls.size())));
        s.set("doors", Info::of(doors));
        s.set("windows", Info::of(windows));
        // Card 58H (batch58_scores item 23): a BuildingFromMass building's windows are glass pieces in its walls, not
        // openings cut in them: counted apart, so "windows 0" does not contradict its windowed bays.
        {
            int glass = 0;
            double glassArea = 0;
            for (const Object& o : doc.objects()) {
                std::string part, area;
                for (const auto& [k, v] : o.userStrings) {
                    if (k == "building.part") part = v;
                    if (k == "building.area_m2") area = v;
                }
                if (part != "glass") continue;
                ++glass;
                glassArea += std::atof(area.c_str());
            }
            if (glass > 0) {
                Info gz = Info::mapOf();
                gz.set("pieces", Info::of(glass));
                if (glassArea > 0) gz.set("area_m2", Info::of(glassArea));
                gz.set("what", Info::of(std::string("BuildingFromMass glazing: its windows are glass in the walls (one piece per storey "
                                                    "and kind), not openings; 'windows' counts openings only")));
                s.set("glazing", gz);
            }
        }
        s.set("levels", Info::of(int(m.levels.size())));
        s.set("floor_area_m2", Info::of(area * sq));
        s.set("exits", Info::of(circ.exits));
        s.set("unreached", Info::of(int(circ.unreached.size())));
        if (m.box.IsValid()) s.set("walls_box", boxInfo(m.box));
        r.set("summary", s);
    }
    if (!m.notes.empty()) r.set("notes", texts(m.notes));
    if (inc.count("levels")) {
        Info l = Info::listOf({});
        for (const Level& lv : m.levels) {
            Info e = Info::mapOf();
            e.set("name", Info::of(lv.name));
            e.set("z", Info::of(lv.z));
            e.set("height", Info::of(lv.height));
            std::vector<std::string> names;
            for (ObjectId id : lv.rooms) names.push_back(roomName(m, id));
            e.set("rooms", texts(names));
            l.list.push_back(e);
        }
        r.set("levels", l);
    }
    if (inc.count("rooms")) {
        Info l = Info::listOf({});
        int n = 0;
        for (const Room& rm : m.rooms) {
            if (!roomShown(rm, q.room)) continue;
            if (n++ >= limit) break;
            Info e = Info::mapOf();
            e.set("id", Info::of(double(rm.id)));
            e.set("name", Info::of(rm.name));
            e.set("area_m2", Info::of(rm.area * sq));
            e.set("width", Info::of(rm.shortSide));
            e.set("length", Info::of(rm.longSide));
            e.set("aspect", Info::of(rm.shortSide > 0 ? rm.longSide / rm.shortSide : 0.0));
            e.set("clear_height", Info::of(rm.height));
            e.set("floor", Info::of(rm.box.m_min.z));
            if (rm.level >= 0) e.set("level", Info::of(m.levels[size_t(rm.level)].name));
            if (rm.spansLevels) e.set("double_height", Info::of(true));
            if (circ.depth.count(rm.id)) e.set("depth", Info::of(circ.depth.at(rm.id)));
            else e.set("depth", Info::of("not reached"));
            if (circ.distance.count(rm.id)) e.set("walk", Info::of(circ.distance.at(rm.id)));
            if (const Outlook* o = outlookOf(rm.id)) {
                e.set("outside", Info::of(o->sides.empty() ? "none" : o->sides));
                e.set("daylight", Info::of(o->daylight));
                e.set("cross_vent", Info::of(o->crossVent));
            }
            l.list.push_back(e);
        }
        r.set("rooms", l);
    }
    if (inc.count("openings")) {
        Info l = Info::listOf({});
        for (size_t i = 0; i < m.openings.size() && int(i) < limit; ++i) l.list.push_back(openingInfo(m, int(i)));
        r.set("openings", l);
        if (int(m.openings.size()) > limit) r.set("openings_more", Info::of(int(m.openings.size()) - limit));
    }
    if (inc.count("circulation")) {
        Info c = Info::mapOf();
        c.set("exits", Info::of(circ.exits));
        c.set("reached", ids(circ.reached));
        std::vector<std::string> un;
        for (ObjectId id : circ.unreached) un.push_back(roomName(m, id));
        c.set("unreached", texts(un));
        c.set("unreached_ids", ids(circ.unreached));
        Info doors = Info::listOf({});
        for (const Door& d : circ.doors) {
            if (int(doors.list.size()) >= limit) break;
            const Opening& op = m.openings[size_t(d.opening)];
            Info e = Info::mapOf();
            e.set("opening", Info::of(d.opening));
            if (op.object) e.set("id", Info::of(double(op.object)));  // card 37E: the door object's id
            std::vector<std::string> between;
            for (ObjectId id : d.rooms) between.push_back(roomName(m, id));
            if (d.exit) between.push_back("outside");
            e.set("between", texts(between));
            e.set("rooms", ids(d.rooms));
            e.set("exit", Info::of(d.exit));
            e.set("width", Info::of(op.width));
            doors.list.push_back(e);
        }
        c.set("doors", doors);
        if (!circ.narrow.empty()) {
            Info nl = Info::listOf({});
            for (int i : circ.narrow) nl.list.push_back(Info::of(openingLabel(m, i)));
            c.set("narrow", nl);
            Info ni = Info::listOf({});
            for (int i : circ.narrow) ni.list.push_back(Info::of(i));
            c.set("narrow_openings", ni);
        }
        Info routes = Info::listOf({});
        double far = -1;
        ObjectId farId = 0;
        for (const Room& rm : m.rooms) {
            if (!roomShown(rm, q.room) || !circ.path.count(rm.id)) continue;
            Info e = Info::mapOf();
            e.set("room", Info::of(rm.name));
            std::vector<std::string> p;
            for (ObjectId id : circ.path.at(rm.id)) p.push_back(roomName(m, id));
            e.set("path", texts(p));
            e.set("depth", Info::of(circ.depth.at(rm.id)));
            if (circ.distance.count(rm.id)) {
                e.set("walk", Info::of(circ.distance.at(rm.id)));
                if (circ.distance.at(rm.id) > far) far = circ.distance.at(rm.id), farId = rm.id;
            }
            if (int(routes.list.size()) < limit) routes.list.push_back(e);
        }
        c.set("routes", routes);
        if (!circ.stairs.empty()) {
            // Card 36A: the stairs joining levels.
            Info sl = Info::listOf({});
            for (const StairLink& st : circ.stairs) {
                Info e = Info::mapOf();
                e.set("stair", Info::of(double(st.stair)));
                e.set("from", Info::of(st.from ? roomName(m, st.from) : std::string("none")));
                e.set("to", Info::of(st.to ? roomName(m, st.to) : std::string("none")));
                e.set("walk", Info::of(st.walk));
                e.set("rise", Info::of(st.rise));
                if (!st.why.empty()) e.set("not_joined", Info::of(st.why));
                sl.list.push_back(e);
            }
            c.set("stairs", sl);
        }
        if (far >= 0) {
            Info f = Info::mapOf();
            f.set("room", Info::of(roomName(m, farId)));
            f.set("walk", Info::of(far));
            c.set("farthest", f);
        }
        if (!circ.unreached.empty()) {
            Info why = Info::listOf({});
            const std::vector<Adjacency> adj = adjacency(m);
            for (ObjectId id : circ.unreached) {
                std::string s = roomName(m, id) + ": ";
                const auto& miss = circ.missingDoor.at(id);
                if (miss.empty()) s += "no opening in its walls";
                else {
                    s += "its openings are not doors walked through (";
                    for (size_t k = 0; k < miss.size(); ++k) s += (k ? "; " : "") + openingLabel(m, miss[k]);
                    s += ")";
                }
                std::vector<std::string> next;
                for (const Adjacency& a : adj) {
                    const ObjectId other = a.a == id ? a.b : a.b == id ? a.a : 0;
                    if (other && std::find(circ.reached.begin(), circ.reached.end(), other) != circ.reached.end()) next.push_back(roomName(m, other));
                }
                if (!next.empty()) {
                    s += "; next to reached ";
                    for (size_t k = 0; k < next.size(); ++k) s += (k ? ", " : "") + next[k];
                    s += " (a door in the wall between would join it)";
                }
                why.list.push_back(Info::of(s));
            }
            c.set("why_unreached", why);
        }
        r.set("circulation", c);
    }
    if (inc.count("facades")) {
        Info l = Info::listOf({});
        for (const Facade& f : facades(m, q.facadeDepth > 0 ? q.facadeDepth : 50 * m.mm)) {
            Info e = Info::mapOf();
            e.set("side", Info::of(f.side));
            e.set("wall_area", Info::of(f.wallArea));
            e.set("window_area", Info::of(f.windowArea));
            e.set("door_area", Info::of(f.doorArea));
            e.set("windows", Info::of(f.windows));
            e.set("doors", Info::of(f.doors));
            e.set("wwr", Info::of(f.wwr));
            e.set("wwr_windows", Info::of(f.wwrWindows));
            e.set("lower_share", Info::of(f.lowerShare));
            e.set("columns", nums(f.columns));
            e.set("bays", nums(f.bays));
            e.set("rhythm", Info::of(f.rhythm));
            e.set("rows", nums(f.rows));
            e.set("aligned", Info::of(f.aligned));
            Info u = Info::listOf({});  // card 36A: always there (empty: every opening above has one under it)
            for (int i : f.unaligned) u.list.push_back(Info::of(openingLabel(m, i)));
            e.set("unaligned", u);
            if (!f.storeys.empty()) {
                Info sl = Info::listOf({});
                for (const Facade::Storey& st : f.storeys) {
                    Info x = Info::mapOf();
                    if (!st.name.empty()) x.set("level", Info::of(st.name));
                    x.set("openings", Info::of(st.openings));
                    x.set("rows", nums(st.rows));
                    x.set("columns", nums(st.columns));
                    sl.list.push_back(x);
                }
                e.set("storeys", sl);
            }
            // Card 37E: each opening on it, left to right: its object id (an opening object) or its index (a hole found in a
            // wall solid), so a window in a column is set without get_scene.
            Info ol = Info::listOf({});
            for (const auto& [i, at] : f.openingsAlong) {
                const Opening& op = m.openings[size_t(i)];
                Info x = Info::mapOf();
                if (op.object) x.set("id", Info::of(double(op.object)));
                x.set("opening", Info::of(i));
                x.set("kind", Info::of(op.door ? "door" : "window"));
                x.set("at", Info::of(at));
                x.set("width", Info::of(op.width));
                x.set("sill", Info::of(op.sill));
                ol.list.push_back(x);
            }
            e.set("openings", ol);
            if (f.side.size() > 1) e.set("direction", nums({f.direction.x, f.direction.y}));
            if (f.symmetry) e.set("symmetry", Info::of(*f.symmetry));
            l.list.push_back(e);
        }
        r.set("facades", l);
    }
    if (inc.count("adjacency")) {
        Info l = Info::listOf({});
        for (const Adjacency& a : adjacency(m, q.among)) {
            if (q.among.empty() && int(l.list.size()) >= limit) break;
            Info e = Info::mapOf();
            e.set("a", Info::of(double(a.a)));
            e.set("b", Info::of(double(a.b)));
            e.set("names", texts({roomName(m, a.a), roomName(m, a.b)}));
            e.set("same_level", Info::of(a.sameLevel));
            e.set("gap", nums({a.gap[0], a.gap[1]}));
            e.set("shared", nums({a.shared[0], a.shared[1]}));
            Info d = Info::listOf({});
            for (int i : a.doors) d.list.push_back(Info::of(i));
            e.set("doors", d);
            l.list.push_back(e);
        }
        r.set("adjacency", l);
    }
    if (inc.count("climate") || q.sun) {
        Info c = Info::mapOf();
        Info rooms = Info::listOf({});
        for (const Outlook& o : outs) {
            const Room* rm = roomById(m, o.room);
            if (!rm || !roomShown(*rm, q.room)) continue;
            if (int(rooms.list.size()) >= limit) break;
            Info e = Info::mapOf();
            e.set("room", Info::of(rm->name));
            e.set("id", Info::of(double(rm->id)));
            e.set("outside", Info::of(o.sides.empty() ? "none" : o.sides));
            e.set("daylight", Info::of(o.daylight));
            e.set("cross_vent", Info::of(o.crossVent));
            e.set("window_area_m2", Info::of(o.windowArea * sq));
            e.set("window_to_floor", Info::of(rm->area > 0 ? o.windowArea / rm->area : 0.0));
            Info ex = Info::listOf({});
            for (const auto& [i, side] : o.exterior) {
                Info x = Info::mapOf();
                x.set("opening", Info::of(i));
                x.set("side", Info::of(side));
                ex.list.push_back(x);
            }
            e.set("exterior", ex);
            rooms.list.push_back(e);
        }
        c.set("rooms", rooms);
        if (q.sun) {
            Info s = Info::mapOf();
            s.set("azimuth", Info::of(q.sun->azimuth));
            s.set("altitude", Info::of(q.sun->altitude));
            Info w = Info::listOf({});
            for (const SunOnWindow& sw : sunOnWindows(m, shadeSolids, *q.sun)) {
                if (int(w.list.size()) >= limit) break;
                Info e = Info::mapOf();
                e.set("window", Info::of(openingLabel(m, sw.opening)));
                e.set("opening", Info::of(sw.opening));
                e.set("facing", Info::of(m.openings[size_t(sw.opening)].facing));
                e.set("sun_on_it", Info::of(sw.facesSun));
                if (sw.facesSun) e.set("profile_angle", Info::of(sw.profile));
                e.set("shaded", Info::of(sw.shaded));
                w.list.push_back(e);
            }
            s.set("windows", w);
            c.set("sun", s);
        }
        r.set("climate", c);
    }
    if (inc.count("stairs")) {
        Info l = Info::listOf({});
        for (const Stair& st : sts) {
            Info e = Info::mapOf();
            e.set("ids", ids(st.ids));
            if (!st.error.empty()) {
                e.set("error", Info::of(st.error));
            } else {
                e.set("risers", Info::of(int(st.rises.size())));
                e.set("rise", Info::of(st.meanRise));
                e.set("goings", nums(st.goings));
                if (!st.landings.empty()) e.set("landings", nums(st.landings));
                e.set("rule_2r_g", st.goings.empty() ? Info::of("no goings") : Info::of(2 * st.meanRise + st.goings.front()));
                e.set("slope", Info::of(st.slope));
            }
            l.list.push_back(e);
        }
        r.set("stairs", l);
        Info rl = Info::listOf({});
        for (const Ramp& rp : rps) {
            Info e = Info::mapOf();
            e.set("id", Info::of(double(rp.id)));
            e.set("slope", Info::of(rp.slope));
            e.set("one_in", Info::of(rp.slope > 0 ? 1 / rp.slope : 0.0));
            rl.list.push_back(e);
        }
        r.set("ramps", rl);
    }
    if (inc.count("scale")) {
        Info l = Info::listOf({});
        int outside = 0, n = 0;
        for (const ScaleItem& s : scaleItems(m, sts, rps)) {
            n++;
            if (!s.outside) continue;
            ++outside;
            if (int(l.list.size()) >= limit) continue;
            Info e = Info::mapOf();
            e.set("what", Info::of(s.what));
            e.set("element", Info::of(s.element));
            e.set("value", Info::of(s.value));
            e.set("normal", Info::of(s.normal.text()));
            l.list.push_back(e);
        }
        Info s = Info::mapOf();
        s.set("measured", Info::of(n));
        s.set("outside_normal", Info::of(outside));
        s.set("items", l);
        r.set("scale", s);
    }
    if (inc.count("order")) {
        Info o = Info::mapOf();
        std::vector<Solid> cols = q.columns.empty() ? std::vector<Solid>{} : solidsOf(doc, q.columns, false);
        if (q.columns.empty())
            for (const Solid& s : m.others) {
                const double w = std::min(s.box.m_max.x - s.box.m_min.x, s.box.m_max.y - s.box.m_min.y);
                if (s.box.IsValid() && w > 0 && (s.box.m_max.z - s.box.m_min.z) / w >= 4) cols.push_back(s);
            }
        if (!cols.empty()) {
            Info g = Info::mapOf();
            g.set("count", Info::of(int(cols.size())));
            for (int axis = 0; axis < 2; ++axis) {
                const GridReading gr = gridOf(valuesAlong(cols, axis, "center"), 10 * m.mm);
                Info a = Info::mapOf();
                a.set("lines", nums(gr.lines));
                a.set("bays", nums(gr.bays));
                a.set("rhythm", Info::of(gr.rhythm));
                g.set(axis == 0 ? "x" : "y", a);
            }
            const Stacked st = stacked(cols, 10 * m.mm);
            g.set("not_over_another", ids(st.lone));
            o.set("columns", g);
        }
        Info f = Info::listOf({});
        for (const Facade& fc : facades(m, 50 * m.mm)) {
            if (fc.windows + fc.doors == 0) continue;
            Info e = Info::mapOf();
            e.set("side", Info::of(fc.side));
            e.set("columns", Info::of(int(fc.columns.size())));
            e.set("rows", Info::of(int(fc.rows.size())));
            e.set("bays", nums(fc.bays));
            e.set("rhythm", Info::of(fc.rhythm));
            e.set("aligned", Info::of(fc.aligned));
            e.set("unaligned", Info::of(int(fc.unaligned.size())));
            f.list.push_back(e);
        }
        o.set("facades", f);
        r.set("order", o);
    }
    if (inc.count("composition")) {
        const Composition c = composition(m);
        Info e = Info::mapOf();
        if (c.symmetryX) e.set("symmetry_left_right", Info::of(*c.symmetryX));
        if (c.symmetryY) e.set("symmetry_front_back", Info::of(*c.symmetryY));
        e.set("storey_heights", nums(c.storeyHeights));
        if (c.base) {
            e.set("base_share", Info::of(*c.base));
            e.set("body_share", Info::of(*c.body));
            e.set("top_share", Info::of(*c.top));
        }
        if (c.mainMass) {
            e.set("main_mass", Info::of(double(c.mainMassId)));
            e.set("main_mass_share", Info::of(*c.mainMass));
            e.set("masses", Info::of(c.masses));
        }
        r.set("composition", e);
    }
    if (inc.count("skin")) {
        std::vector<ObjectId> panelIds = q.panels;
        if (panelIds.empty())
            for (const Solid& s : m.others)
                if (hasPart(s.name, "panel")) panelIds.push_back(s.id);
        const Skin k = skinOf(doc, panelIds, 1 * m.mm);
        Info e = Info::mapOf();
        e.set("panels", Info::of(k.panels));
        if (k.panels) {
            e.set("side_min", Info::of(k.minSide));
            e.set("side_max", Info::of(k.maxSide));
            e.set("area_min", Info::of(k.minArea));
            e.set("area_max", Info::of(k.maxArea));
            e.set("warp_max", Info::of(k.maxWarp));
            e.set("warp_mean", Info::of(k.meanWarp));
            e.set("types", Info::of(k.types));
        }
        if (!k.notPanels.empty()) e.set("not_panels", ids(k.notPanels));
        if (panelIds.empty()) e.set("note", Info::of("no panels: give panels=[ids] (or name them 'Panel ...')"));
        r.set("skin", e);
    }
    // Readings of chosen objects (the judge's storeys, grid, stacked, steps, shading).
    if (q.levels) {
        const std::vector<Solid> sel = solidsOf(doc, q.levels->ids, false);
        r.set("levels_of", nums(levelsOf(sel, q.levels->at == "max", q.levels->tol)));
    }
    if (q.grid) {
        const std::vector<Solid> sel = solidsOf(doc, q.grid->ids, false);
        const GridReading g = gridOf(valuesAlong(sel, q.grid->axis, q.grid->at), q.grid->tol);
        Info e = Info::mapOf();
        e.set("lines", nums(g.lines));
        e.set("bays", nums(g.bays));
        e.set("rhythm", Info::of(g.rhythm));
        r.set("grid", e);
    }
    if (q.stacked) {
        const Stacked s = stacked(solidsOf(doc, q.stacked->ids, false), q.stacked->tol);
        Info e = Info::mapOf();
        e.set("count", Info::of(s.count));
        Info lone = Info::listOf({});
        for (ObjectId id : s.lone) {
            Info x = Info::mapOf();
            x.set("id", Info::of(double(id)));
            if (const Object* o = doc.find(id)) x.set("centre", Info::of(objectBox(doc, *o).Center()));
            lone.list.push_back(x);
        }
        e.set("lone", lone);
        r.set("stacked", e);
    }
    if (q.stairs) {
        Info l = Info::listOf({});
        for (const Stair& st : stairs(solidsOf(doc, q.stairs->ids, true), q.stairs->together, q.stairs->landing)) {
            Info e = Info::mapOf();
            e.set("ids", ids(st.ids));
            if (!st.error.empty()) e.set("error", Info::of(st.error));
            e.set("rises", nums(st.rises));
            e.set("goings", nums(st.goings));
            e.set("landings", nums(st.landings));
            e.set("mean_rise", Info::of(st.meanRise));
            e.set("slope", Info::of(st.slope));
            l.list.push_back(e);
        }
        r.set("stairs_of", l);
    }
    if (q.shadingSide) {
        Info l = Info::listOf({});
        for (const Shade& s : shading(m, shadeSolids, *q.shadingSide, q.altitudes)) {
            Info e = Info::mapOf();
            e.set("opening", Info::of(s.opening));
            e.set("window", Info::of(openingLabel(m, s.opening)));
            if (s.depth) {
                e.set("depth", Info::of(*s.depth));
                e.set("under", Info::of(s.under));
                Info sh = Info::listOf({});
                for (size_t k = 0; k < s.shaded.size(); ++k) {
                    Info x = Info::mapOf();
                    x.set("altitude", Info::of(s.shaded[k].first));
                    x.set("shaded", Info::of(s.shaded[k].second));
                    x.set("to_sill", Info::of(s.toSill[k].second));
                    sh.list.push_back(x);
                }
                e.set("sun", sh);
            } else {
                e.set("depth", Info());
            }
            l.list.push_back(e);
        }
        r.set("shading", l);
    }
    return r;
}

// ---- check's building requirements -------------------------------------------------------------------------------------
std::vector<BuildingCheckRow> buildingChecks(const Document& doc, const BuildingRequirements& q, std::string& error)
{
    std::vector<BuildingCheckRow> rows;
    const BuildingModel m = recognize(doc, q.recognize);
    if (m.rooms.empty() && m.walls.empty()) {
        error = "building: no rooms and no walls found (rooms are closed solids named 'Room <name>'; walls are solids with "
                "openings cut through them; or give building={\"rooms\": [ids], \"walls\": [ids]}).";
        return rows;
    }
    const double sq = m.mm > 0 ? 1e-6 / (m.mm * m.mm) : 1e-6;
    const Circulation c = circulation(m, q.route);
    auto add = [&](const std::string& req, bool pass, const std::string& summary, Info extra = Info::mapOf()) {
        BuildingCheckRow r;
        r.row = Info::mapOf();
        r.row.set("check", Info::of("building"));
        r.row.set("requirement", Info::of(req));
        for (auto& [k, v] : extra.map) r.row.set(k, v);
        r.row.set("summary", Info::of(summary));
        r.pass = pass;
        r.failLine = "building " + req + ": " + summary;
        rows.push_back(std::move(r));
    };
    auto names = [&](const std::vector<ObjectId>& v) {
        std::string s;
        for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + roomName(m, v[i]);
        return s;
    };
    auto picked = [&](const std::vector<std::string>& parts, auto&& pred) {
        std::vector<ObjectId> bad;
        int n = 0;
        for (const Room& rm : m.rooms) {
            bool in = parts.empty();
            for (const auto& p : parts) in = in || hasPart(rm.name, p);
            if (!in) continue;
            ++n;
            if (!pred(rm)) bad.push_back(rm.id);
        }
        return std::make_pair(n, bad);
    };
    if (q.reach) {
        std::string s = std::to_string(c.reached.size()) + " of " + std::to_string(m.rooms.size()) + " rooms reached from outside through doors";
        for (ObjectId id : c.unreached) {
            s += "; " + roomName(m, id) + " not reached";
            const auto& miss = c.missingDoor.at(id);
            if (miss.empty()) s += " (no opening in its walls)";
            else {
                s += " (its openings: ";
                for (size_t k = 0; k < miss.size(); ++k) s += (k ? "; " : "") + openingLabel(m, miss[k]);
                s += ")";
            }
        }
        Info e = Info::mapOf();
        e.set("unreached", ids(c.unreached));
        add("reach", c.unreached.empty() && !m.rooms.empty(), s, e);
    }
    if (q.exits) add("exits", q.exits->contains(c.exits), std::to_string(c.exits) + " doors to the outside, want " + q.exits->text());
    if (q.doorWidth) {
        std::vector<std::string> bad;
        for (const Door& d : c.doors)
            if (!q.doorWidth->contains(m.openings[size_t(d.opening)].width)) bad.push_back(openingLabel(m, d.opening));
        for (int i : c.narrow)
            if (!q.doorWidth->contains(m.openings[size_t(i)].width)) bad.push_back(openingLabel(m, i));
        std::string s = std::to_string(c.doors.size() + c.narrow.size()) + " doors, width " + q.doorWidth->text();
        for (const auto& b : bad) s += "; " + b;
        add("door_width", bad.empty(), s);
    }
    if (q.maxDistance) {
        double far = 0;
        ObjectId id = 0;
        for (const auto& [rid, d] : c.distance)
            if (d > far) far = d, id = rid;
        const bool ok = c.unreached.empty() && far <= *q.maxDistance + 1e-9;
        add("max_distance", ok, "farthest walk " + num(far) + (id ? " (to " + roomName(m, id) + ")" : "") + ", at most " + num(*q.maxDistance) +
                                    (c.unreached.empty() ? "" : "; " + std::to_string(c.unreached.size()) + " rooms not reached"));
    }
    if (q.corridorWidth) {
        std::vector<std::string> bad;
        int n = 0;
        for (const Room& rm : m.rooms)
            if (corridorLike(rm, m.mm)) {
                ++n;
                if (!q.corridorWidth->contains(rm.shortSide)) bad.push_back(rm.name + " " + num(rm.shortSide));
            }
        std::string s = std::to_string(n) + " corridors, width " + q.corridorWidth->text();
        for (const auto& b : bad) s += "; " + b;
        add("corridor_width", bad.empty() && n > 0, n ? s : "no corridor (a room named corridor / passage / hallway, or long and thin)");
    }
    std::vector<Solid> stairSolids;
    for (const Solid& s : m.others) {
        std::set<double> lv;
        for (const Face& f : s.faces)
            if (f.plane && f.normal.z > 0.999 && f.box.IsValid()) lv.insert(std::round(f.box.m_min.z * 10) / 10);
        if (lv.size() >= 3 || hasPart(s.name, "stair")) stairSolids.push_back(s);
    }
    const std::vector<Stair> sts = stairs(stairSolids, false, 800 * m.mm);
    const std::vector<Ramp> rps = ramps(m.others);
    if (q.maxSlope) {
        std::vector<std::string> bad;
        int n = 0;
        for (const Stair& st : sts)
            if (st.error.empty()) {
                ++n;
                if (st.slope > *q.maxSlope + 1e-9) bad.push_back("stair " + std::to_string(st.ids.front()) + " " + num(st.slope));
            }
        for (const Ramp& r : rps) {
            ++n;
            if (r.slope > *q.maxSlope + 1e-9) bad.push_back("ramp " + std::to_string(r.id) + " " + num(r.slope));
        }
        std::string s = std::to_string(n) + " stairs and ramps, slope at most " + num(*q.maxSlope);
        for (const auto& b : bad) s += "; " + b;
        add("max_slope", bad.empty() && n > 0, n ? s : "no stair or ramp found");
    }
    if (!q.wwr.empty()) {
        const std::vector<Facade> fs = facades(m, 50 * m.mm);
        for (const auto& [side, want] : q.wwr) {
            const Facade* f = nullptr;
            for (const Facade& x : fs)
                if (x.side == side) f = &x;
            if (!f) {
                add("wwr " + side, false, "no facade " + side + " (no walls)");
                continue;
            }
            Info e = Info::mapOf();
            e.set("wwr", Info::of(f->wwr));
            add("wwr " + side, want.contains(f->wwr), "window-to-wall " + side + " " + num(f->wwr) + " (openings " + num((f->windowArea + f->doorArea) * sq) +
                                                         " m2 of " + num((f->wallArea + f->windowArea + f->doorArea) * sq) + " m2), want " + want.text(), e);
        }
    }
    if (q.maxSymmetry) {
        const Composition comp = composition(m);
        const std::optional<double> d = q.symmetryAxis == "y" ? comp.symmetryY : comp.symmetryX;
        add("symmetry", d && *d <= *q.maxSymmetry + 1e-9,
            d ? "plan symmetry deviation " + num(*d) + (q.symmetryAxis == "y" ? " front to back" : " left to right") + ", at most " + num(*q.maxSymmetry)
              : "nothing to mirror");
    }
    if (q.scale) {
        std::vector<std::string> bad;
        int n = 0;
        for (const ScaleItem& s : scaleItems(m, sts, rps)) {
            ++n;
            if (s.outside) bad.push_back(s.what + " " + num(s.value) + " (" + s.element + ", normal " + s.normal.text() + ")");
        }
        std::string s = std::to_string(n) + " sizes measured, " + std::to_string(bad.size()) + " outside the normal range";
        for (size_t i = 0; i < bad.size() && i < 12; ++i) s += "; " + bad[i];
        add("scale", bad.empty(), s);
    }
    const std::vector<Outlook> outs = outlooks(m);
    auto outlookOf = [&](ObjectId id) -> const Outlook* {
        for (const Outlook& o : outs)
            if (o.room == id) return &o;
        return nullptr;
    };
    if (q.crossVent) {
        const auto [n, bad] = picked(*q.crossVent, [&](const Room& rm) { const Outlook* o = outlookOf(rm.id); return o && o->crossVent; });
        std::string s = std::to_string(n - int(bad.size())) + " of " + std::to_string(n) + " rooms cross-ventilated (openings to the outside on two opposite sides)";
        for (ObjectId id : bad) s += "; " + roomName(m, id) + " open to " + (outlookOf(id) && !outlookOf(id)->sides.empty() ? outlookOf(id)->sides : "none");
        add("cross_vent", bad.empty() && n > 0, s);
    }
    if (q.daylight) {
        const auto [n, bad] = picked(*q.daylight, [&](const Room& rm) { const Outlook* o = outlookOf(rm.id); return o && o->daylight; });
        std::string s = std::to_string(n - int(bad.size())) + " of " + std::to_string(n) + " rooms with a window to the outside";
        if (!bad.empty()) s += "; none in " + names(bad);
        add("daylight", bad.empty() && n > 0, s);
    }
    for (const auto& [part, want] : q.depth) {
        const auto [n, bad] = picked({part}, [&](const Room& rm) { return c.depth.count(rm.id) && want.contains(c.depth.at(rm.id)); });
        std::string s = std::to_string(n) + " rooms named *" + part + "*, depth from outside " + want.text();
        for (ObjectId id : bad) s += "; " + roomName(m, id) + " " + (c.depth.count(id) ? std::to_string(c.depth.at(id)) : std::string("not reached"));
        add("depth " + part, bad.empty() && n > 0, s);
    }
    for (const auto& [part, want] : q.area) {
        const auto [n, bad] = picked({part}, [&](const Room& rm) { return want.contains(rm.area * sq); });
        std::string s = std::to_string(n) + " rooms named *" + part + "*, area " + want.text() + " m2";
        for (ObjectId id : bad) s += "; " + roomName(m, id) + " " + num(roomById(m, id)->area * sq) + " m2";
        add("area " + part, bad.empty() && n > 0, s);
    }
    if (q.clearHeight) {
        const auto [n, bad] = picked({}, [&](const Room& rm) { return q.clearHeight->contains(rm.height); });
        std::string s = std::to_string(n) + " rooms, clear height " + q.clearHeight->text();
        for (ObjectId id : bad) s += "; " + roomName(m, id) + " " + num(roomById(m, id)->height);
        add("clear_height", bad.empty() && n > 0, s);
    }
    if (rows.empty() && !q.clashes)
        error = "building: give a requirement (clashes, exits, door_width, max_distance, corridor_width, max_slope, wwr, max_symmetry, "
                "scale, cross_vent, daylight, depth, area, clear_height).";
    return rows;
}

}  // namespace dn::arch
