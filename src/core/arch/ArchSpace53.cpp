// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 53E (docs/commands/batch53_plan.md, "53E" item 1): card 72F's space graph from the architecture objects
// (core/SpaceGraph.h, setSpaceSource). When the model has batch 53's objects (columns, beams, railings, curtain walls) or
// rooms ArchFromBuilding made, the cells are card 35A's rooms (as the rooms way reads them, with their doors, windows
// and stairs), and to them:
//   - each curtain wall gives every room behind it a window to the outside, as wide as the room runs along it;
//   - rooms made from a building by rule get the doors the rule leaves (each flat to the corridor or lobby it touches,
//     each core to the rooms of its storey it touches) and a way in on the ground storey, as card 72F assumes for the
//     rule's building itself;
//   - the columns and beams are said in the notes, room by room.
// The source is called "objects" (relations kind=spaces source=objects). Our own code.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>

#include "core/Document.h"
#include "core/SpaceGraph.h"
#include "core/arch/ArchFromBuilding.h"
#include "core/arch/ArchObject.h"

namespace dn::arch {

namespace {

namespace sp = dn::space;

std::string userString(const Object& o, const char* k)
{
    for (const auto& [a, b] : o.userStrings)
        if (a == k) return b;
    return {};
}

bool inPlan(const std::vector<sp::Region>& plan, const ON_2dPoint& p)
{
    for (const sp::Region& r : plan) {
        if (!dn::urban::inRing(r.outer, p)) continue;
        bool hole = false;
        for (const auto& h : r.holes) hole = hole || dn::urban::inRing(h, p);
        if (!hole) return true;
    }
    return false;
}

bool circulation(const std::string& use)
{
    for (const char* w : {"corridor", "lobby", "hall", "circulation", "landing", "stair"})
        if (use.find(w) != std::string::npos) return true;
    return false;
}

bool objectsSource(const Document& doc, const sp::DocOptions& o, std::vector<sp::CellIn>& cells, std::vector<sp::OpeningIn>& openings, std::string& source,
                   std::vector<std::string>& notes)
{
    thread_local bool busy = false;
    if (busy) return false;
    std::vector<const Object*> curtains, columns, beams, railings;
    std::set<ObjectId> converted;
    bool rooms = false;
    for (const Object& x : doc.objects()) {
        switch (kindOf(x)) {
        case Kind::CurtainWall: curtains.push_back(&x); break;
        case Kind::Column: columns.push_back(&x); break;
        case Kind::Beam: beams.push_back(&x); break;
        case Kind::Railing: railings.push_back(&x); break;
        case Kind::Room:
            rooms = true;
            if (!userString(x, "arch.from_building").empty()) converted.insert(x.id);
            break;
        default: break;
        }
    }
    if (!rooms || (curtains.empty() && columns.empty() && beams.empty() && railings.empty() && converted.empty())) return false;
    // The rooms as the rooms way reads them (their doors, windows and stairs given), then what the objects add.
    busy = true;
    sp::DocOptions r = o;
    r.from = "rooms";
    std::string err;
    const sp::Graph g = sp::graphOf(doc, r, err);
    busy = false;
    if (g.cells.empty()) return false;
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    for (const sp::Cell& c : g.cells) {
        sp::CellIn x;
        x.name = c.name, x.function = c.function, x.kind = c.kind, x.plan = c.plan, x.z0 = c.z0, x.z1 = c.z1, x.area = c.area, x.source = c.source;
        cells.push_back(std::move(x));
    }
    bool doorOut = false;
    for (const sp::Opening& op : g.openings) {
        if (op.assumed) continue;
        sp::OpeningIn x;
        x.kind = op.kind, x.at = op.at, x.width = op.width, x.a = op.a, x.b = op.b, x.walk = op.walk, x.source = op.source, x.name = op.name;
        if (op.kind == sp::OpeningKind::Stair) x.to = op.to;
        doorOut = doorOut || (op.kind == sp::OpeningKind::Door && (op.a < 0 || op.b < 0));
        openings.push_back(x);
    }
    const int n = int(cells.size());
    auto sameLevel = [&](int a, int b) { return std::abs(cells[size_t(a)].z0 - cells[size_t(b)].z0) < 0.5 * M; };
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    };

    // ---- the rule's doors for rooms made from its building
    int assumedDoors = 0;
    if (!converted.empty()) {
        for (int a = 0; a < n; ++a) {
            if (!converted.count(cells[size_t(a)].source)) continue;
            const std::string ua = lower(cells[size_t(a)].function);
            const bool coreA = ua == "core", circA = circulation(ua);
            for (int b = a + 1; b < n; ++b) {
                if (!converted.count(cells[size_t(b)].source) || !sameLevel(a, b)) continue;
                const std::string ub = lower(cells[size_t(b)].function);
                const bool coreB = ub == "core", circB = circulation(ub);
                // A flat (or a floor) to a corridor or lobby; a core to whatever it touches.
                if (!(coreA || coreB || circA != circB)) continue;
                sp::OpeningIn d;
                d.kind = sp::OpeningKind::Door, d.a = a, d.b = b, d.at = ON_3dPoint::UnsetPoint, d.width = 0.9 * M, d.name = "assumed door", d.ifShared = true;
                openings.push_back(d);
                ++assumedDoors;
            }
        }
        if (!doorOut) {
            // The way in: the ground storey's largest corridor or lobby (else its largest room).
            double z = 1e300;
            for (int c = 0; c < n; ++c)
                if (converted.count(cells[size_t(c)].source)) z = std::min(z, cells[size_t(c)].z0);
            int best = -1;
            for (int c = 0; c < n; ++c) {
                if (!converted.count(cells[size_t(c)].source) || std::abs(cells[size_t(c)].z0 - z) > 0.5 * M) continue;
                const std::string u = lower(cells[size_t(c)].function);
                if (u == "core") continue;
                auto score = [&](int k) { return (circulation(lower(cells[size_t(k)].function)) ? 1e12 : 0) + g.cells[size_t(k)].area; };
                if (best < 0 || score(c) > score(best)) best = c;
            }
            if (best >= 0) {
                sp::OpeningIn d;
                d.kind = sp::OpeningKind::Door, d.a = best, d.b = -1, d.at = ON_3dPoint::UnsetPoint, d.width = 1.8 * M, d.name = "assumed entrance";
                openings.push_back(d);
            }
        }
    }

    // ---- curtain walls: a window for each room behind
    int cwWindows = 0;
    for (const Object* cw : curtains) {
        const auto d = dataOf(*cw);
        if (!d || d->pts.size() < 2) continue;
        const double base = d->facts.num("base", d->pts[0].z), top = d->facts.num("top", base + 3 * M);
        std::vector<std::pair<ON_2dPoint, ON_2dPoint>> segs;
        for (size_t i = 0; i + 1 < d->pts.size(); ++i) segs.push_back({ON_2dPoint(d->pts[i].x, d->pts[i].y), ON_2dPoint(d->pts[i + 1].x, d->pts[i + 1].y)});
        const json::Value* closed = d->params.get("closed");
        if (closed && closed->b && d->pts.size() > 2) segs.push_back({ON_2dPoint(d->pts.back().x, d->pts.back().y), ON_2dPoint(d->pts[0].x, d->pts[0].y)});
        const double step = 0.25 * M, near = 0.6 * M;
        for (int c = 0; c < n; ++c) {
            const sp::CellIn& C = cells[size_t(c)];
            if (C.z0 < base - 0.5 * M || C.z0 > top - 1.0 * M) continue;
            double along = 0;
            std::vector<ON_2dPoint> on;
            for (const sp::Region& reg : C.plan) {
                const auto& ring = reg.outer;
                for (size_t i = 0; i < ring.size(); ++i) {
                    const ON_2dPoint a = ring[i], b = ring[(i + 1) % ring.size()];
                    const double L = (b - a).Length();
                    const int k = std::max(1, int(L / step));
                    for (int j = 0; j < k; ++j) {
                        const ON_2dPoint p = a + (b - a) * ((j + 0.5) / k);
                        double dist = 1e300;
                        for (const auto& [s0, s1] : segs) dist = std::min(dist, dn::urban::distToSegment(p, s0, s1));
                        if (dist <= near) {
                            on.push_back(p);
                            along += L / k;
                        }
                    }
                }
            }
            if (along < 0.5 * M || on.empty()) continue;
            const ON_2dPoint mid = on[on.size() / 2];
            sp::OpeningIn w;
            w.kind = sp::OpeningKind::Window, w.a = c, w.b = -1, w.at = ON_3dPoint(mid.x, mid.y, C.z0), w.width = along, w.height = std::max(0.0, C.z1 - C.z0);
            w.source = cw->id, w.name = cw->name;
            openings.push_back(w);
            ++cwWindows;
        }
    }

    // ---- the windows that stay pieces (the rule's glass): each pane a window of the room whose outline it stands on
    int paneWindows = 0;
    if (!converted.empty()) {
        std::vector<bool> lit(size_t(n), false);
        for (const sp::OpeningIn& op : openings)
            if (op.kind == sp::OpeningKind::Window && op.a >= 0) lit[size_t(op.a)] = true;
        for (const Object& x : doc.objects()) {
            if (userString(x, "building.part") != "glass" || userString(x, "building.kind").rfind("curtain", 0) == 0) continue;
            const ON_Brep* b = ON_Brep::Cast(x.geometry.get());
            if (!b) continue;
            for (int f = 0; f < b->m_F.Count(); ++f) {
                ON_BoundingBox fb = b->m_F[f].BoundingBox();
                const ON_3dVector d = fb.m_max - fb.m_min;
                const double w = std::max(d.x, d.y);
                if (w < 0.3 * M || d.z < 0.3 * M) continue;
                const ON_3dPoint cpt = fb.Center();
                const ON_2dPoint p(cpt.x, cpt.y);
                int best = -1;
                double bd = 0.8 * M;
                for (int c = 0; c < n; ++c) {
                    const sp::CellIn& C = cells[size_t(c)];
                    if (!converted.count(C.source) || lit[size_t(c)] || cpt.z < C.z0 || cpt.z > C.z1) continue;
                    for (const sp::Region& reg : C.plan)
                        if (const double dd = dn::urban::distToRing(reg.outer, p); dd < bd) bd = dd, best = c;
                }
                if (best < 0) continue;
                sp::OpeningIn win;
                win.kind = sp::OpeningKind::Window, win.a = best, win.b = -1, win.at = ON_3dPoint(cpt.x, cpt.y, fb.m_min.z), win.width = w, win.height = d.z;
                win.source = x.id, win.name = "window (piece)";
                openings.push_back(win);
                ++paneWindows;
            }
        }
    }

    // ---- columns and beams, room by room, in the notes
    std::map<int, int> colsIn;
    for (const Object* x : columns) {
        const auto d = dataOf(*x);
        if (!d || d->pts.empty()) continue;
        const ON_2dPoint p(d->pts[0].x, d->pts[0].y);
        for (int c = 0; c < n; ++c)
            if (std::abs(cells[size_t(c)].z0 - d->pts[0].z) < 0.6 * M && inPlan(cells[size_t(c)].plan, p)) {
                ++colsIn[c];
                break;
            }
    }
    std::vector<std::pair<int, int>> most(colsIn.begin(), colsIn.end());
    std::sort(most.begin(), most.end(), [](auto& a, auto& b) { return a.second > b.second; });
    std::string line;
    for (size_t i = 0; i < most.size() && i < 8; ++i)
        line += (i ? ", " : "") + cells[size_t(most[i].first)].name + " " + std::to_string(most[i].second);
    notes.push_back("objects: " + std::to_string(columns.size()) + " columns (in " + std::to_string(colsIn.size()) + " rooms), " + std::to_string(beams.size()) +
                    " beams, " + std::to_string(railings.size()) + " railings, " + std::to_string(curtains.size()) + " curtain walls (" +
                    std::to_string(cwWindows) + " rooms' windows)" + (assumedDoors ? ", " + std::to_string(assumedDoors) + " doors assumed as the rule leaves them" : std::string()) +
                    (paneWindows ? ", " + std::to_string(paneWindows) + " panes of the building's glass as windows" : std::string()));
    if (!line.empty()) notes.push_back("columns by room (most first): " + line);
    source = "objects";
    return true;
}

}  // namespace

void installSpaceSource53() { sp::setSpaceSource(objectsSource); }

}  // namespace dn::arch
