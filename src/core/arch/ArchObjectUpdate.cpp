// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A: architecture objects following what they hang on (core/arch/ArchObject.h, update()), at the end of every
// undo step.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/History.h"
#include "core/Tr.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObjectModel.h"
#include "core/arch/ArchObjects53.h"
#include "core/arch/Floors.h"

namespace dn::arch {

using namespace detail;

namespace {

bool g_busy = false;

std::string number(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

// The numbers of `after` that differ from `before`.
void factChanges(const std::string& who, const json::Value& before, const json::Value& after, std::vector<std::string>& out)
{
    for (const auto& [k, v] : after.fields) {
        const json::Value* b = before.get(k);
        if (!b || !b->isNumber() || !v.isNumber()) continue;
        if (std::abs(b->n - v.n) <= 1e-6 * std::max(1.0, std::abs(b->n))) continue;
        out.push_back(who + " " + k + ": " + number(b->n) + " -> " + number(v.n));
    }
}

bool sameParams(const Data& a, const Data& b) { return json::write(a.params) == json::write(b.params); }

struct Busy {
    Busy() { g_busy = true; }
    ~Busy() { g_busy = false; }
};

}  // namespace

Report update(Document& doc)
{
    Report rep;
    if (g_busy) return rep;
    Busy busy;
    Model m = readModel(doc, true);
    if (m.items.empty()) {
        floors::recut(doc, m, rep);  // card 51A: low-headroom marks left by deleted floors go
        return rep;
    }
    const double tol = m.tol;
    // A level moved up or down: the level below it still reaches it (its storey height follows).
    for (Item& it : m.items) {
        if (it.d.kind != Kind::Level || !it.before.moved) continue;
        const double was = num(it.before, "elevation", 0), now = num(it.d, "elevation", 0);
        if (std::abs(was - now) <= tol) continue;
        for (Item& o : m.items) {
            if (&o == &it || o.d.kind != Kind::Level || o.before.moved) continue;
            const double e = num(o.d, "elevation", 0), st = num(o.d, "storey_height", 0);
            if (std::abs(e + st - was) <= tol * 10 && now - e > tol) o.d.params.set("storey_height", json::Value::number(now - e));
        }
    }
    // A wall moved on its own: the walls joined to it stay joined (their ends at its corners go with it, a wall
    // ending on its side is made longer or shorter to reach it).
    {
        const double jt = std::max(10 * tol, mm(doc, 1));
        for (Item& w : m.items) {
            if (w.d.kind != Kind::Wall || !w.before.moved || w.d.pts.size() < 2) continue;
            const json::Value* e = w.before.facts.get("ends");
            if (!e || !e->isArray() || e->items.size() != 4) continue;
            const ON_2dPoint A(e->items[0].n, e->items[1].n), B(e->items[2].n, e->items[3].n);
            const ON_2dPoint A2(w.d.pts[0].x, w.d.pts[0].y), B2(w.d.pts[1].x, w.d.pts[1].y);
            const ON_2dVector u = B - A, u2 = B2 - A2;
            if (u.Length() <= tol || u2.Length() <= tol) continue;
            const double len = u.Length(), t = std::max(num(w.d, "thickness", 0), jt);
            const ON_2dVector un = u / len, nn(-un.y, un.x);
            for (Item& x : m.items) {
                if (&x == &w || x.d.kind != Kind::Wall || x.before.moved || x.d.pts.size() < 2) continue;
                if (str(x.d, "level") != str(w.d, "level")) continue;
                for (int k = 0; k < 2; ++k) {
                    ON_3dPoint& P = x.d.pts[size_t(k)];
                    const ON_2dPoint p(P.x, P.y), q(x.d.pts[size_t(1 - k)].x, x.d.pts[size_t(1 - k)].y);
                    ON_2dPoint to = p;
                    if (p.DistanceTo(A) <= jt) to = A2;
                    else if (p.DistanceTo(B) <= jt) to = B2;
                    else {
                        const double s = (p - A) * un, h = (p - A) * nn;
                        if (s <= jt || s >= len - jt || std::abs(h) > t / 2 + jt) continue;
                        // Along its own line to the moved wall's line.
                        const ON_2dVector v = p - q;
                        const double den = v.x * u2.y - v.y * u2.x;
                        if (std::abs(den) < 1e-9 * v.Length() * u2.Length()) continue;
                        const double r = ((A2.x - q.x) * u2.y - (A2.y - q.y) * u2.x) / den;
                        to = q + r * v;
                    }
                    if (to.DistanceTo(p) > tol) P = ON_3dPoint(to.x, to.y, P.z);
                }
            }
        }
    }
    // Card 51A: floors cut out of masses follow their masses and levels (cut again before the rest is worked out, so
    // rooms on them see the new outlines).
    floors::recut(doc, m, rep);
    resolve(m);
    notes53(m, rep.notes);  // batch 53: beams whose columns went, railings whose host went ...
    std::set<size_t> gone;
    auto removeItem = [&](size_t i) {
        doc.remove(m.items[i].id);
        rep.removed.push_back(m.items[i].id);
        gone.insert(i);
    };
    // Doors and windows whose wall went (deleted, or made plain) go with it.
    for (const OpeningR& o : m.openings)
        if (o.wall < 0) {
            rep.notes.push_back(tr("%1 went with its wall.", label(m, o.item)));
            removeItem(o.item);
        }
    // Rooms the walls no longer keep apart become one: the one that was larger keeps its name.
    for (size_t a = 0; a < m.rooms.size(); ++a)
        for (size_t b = a + 1; b < m.rooms.size(); ++b) {
            RoomR &A = m.rooms[a], &B = m.rooms[b];
            if (gone.count(A.item) || gone.count(B.item) || A.level != B.level || !A.enclosed || !B.enclosed) continue;
            if (str(m.items[A.item].d, "mode", "walls") != "walls" || str(m.items[B.item].d, "mode", "walls") != "walls") continue;
            if (A.outline.size() < 3 || !insideLoop(A.outline, B.seed)) continue;
            if (m.items[A.item].before.moved || m.items[B.item].before.moved) {
                rep.notes.push_back(tr("%1 is in the same space as %2.", label(m, B.item), label(m, A.item)));
                continue;
            }
            const double areaA = m.items[A.item].before.facts.num("area", 0), areaB = m.items[B.item].before.facts.num("area", 0);
            const size_t keep = areaB > areaA ? B.item : A.item, drop = keep == A.item ? B.item : A.item;
            rep.notes.push_back(tr("%1 and %2 are one space now (no wall between them): %3 is kept.", label(m, keep), label(m, drop), label(m, keep)));
            // Slabs on the room that goes follow the one kept.
            for (Item& s : m.items)
                if (s.d.kind == Kind::Slab && str(s.d, "room") == m.items[drop].key) s.d.params.set("room", json::Value::string(m.items[keep].key));
            removeItem(drop);
        }
    if (!gone.empty()) {
        // Worked out again without them (a slab on a merged room, walls without their doors).
        std::vector<Item> kept;
        for (size_t i = 0; i < m.items.size(); ++i)
            if (!gone.count(i)) kept.push_back(m.items[i]);
        m.items = std::move(kept);
        m.byKey.clear();
        for (size_t i = 0; i < m.items.size(); ++i) m.byKey[m.items[i].key] = i;
        // The openings' moves were read already: keep their new places.
        resolve(m);
    }
    for (const RoomR& r : m.rooms)
        if (!r.enclosed && m.items[r.item].before.facts.flag("enclosed", true) && !m.items[r.item].before.sig.empty())
            rep.notes.push_back(tr("%1 is no longer closed by walls; it keeps its last outline.", label(m, r.item)));
    for (const OpeningR& o : m.openings)
        if (!o.fits && (m.items[o.item].before.sig.empty() || m.items[o.item].before.moved || !sameParams(m.items[o.item].d, m.items[o.item].before)))
            rep.notes.push_back(tr("%1 does not fit its wall (%2): it is not cut.", label(m, o.item), o.why));
    // Made again where what they are made from changed, in order: levels and grids, walls, openings, stairs, slabs,
    // rooms, roofs.
    // Batch 53's kinds after them (they read what was worked out, not the others' geometry).
    std::vector<Kind> order = {Kind::Level, Kind::Grid, Kind::Wall, Kind::Door, Kind::Window, Kind::Stair, Kind::Slab, Kind::Room, Kind::Roof};
    for (int k = int(Kind::Roof) + 1; k <= int(kLastKind); ++k) order.push_back(Kind(k));
    for (Kind k : order)
        for (size_t i = 0; i < m.items.size(); ++i) {
            Item& it = m.items[i];
            if (it.d.kind != k) continue;
            const std::string sig = signature(m, i);
            if (sig == it.before.sig && !it.before.moved && sameParams(it.d, it.before)) continue;
            const Object* o = doc.find(it.id);
            if (!o) continue;
            json::Value facts = json::Value::object();
            std::string why;
            std::unique_ptr<ON_Geometry> g = buildGeometry(m, i, why, facts);
            Data nd = it.d;
            nd.moved = false;
            nd.sig = sig;
            if (!g) {
                // Kept as it is, its parameters up to date; said once.
                if (it.before.sig != sig || it.before.moved) rep.notes.push_back(tr("%1 could not be made: %2.", label(m, i), why));
                nd.facts = it.before.facts;
                std::unique_ptr<ON_Geometry> same(o->geometry->Duplicate());
                if (!same) continue;
                setData(*same, nd);
                doc.replace(it.id, *same);
                continue;
            }
            nd.facts = facts;
            // The points kept with it follow what it was made from.
            if (k == Kind::Wall) {
                for (const WallR& w : m.walls)
                    if (w.item == i) nd.pts = {ON_3dPoint(w.a.x, w.a.y, w.z0), ON_3dPoint(w.b.x, w.b.y, w.z0)};
            } else if (k == Kind::Door || k == Kind::Window) {
                for (const OpeningR& op : m.openings)
                    if (op.item == i && op.wall >= 0) {
                        const WallR& w = m.walls[size_t(op.wall)];
                        const ON_2dPoint c = w.at(op.along);
                        nd.pts = {ON_3dPoint(c.x, c.y, w.z0 + op.sill)};
                    }
            } else if (k == Kind::Room) {
                for (const RoomR& r : m.rooms)
                    if (r.item == i && str(nd, "mode", "walls") == "walls") {
                        nd.pts = {ON_3dPoint(r.seed.x, r.seed.y, r.z)};
                        for (const auto& q : r.outline) nd.pts.emplace_back(q.x, q.y, r.z);
                    }
            } else if (k == Kind::Slab && str(nd, "mode", "outline") == "room") {
                // The outline it has now, then its own holes.
                const auto loops = loopsOf(it.d);
                std::vector<ON_3dPoint> pts;
                json::Value counts = json::Value::array();
                for (const RoomR& r : m.rooms)
                    if (m.items[r.item].key == str(nd, "room")) {
                        for (const auto& q : r.outline) pts.emplace_back(q.x, q.y, facts.num("top", 0));
                    }
                if (!pts.empty()) {
                    counts.push(json::Value::number(double(pts.size())));
                    for (size_t l = 1; l < loops.size(); ++l) {
                        counts.push(json::Value::number(double(loops[l].size())));
                        pts.insert(pts.end(), loops[l].begin(), loops[l].end());
                    }
                    nd.pts = std::move(pts);
                    nd.params.set("loops", std::move(counts));
                }
            } else if (isKind53(k)) {
                points53(m, i, nd);  // batch 53: a column on its grid lines, a beam on its columns
            }
            setData(*g, nd);
            if (!doc.replace(it.id, *g)) {
                rep.notes.push_back(tr("%1 could not be made: %2.", label(m, i), std::string("its geometry is not valid")));
                continue;
            }
            rep.rebuilt.push_back(it.id);
            // Card 51A: a mass floor's change is said per floor by recut ("Floor areas changed: ...").
            if (!it.before.sig.empty() && !floors::isMassSlab(it.d)) factChanges(label(m, i), it.before.facts, facts, rep.changes);
        }
    return rep;
}

namespace {

// At the end of every undo step: what hangs on something changed follows it, in the same step.
const bool kStepHook = addStepEndHook([](Document& doc) {
    const Report r = update(doc);
    intent::refreshRoomVolumes(doc);  // card 35B: room volumes follow their rooms
    if (r.rebuilt.empty() && r.removed.empty() && r.notes.empty()) return;
    for (const auto& n : r.notes) stepMessage(n);
    if (!r.rebuilt.empty() || !r.removed.empty()) {
        std::string line = tr("Architecture: %1 followed", std::to_string(r.rebuilt.size()));
        if (!r.removed.empty()) line += tr(", %1 taken out", std::to_string(r.removed.size()));
        for (size_t k = 0; k < r.changes.size() && k < 6; ++k) line += "; " + r.changes[k];
        stepMessage(line + ".");
    }
}, StepPass::Architecture);

// Card 35B: read_building and check building read these objects directly.
const bool kBuildingProvider = (installBuildingProvider(), true);

}  // namespace

}  // namespace dn::arch
