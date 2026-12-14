// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A: the architecture objects of a document read and worked out together (core/arch/ArchObjectModel.h).
#include "core/arch/ArchObjectModel.h"
#include "core/arch/Floors.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace dn::arch::detail {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }

std::optional<ON_2dPoint> meet(const ON_2dPoint& p, const ON_2dVector& u, const ON_2dPoint& q, const ON_2dVector& v)
{
    const double den = cross(u, v);
    if (std::abs(den) < 1e-9) return std::nullopt;
    const double t = cross(q - p, v) / den;
    return p + t * u;
}

ON_2dPoint p2(const ON_3dPoint& p) { return ON_2dPoint(p.x, p.y); }

// A wall's end: where it is, which way it leaves that point, and its sides as seen walking out of it.
struct End {
    int w = -1;
    int e = 0;  // 0 start, 1 end
};

ON_2dPoint endPoint(const WallR& w, int e) { return e == 0 ? w.a : w.b; }
ON_2dVector outDir(const WallR& w, int e) { return e == 0 ? w.d : -w.d; }
// The line of the side on the left (`left`) or right of the outgoing direction.
std::pair<ON_2dPoint, ON_2dVector> sideLine(const WallR& w, int e, bool left)
{
    const ON_2dVector u = outDir(w, e);
    const ON_2dVector nOut = e == 0 ? w.n : -w.n;  // left of the outgoing direction
    double off = 0;
    if (left) off = e == 0 ? w.offL : w.offR;
    else off = e == 0 ? w.offR : w.offL;
    const ON_2dPoint P = endPoint(w, e);
    return {left ? P + off * nOut : P - off * nOut, u};
}
void setEnd(WallR& w, int e, const ON_2dPoint& outLeft, const ON_2dPoint& outRight)
{
    if (e == 0) {
        w.aL = outLeft;
        w.aR = outRight;
    } else {
        w.bR = outLeft;
        w.bL = outRight;
    }
}

}  // namespace

double num(const Data& d, const char* k, double fallback)
{
    const json::Value* v = d.params.get(k);
    return v && v->isNumber() && std::isfinite(v->n) ? v->n : fallback;
}
std::string str(const Data& d, const char* k, const std::string& fallback)
{
    const json::Value* v = d.params.get(k);
    return v && v->isString() ? v->s : fallback;
}
bool flag(const Data& d, const char* k, bool fallback)
{
    const json::Value* v = d.params.get(k);
    if (!v) return fallback;
    if (v->isBool()) return v->b;
    if (v->isNumber()) return v->n != 0;
    if (v->isString()) {
        const std::string s = lower(v->s);
        return s == "yes" || s == "true" || s == "on" || s == "1";
    }
    return fallback;
}

std::vector<std::vector<ON_3dPoint>> loopsOf(const Data& d, size_t first)
{
    std::vector<std::vector<ON_3dPoint>> out;
    std::vector<size_t> counts;
    if (const json::Value* l = d.params.get("loops"); l && l->isArray())
        for (const auto& c : l->items)
            if (c.isNumber() && c.n >= 0) counts.push_back(size_t(c.n));
    size_t i = first;
    if (counts.empty()) counts.push_back(d.pts.size() - std::min(first, d.pts.size()));
    for (size_t c : counts) {
        std::vector<ON_3dPoint> L;
        for (size_t k = 0; k < c && i < d.pts.size(); ++k) L.push_back(d.pts[i++]);
        out.push_back(std::move(L));
    }
    return out;
}

Loop plan(const std::vector<ON_3dPoint>& pts)
{
    Loop L;
    for (const auto& p : pts) L.push_back(p2(p));
    return L;
}

std::vector<ON_3dPoint> at(const Loop& l, double z)
{
    std::vector<ON_3dPoint> out;
    for (const auto& p : l) out.emplace_back(p.x, p.y, z);
    return out;
}

std::string label(const Model& m, size_t i)
{
    const Item& it = m.items[i];
    if (!it.name.empty()) return it.name;
    std::string k = kindName(it.d.kind);
    if (!k.empty()) k[0] = char(std::toupper(static_cast<unsigned char>(k[0])));
    return k + " " + std::to_string(it.id);
}

Model readModel(const Document& doc, bool withMoves)
{
    Model m;
    m.doc = &doc;
    m.tol = doc.absoluteTolerance();
    for (const Object& o : doc.objects()) {
        auto d = dataOf(o);
        if (!d) continue;
        Item it;
        it.id = o.id;
        it.key = key(o.uuid);
        it.name = o.name;
        it.before = *d;
        it.d = *d;
        if (withMoves && d->moved) {
            Data& w = it.d;
            if (w.kind == Kind::Level && !w.pts.empty()) {
                w.params.set("elevation", json::Value::number(w.pts[0].z));
                for (auto& p : w.pts) p.z = w.pts[0].z;
            } else if (w.kind == Kind::Wall) {
                // Moved off its grid lines: it keeps where it is now.
                json::Value p = json::Value::object();
                for (const auto& [k, v] : w.params.fields)
                    if (k != "grid_start" && k != "grid_end") p.set(k, v);
                w.params = std::move(p);
            } else if (w.kind == Kind::Column) {
                // Batch 53: a column moved off its grid lines keeps where it is now.
                json::Value p = json::Value::object();
                for (const auto& [k, v] : w.params.fields)
                    if (k != "grid_at") p.set(k, v);
                w.params = std::move(p);
            }
        }
        m.byKey[it.key] = m.items.size();
        m.items.push_back(std::move(it));
    }
    return m;
}

void resolveLevels(Model& m)
{
    m.levels.clear();
    for (size_t i = 0; i < m.items.size(); ++i) {
        const Data& d = m.items[i].d;
        if (d.kind != Kind::Level) continue;
        LevelR L;
        L.item = i;
        L.key = m.items[i].key;
        L.name = m.items[i].name;
        L.elev = num(d, "elevation", d.pts.empty() ? 0 : d.pts[0].z);
        L.storey = num(d, "storey_height", mm(*m.doc, 3000));
        m.levels.push_back(L);
    }
    std::stable_sort(m.levels.begin(), m.levels.end(), [](const LevelR& a, const LevelR& b) { return a.elev < b.elev; });
}

const LevelR* levelByKey(const Model& m, const std::string& k)
{
    for (const LevelR& L : m.levels)
        if (L.key == k) return &L;
    return nullptr;
}

const LevelR* findLevel(const Model& m, const std::string& nameOrKey)
{
    if (const LevelR* L = levelByKey(m, nameOrKey)) return L;
    const std::string n = lower(nameOrKey);
    for (const LevelR& L : m.levels)
        if (lower(L.name) == n) return &L;
    // "Level_2" typed for "Level 2" (option values have no spaces).
    std::string spaced = n;
    std::replace(spaced.begin(), spaced.end(), '_', ' ');
    for (const LevelR& L : m.levels)
        if (lower(L.name) == spaced) return &L;
    return nullptr;
}

const LevelR* levelAtHeight(const Model& m, double z)
{
    const double slack = mm(*m.doc, 10);
    const LevelR* best = nullptr;
    for (const LevelR& L : m.levels)
        if (L.elev <= z + slack) best = &L;
    if (!best && !m.levels.empty()) best = &m.levels.front();
    return best;
}

const LevelR* levelAbove(const Model& m, const std::string& k)
{
    const LevelR* L = levelByKey(m, k);
    if (!L) return nullptr;
    for (const LevelR& o : m.levels)
        if (o.elev > L->elev + m.tol) return &o;
    return nullptr;
}

double levelElevation(const Model& m, const std::string& k, double fallback)
{
    const LevelR* L = levelByKey(m, k);
    return L ? L->elev : fallback;
}

// Where two grid lines cross, in plan (batch 53's columns stand there too).
std::optional<ON_2dPoint> gridCross(const Model& m, const json::Value* refs)
{
    if (!refs || !refs->isArray() || refs->items.size() != 2) return std::nullopt;
    std::vector<std::pair<ON_2dPoint, ON_2dVector>> lines;
    for (const auto& r : refs->items) {
        if (!r.isString()) return std::nullopt;
        auto it = m.byKey.find(r.s);
        if (it == m.byKey.end() || m.items[it->second].d.kind != Kind::Grid || m.items[it->second].d.pts.size() < 2) return std::nullopt;
        const auto& pts = m.items[it->second].d.pts;
        lines.push_back({p2(pts[0]), p2(pts[1]) - p2(pts[0])});
    }
    return meet(lines[0].first, lines[0].second, lines[1].first, lines[1].second);
}

void resolveWalls(Model& m)
{
    m.walls.clear();
    m.wallOfItem.clear();
    for (size_t i = 0; i < m.items.size(); ++i) {
        const Data& d = m.items[i].d;
        if (d.kind != Kind::Wall || d.pts.size() < 2) continue;
        WallR w;
        w.item = i;
        w.level = str(d, "level");
        w.a = p2(d.pts[0]);
        w.b = p2(d.pts[1]);
        if (auto g = gridCross(m, d.params.get("grid_start"))) w.a = *g;
        if (auto g = gridCross(m, d.params.get("grid_end"))) w.b = *g;
        w.d = w.b - w.a;
        w.len = w.d.Length();
        if (!(w.len > m.tol)) continue;
        w.d = w.d / w.len;
        w.n = ON_2dVector(-w.d.y, w.d.x);
        w.t = std::max(num(d, "thickness", mm(*m.doc, 200)), m.tol * 10);
        const std::string loc = lower(str(d, "location", "center"));
        if (loc == "inside" || loc == "left") w.offL = w.t, w.offR = 0;
        else if (loc == "outside" || loc == "right") w.offL = 0, w.offR = w.t;
        else w.offL = w.offR = w.t / 2;
        const LevelR* L = levelByKey(m, w.level);
        w.z0 = (L ? L->elev : num(d, "z", d.pts[0].z)) + num(d, "base_offset", 0);
        const bool storey = lower(str(d, "height_mode", "storey")) == "storey";
        const double h = storey && L ? L->storey - num(d, "base_offset", 0) + num(d, "top_offset", 0) : num(d, "height", mm(*m.doc, 3000));
        w.z1 = w.z0 + std::max(h, m.tol * 10);
        w.aL = w.a + w.offL * w.n;
        w.aR = w.a - w.offR * w.n;
        w.bL = w.b + w.offL * w.n;
        w.bR = w.b - w.offR * w.n;
        m.wallOfItem[i] = int(m.walls.size());
        m.walls.push_back(w);
    }
    // Corners: walls of a level meeting end to end are mitred; a wall ending on another's side stops at its face.
    const double jt = std::max(10 * m.tol, mm(*m.doc, 1));
    auto sameLevel = [&](const WallR& a, const WallR& b) {
        if (!a.level.empty() || !b.level.empty()) return a.level == b.level;
        return std::abs(a.z0 - b.z0) <= jt;
    };
    auto parallel = [](const ON_2dVector& u, const ON_2dVector& v) { return std::abs(cross(u, v)) < 0.02; };
    std::vector<WallR> out = m.walls;
    for (size_t i = 0; i < m.walls.size(); ++i)
        for (int e = 0; e < 2; ++e) {
            const WallR& A = m.walls[i];
            const ON_2dPoint P = endPoint(A, e);
            const ON_2dVector uA = outDir(A, e);
            std::vector<End> ends;
            int tee = -1;
            for (size_t j = 0; j < m.walls.size(); ++j) {
                if (j == i || !sameLevel(A, m.walls[j])) continue;
                const WallR& B = m.walls[j];
                if (B.a.DistanceTo(P) <= jt) ends.push_back({int(j), 0});
                else if (B.b.DistanceTo(P) <= jt) ends.push_back({int(j), 1});
                else {
                    const double s = (P - B.a) * B.d, h = (P - B.a) * B.n;
                    if (s > jt && s < B.len - jt && h >= -B.offR - jt && h <= B.offL + jt) tee = int(j);
                }
            }
            auto teeOn = [&](const WallR& B) {
                // The face of B on the side A comes from.
                const ON_2dPoint Q = endPoint(A, 1 - e);
                const double h = (Q - B.a) * B.n;
                const ON_2dPoint F = h >= 0 ? B.a + B.offL * B.n : B.a - B.offR * B.n;
                const auto l = sideLine(A, e, true), r = sideLine(A, e, false);
                auto X1 = meet(l.first, l.second, F, B.d), X2 = meet(r.first, r.second, F, B.d);
                if (!X1 || !X2) return false;
                setEnd(out[i], e, *X1, *X2);
                return true;
            };
            std::string& join = e == 0 ? out[i].joinA : out[i].joinB;
            if (ends.size() == 1) {
                const WallR& B = m.walls[size_t(ends[0].w)];
                const int eb = ends[0].e;
                const ON_2dVector uB = outDir(B, eb);
                if (parallel(uA, uB)) {
                    join = "butt " + std::to_string(m.items[B.item].id);
                    continue;
                }
                const auto al = sideLine(A, e, true), ar = sideLine(A, e, false);
                const auto bl = sideLine(B, eb, true), br = sideLine(B, eb, false);
                auto X1 = meet(al.first, al.second, br.first, br.second), X2 = meet(ar.first, ar.second, bl.first, bl.second);
                const double far = 10 * (A.t + B.t);
                if (X1 && X2 && X1->DistanceTo(P) < far && X2->DistanceTo(P) < far) {
                    setEnd(out[i], e, *X1, *X2);
                    join = "corner " + std::to_string(m.items[B.item].id);
                }
            } else if (ends.size() >= 2) {
                bool straightOn = false;
                for (const End& x : ends)
                    if (parallel(uA, outDir(m.walls[size_t(x.w)], x.e)) && uA * outDir(m.walls[size_t(x.w)], x.e) < 0) straightOn = true;
                if (straightOn) {
                    join = "butt";
                    continue;
                }
                for (size_t p = 0; p < ends.size() && tee < 0; ++p)
                    for (size_t q = p + 1; q < ends.size() && tee < 0; ++q) {
                        const ON_2dVector u = outDir(m.walls[size_t(ends[p].w)], ends[p].e), v = outDir(m.walls[size_t(ends[q].w)], ends[q].e);
                        if (parallel(u, v) && u * v < 0) tee = ends[p].w;
                    }
                if (tee >= 0 && teeOn(m.walls[size_t(tee)])) join = "tee " + std::to_string(m.items[m.walls[size_t(tee)].item].id);
            } else if (tee >= 0) {
                if (teeOn(m.walls[size_t(tee)])) join = "tee " + std::to_string(m.items[m.walls[size_t(tee)].item].id);
            }
        }
    m.walls = std::move(out);
}

component::TypePtr openingType(const Document& doc, bool door, const std::string& id, std::string* why)
{
    const std::string want = id.empty() ? component::defaultArchType(door) : id;
    std::string err;
    component::TypePtr t = component::find(&doc, want, &err);
    if (!t) {
        if (why) *why = err;
        return nullptr;
    }
    if (t->builder != "arch.opening") {
        if (why) *why = want + " is made by " + t->builder + ", not as a door or window object (arch.opening): ComponentType List Kind=" + (door ? "door" : "window");
        return nullptr;
    }
    if (t->kind != (door ? "door" : "window")) {
        if (why) *why = want + " is a " + t->kind + " type; a " + (door ? "door" : "window") + " takes a " + (door ? "door" : "window") + " type";
        return nullptr;
    }
    return t;
}

double typeDefault(const Document& doc, const component::Type* t, const char* key, double fallbackMm)
{
    const component::Param* p = t ? t->param(key) : nullptr;
    if (!p) return mm(doc, fallbackMm);
    return p->kind == component::ParamKind::Length ? mm(doc, p->def) : p->def;
}

void resolveOpenings(Model& m)
{
    m.openings.clear();
    for (size_t i = 0; i < m.items.size(); ++i) {
        Data& d = m.items[i].d;
        if (d.kind != Kind::Door && d.kind != Kind::Window) continue;
        OpeningR o;
        o.item = i;
        o.door = d.kind == Kind::Door;
        auto host = m.byKey.find(str(d, "host"));
        if (host != m.byKey.end())
            if (auto w = m.wallOfItem.find(host->second); w != m.wallOfItem.end()) o.wall = w->second;
        // Card 50A: its type (a missing or wrong one: the kind's default, as before types).
        component::TypePtr t = openingType(*m.doc, o.door, str(d, "type"));
        if (!t) t = openingType(*m.doc, o.door, "");
        o.type = t ? t->id : component::defaultArchType(o.door);
        const component::FromMm fromMm = [doc = m.doc](double v) { return mm(*doc, v); };
        if (!t || !component::openingKit(*t, fromMm, o.kit))
            o.kit.door = o.door, o.kit.frameWidth = fromMm(50), o.kit.frameDepth = fromMm(100), o.kit.leaf = fromMm(40), o.kit.glass = fromMm(10);
        o.typeInSig = d.params.get("type") || component::inDocument(*m.doc, component::defaultArchType(o.door));
        o.w = num(d, "width", typeDefault(*m.doc, t.get(), "width", o.door ? 900 : 1200));
        o.h = num(d, "height", typeDefault(*m.doc, t.get(), "height", o.door ? 2100 : 1500));
        o.sill = o.door ? num(d, "sill", 0) : num(d, "sill", typeDefault(*m.doc, t.get(), "sill", 900));
        o.along = num(d, "along", 0);
        if (o.wall >= 0) {
            const WallR& W = m.walls[size_t(o.wall)];
            if (d.moved && !d.pts.empty()) {
                // Moved: it slides along its wall to where it was put (a window also up or down).
                o.along = (p2(d.pts[0]) - W.a) * W.d;
                d.params.set("along", json::Value::number(o.along));
                if (!o.door) {
                    o.sill = std::max(0.0, d.pts[0].z - W.z0);
                    d.params.set("sill", json::Value::number(o.sill));
                }
            }
            // Card 50B: measured from a grid axis (params "axis" and "s"): it stays s from where the axis crosses the
            // wall when either moves; moved itself, its s is read again.
            if (const std::string axis = str(d, "axis"); !axis.empty()) {
                std::optional<double> cross;
                if (auto g = m.byKey.find(axis); g != m.byKey.end() && m.items[g->second].d.kind == Kind::Grid && m.items[g->second].d.pts.size() >= 2) {
                    const ON_3dPoint &ga = m.items[g->second].d.pts[0], &gb = m.items[g->second].d.pts[1];
                    const ON_2dVector u(gb.x - ga.x, gb.y - ga.y);
                    const double den = W.d.x * u.y - W.d.y * u.x;
                    if (std::abs(den) > 1e-12) {
                        const double s = ((ga.x - W.a.x) * u.y - (ga.y - W.a.y) * u.x) / den;
                        if (s >= -m.tol && s <= W.len + m.tol) cross = s;
                    }
                }
                if (!cross) {
                    o.fits = false;
                    o.why = "its axis no longer crosses the wall";
                    m.openings.push_back(o);
                    continue;
                }
                if (d.moved && !d.pts.empty()) d.params.set("s", json::Value::number(o.along - *cross));
                o.along = *cross + num(d, "s", 0);
                d.params.set("along", json::Value::number(o.along));
            }
            const double slack = m.tol * 10;
            if (o.along - o.w / 2 < -slack || o.along + o.w / 2 > W.len + slack) {
                o.fits = false;
                o.why = "it runs past the wall's end";
            } else if (o.sill + o.h > W.z1 - W.z0 + slack) {
                o.fits = false;
                o.why = "it is higher than the wall";
            }
        }
        m.openings.push_back(o);
    }
}

void resolveStairs(Model& m)
{
    m.stairs.clear();
    for (size_t i = 0; i < m.items.size(); ++i) {
        const Data& d = m.items[i].d;
        if (d.kind != Kind::Stair || d.pts.size() < 2) continue;
        StairR s;
        s.item = i;
        s.from = str(d, "from_level");
        s.to = str(d, "to_level");
        s.z0 = levelElevation(m, s.from, d.pts[0].z);
        s.z1 = levelElevation(m, s.to, s.z0 + num(d, "rise", mm(*m.doc, 3000)));
        const double rise = s.z1 - s.z0;
        if (!(rise > m.tol)) continue;
        const double maxR = std::max(num(d, "max_riser", mm(*m.doc, 175)), m.tol * 10);
        const int given = int(num(d, "risers", 0));
        s.risers = given >= 2 ? given : std::max(2, int(std::ceil(rise / maxR - 1e-9)));
        s.riser = rise / s.risers;
        const double rule = num(d, "step_rule", mm(*m.doc, 630));
        const double givenGoing = num(d, "going", 0);
        s.going = givenGoing > 0 ? givenGoing : std::clamp(rule - 2 * s.riser, mm(*m.doc, 220), mm(*m.doc, 400));
        s.width = num(d, "width", mm(*m.doc, 1100));
        // Its footprint in plan, from the first riser's left end along the run, the width on the right.
        ON_2dVector r = p2(d.pts[1]) - p2(d.pts[0]);
        if (!(r.Length() > m.tol)) r = ON_2dVector(1, 0);
        r.Unitize();
        const ON_2dVector right(r.y, -r.x);
        const std::string shape = lower(str(d, "shape", "straight"));
        const int maxFlight = std::max(3, int(num(d, "max_flight", 16)));
        const double landing = num(d, "landing", s.width);
        double run = 0, across = s.width;
        if (shape == "u") {
            const int n1 = (s.risers + 1) / 2;
            run = n1 * s.going + s.width;
            across = 2 * s.width + num(d, "gap", mm(*m.doc, 100));
        } else if (s.risers > maxFlight) {
            const int n1 = (s.risers + 1) / 2, n2 = s.risers - n1;
            run = n1 * s.going + landing + n2 * s.going;
        } else {
            run = s.risers * s.going;
        }
        const ON_2dPoint o = p2(d.pts[0]);
        // Counterclockwise: the width is on the right, so go along the left edge backwards.
        s.footprint = {o, o + across * right, o + across * right + run * r, o + run * r};
        if (signedArea(s.footprint) < 0) std::reverse(s.footprint.begin(), s.footprint.end());
        m.stairs.push_back(s);
    }
}

std::vector<Loop> wallPlans(const Model& m, const std::string& level)
{
    std::vector<Loop> out;
    for (const WallR& w : m.walls)
        if (w.level == level) out.push_back(w.plan());
    return out;
}

void resolveRooms(Model& m)
{
    m.rooms.clear();
    std::map<std::string, std::vector<Loop>> plans;
    for (size_t i = 0; i < m.items.size(); ++i) {
        const Data& d = m.items[i].d;
        if (d.kind != Kind::Room || d.pts.empty()) continue;
        RoomR r;
        r.item = i;
        r.level = str(d, "level");
        r.z = levelElevation(m, r.level, d.pts[0].z);
        if (lower(str(d, "mode", "walls")) == "walls") {
            if (!plans.count(r.level)) plans[r.level] = wallPlans(m, r.level);
            const auto& solids = plans[r.level];
            r.seed = p2(d.pts[0]);
            Loop last;
            for (size_t k = 1; k < d.pts.size(); ++k) last.push_back(p2(d.pts[k]));
            // Card 51A: on a floor cut out of a mass, the floor's outline, its holes and its dividing lines close the
            // room too.
            {
                Loop fo;
                double fa = 0;
                if (floors::floorRoomAt(m, r.level, solids, r.seed, fo, fa)) {
                    r.outline = fo;
                    if (!insideLoop(fo, r.seed)) r.seed = pointInside(fo);
                    m.rooms.push_back(r);
                    continue;
                }
            }
            Region g = regionAt(solids, r.seed, m.tol);
            if (g.inSolid && last.size() >= 3) {
                // The point it was placed by is in a wall now (a wall moved over it): try inside its last outline.
                g = regionAt(solids, pointInside(last), m.tol);
            }
            if (g.inSolid && last.size() >= 3) {
                // Card 37E: still in a wall (a new wall split the room through its middle): the largest space inside its
                // last outline that no other room of the level holds keeps the room (the other part is left for a new one).
                std::vector<ON_2dPoint> others;
                for (size_t j = 0; j < m.items.size(); ++j) {
                    const Data& e = m.items[j].d;
                    if (j != i && e.kind == Kind::Room && !e.pts.empty() && str(e, "level") == r.level) others.push_back(p2(e.pts[0]));
                }
                ON_BoundingBox box;
                for (const auto& q : last) box.Set(ON_3dPoint(q.x, q.y, 0), box.IsValid() ? 1 : 0);
                Region best;
                const int n = 9;
                std::vector<double> seen;
                for (int a = 0; a < n; ++a)
                    for (int b = 0; b < n; ++b) {
                        const ON_2dPoint q(box.m_min.x + (a + 0.5) / n * (box.m_max.x - box.m_min.x), box.m_min.y + (b + 0.5) / n * (box.m_max.y - box.m_min.y));
                        if (!insideLoop(last, q)) continue;
                        Region c = regionAt(solids, q, m.tol);
                        if (c.inSolid || !c.bounded || c.area <= best.area) continue;
                        bool taken = false;
                        for (const auto& o : others) taken = taken || insideLoop(c.outline, o);
                        if (!taken) best = c;
                    }
                if (best.bounded) g = best;
            }
            if (g.bounded) {
                r.outline = g.outline;
                r.seed = pointInside(r.outline);
            } else {
                r.enclosed = false;
                r.outline = last;
            }
        } else {
            r.outline = plan(d.pts);
            if (signedArea(r.outline) < 0) std::reverse(r.outline.begin(), r.outline.end());
            r.seed = pointInside(r.outline);
        }
        m.rooms.push_back(r);
    }
}

int roomAt(const Model& m, const std::string& level, const ON_2dPoint& p)
{
    for (const RoomR& r : m.rooms)
        if (r.level == level && r.outline.size() >= 3 && insideLoop(r.outline, p)) return int(r.item);
    return -1;
}

std::pair<int, int> roomsBeside(const Model& m, const OpeningR& o)
{
    if (o.wall < 0) return {-1, -1};
    const WallR& W = m.walls[size_t(o.wall)];
    const ON_2dPoint c = W.at(o.along);
    const double e = mm(*m.doc, 100);
    return {roomAt(m, W.level, c + (W.offL + e) * W.n), roomAt(m, W.level, c - (W.offR + e) * W.n)};
}

void resolve(Model& m)
{
    resolveLevels(m);
    resolveWalls(m);
    resolveOpenings(m);
    resolveStairs(m);
    resolveRooms(m);
    resolveColumns(m);  // batch 53
    resolveBeams(m);
    resolveMore53(m);
}

}  // namespace dn::arch::detail
