// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 53 (docs/commands/batch53_plan.md): the kinds after columns and beams (core/arch/ArchObjects53Impl.h). This file:
// 53B's railings (on a stair, on a slab's edge or along their own points); curtain walls (53C) are handed to
// ArchObjects53Curtain.cpp.
#include <algorithm>
#include <cmath>

#include "core/Tr.h"
#include "core/arch/ArchObjects53Impl.h"
#include "core/arch/BuildingRules.h"

namespace dn::arch::detail {

using namespace k53;
namespace bld = dn::arch::building;

namespace {

using Path = std::vector<ON_3dPoint>;

// ---------------------------------------------------------------------------------------------------- keys, checks

const Keys& railingKeys()
{
    static const Keys k{
        {"host", "the stair or slab it stands on (id; empty: along its own points)"},
        {"side", "on a stair: \"both\", \"left\" or \"right\" (walking up; on a U stair left is the outer side)"},
        {"around", "on a slab: \"outline\", \"holes\" (round its openings) or \"both\""},
        {"edges", "on a slab: the outline's edges it runs along ([0, 2 ...]; empty: all of them)"},
        {"level", "along its own points: the level they are on"},
        {"height", "number: its top above the floor or the stair's pitch line (0: 900 on a stair, 1100 elsewhere)"},
        {"post_spacing", "number: posts at most this far apart"},
        {"infill", "\"bars\", \"glass\", \"panel\", \"cables\" or \"none\""},
        {"bar_gap", "number: the clear gap between bars"},
        {"rail_width", "number: the top rail's and the posts' size"},
        {"inset", "number: how far in from the slab's or the stair's edge it stands"},
        {"material", "\"steel\", \"timber\" or \"glass\" (a word)"}};
    return k;
}

bool oneOf(const std::string& v, std::initializer_list<const char*> list)
{
    for (const char* c : list)
        if (v == c) return true;
    return false;
}

std::string infillWhy() { return tr("A railing's infill is bars, glass, panel, cables or none."); }
std::string sideWhy() { return tr("A railing's side is both, left or right."); }
std::string aroundWhy() { return tr("A railing's around is outline, holes or both."); }

// A host given by id or lasting id: its lasting id ("" lets go); false when it is no stair or slab.
bool hostOf(const Document& doc, const json::Value& v, std::string& out, std::string& why)
{
    if ((v.isString() && v.s.empty()) || (v.isNumber() && v.n == 0) || v.isNull()) {
        out.clear();
        return true;
    }
    out = objectKeyOf(doc, v);
    const Object* o = byKey(doc, out);
    if (!o || (kindOf(*o) != Kind::Stair && kindOf(*o) != Kind::Slab)) {
        why = tr("A railing stands on a stair or a slab.");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------- paths

// Where two plan lines a + t u and b + s v cross (parallel: b).
ON_2dPoint cross2(const ON_2dPoint& a, const ON_2dVector& u, const ON_2dPoint& b, const ON_2dVector& v)
{
    const double den = u.x * v.y - u.y * v.x;
    if (std::abs(den) < 1e-9) return b;
    const ON_2dVector w = b - a;
    return a + ((w.x * v.y - w.y * v.x) / den) * u;
}

// A stair's railing paths along its pitch line: its left side, its right side (walking up), set in by `e`.
void stairPaths(const Model& m, size_t stairItem, double e, std::vector<Path>& left, std::vector<Path>& right)
{
    const StairR* st = nullptr;
    for (const StairR& s : m.stairs)
        if (s.item == stairItem) st = &s;
    const Data& d = m.items[stairItem].d;
    if (!st || d.pts.size() < 2) return;
    ON_3dVector r = d.pts[1] - d.pts[0];
    r.z = 0;
    if (!r.Unitize()) r = ON_3dVector::XAxis;
    const ON_3dVector s = ON_CrossProduct(r, ON_3dVector::ZAxis);  // across, to the right walking up
    const ON_3dPoint o(d.pts[0].x, d.pts[0].y, 0);
    auto P = [&](double x, double off, double z) {
        ON_3dPoint q = o + x * r + off * s;
        q.z = z;
        return q;
    };
    const int n = st->risers;
    const double R = st->riser, g = st->going, w = st->width, z0 = st->z0, z1 = st->z1;
    const std::string shape = lower(str(d, "shape", "straight"));
    const int maxFlight = std::max(3, int(num(d, "max_flight", 16)));
    if (shape == "u") {
        const int n1 = (n + 1) / 2, n2 = n - n1;
        const double gap = num(d, "gap", mm(*m.doc, 100)), Zm = z0 + n1 * R, far = 2 * w + gap;
        left.push_back({P(0, e, z0), P(n1 * g, e, Zm), P(n1 * g + w - e, e, Zm), P(n1 * g + w - e, far - e, Zm), P(n1 * g, far - e, Zm),
                        P((n1 - n2) * g, far - e, z1)});
        right.push_back({P(0, w - e, z0), P(n1 * g, w - e, Zm), P(n1 * g, w + gap + e, Zm), P((n1 - n2) * g, w + gap + e, z1)});
    } else if (n > maxFlight) {
        const int n1 = (n + 1) / 2, n2 = n - n1;
        const double L = num(d, "landing", w), Zm = z0 + n1 * R;
        for (int k = 0; k < 2; ++k) {
            const double off = k == 0 ? e : w - e;
            (k == 0 ? left : right).push_back({P(0, off, z0), P(n1 * g, off, Zm), P(n1 * g + L, off, Zm), P(n1 * g + L + n2 * g, off, z1)});
        }
    } else {
        left.push_back({P(0, e, z0), P(n * g, e, z1)});
        right.push_back({P(0, w - e, z0), P(n * g, w - e, z1)});
    }
}

// Where a stair arrives at its top level: the middle of its last nosing, in plan; its width.
bool stairArrival(const Model& m, const StairR& st, ON_2dPoint& at, double& width)
{
    const Data& d = m.items[st.item].d;
    if (d.pts.size() < 2) return false;
    ON_3dVector r = d.pts[1] - d.pts[0];
    r.z = 0;
    if (!r.Unitize()) r = ON_3dVector::XAxis;
    const ON_3dVector s = ON_CrossProduct(r, ON_3dVector::ZAxis);
    const ON_3dPoint o(d.pts[0].x, d.pts[0].y, 0);
    const int n = st.risers, n1 = (n + 1) / 2, n2 = n - n1;
    const double g = st.going, w = st.width;
    ON_3dPoint p;
    if (lower(str(d, "shape", "straight")) == "u") p = o + ((n1 - n2) * g) * r + (w + num(d, "gap", mm(*m.doc, 100)) + w / 2) * s;
    else if (n > std::max(3, int(num(d, "max_flight", 16)))) p = o + (n1 * g + num(d, "landing", w) + n2 * g) * r + (w / 2) * s;
    else p = o + (n * g) * r + (w / 2) * s;
    at = ON_2dPoint(p.x, p.y), width = w;
    return true;
}

double toSegment(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector u = b - a;
    const double L2 = u * u;
    const double t = L2 > 0 ? std::clamp(((p - a) * u) / L2, 0.0, 1.0) : 0;
    return p.DistanceTo(a + t * u);
}

// The chosen edges of a loop set in by `e` towards the slab, joined where they meet: closed when every edge is chosen.
void edgePaths(const Loop& loopIn, bool hole, const std::vector<bool>& chosen, double e, double z, std::vector<Path>& out)
{
    Loop L = loopIn;
    if (L.size() >= 2 && L.front().DistanceTo(L.back()) < 1e-9) L.pop_back();
    const size_t n = L.size();
    if (n < 3 || chosen.size() < n) return;
    double area = 0;
    for (size_t i = 0; i < n; ++i) area += L[i].x * L[(i + 1) % n].y - L[(i + 1) % n].x * L[i].y;
    const double sgn = (area > 0 ? 1 : -1) * (hole ? -1 : 1);  // > 0: the slab is left of each edge
    std::vector<ON_2dPoint> a(n);
    std::vector<ON_2dVector> u(n);
    for (size_t i = 0; i < n; ++i) {
        u[i] = L[(i + 1) % n] - L[i];
        if (!u[i].Unitize()) u[i] = ON_2dVector(1, 0);
        a[i] = L[i] + (sgn * e) * ON_2dVector(-u[i].y, u[i].x);
    }
    auto at = [&](const ON_2dPoint& p) { return ON_3dPoint(p.x, p.y, z); };
    auto corner = [&](size_t i) { return cross2(a[(i + n - 1) % n], u[(i + n - 1) % n], a[i], u[i]); };  // edges i-1 and i
    bool all = true;
    for (size_t i = 0; i < n; ++i) all = all && chosen[i];
    if (all) {
        Path p;
        for (size_t i = 0; i < n; ++i) p.push_back(at(corner(i)));
        p.push_back(p.front());
        out.push_back(std::move(p));
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!chosen[i] || chosen[(i + n - 1) % n]) continue;  // a chain starts at a chosen edge after one not chosen
        Path p{at(a[i])};
        size_t j = i;
        while (chosen[(j + 1) % n] && (j + 1) % n != i) {
            j = (j + 1) % n;
            p.push_back(at(corner(j)));
        }
        p.push_back(at(a[j] + L[j].DistanceTo(L[(j + 1) % n]) * u[j]));
        out.push_back(std::move(p));
    }
}

std::vector<Path> slabPaths(const Model& m, size_t slabItem, const Data& d, double e)
{
    std::vector<Path> out;
    Loop outline;
    std::vector<Loop> holes;
    double top = 0;
    if (!slabPlan(m, slabItem, outline, holes, top)) return out;
    const std::string around = lower(str(d, "around", "outline"));
    if (around != "holes") {
        size_t n = outline.size();
        if (n >= 2 && outline.front().DistanceTo(outline.back()) < 1e-9) --n;
        std::vector<bool> chosen(n, true);
        if (const json::Value* ed = d.params.get("edges"); ed && ed->isArray() && !ed->items.empty() && n) {
            std::fill(chosen.begin(), chosen.end(), false);
            for (const auto& x : ed->items)
                if (x.isNumber()) chosen[size_t((std::llround(x.n) % (long long)n + (long long)n) % (long long)n)] = true;
        }
        edgePaths(outline, false, chosen, e, top, out);
    }
    if (around == "holes" || around == "both") {
        // Round a stair's void the edge it arrives at stays open.
        std::vector<std::pair<ON_2dPoint, double>> arrivals;
        const std::string level = str(m.items[slabItem].d, "level");
        for (const StairR& st : m.stairs) {
            ON_2dPoint a;
            double w = 0;
            if (st.to == level && stairArrival(m, st, a, w)) arrivals.push_back({a, w});
        }
        for (const Loop& h : holes) {
            size_t n = h.size();
            if (n >= 2 && h.front().DistanceTo(h.back()) < 1e-9) --n;
            std::vector<bool> chosen(n, true);
            for (const auto& [a, w] : arrivals) {
                size_t best = n;
                double bd = std::max(w, mm(*m.doc, 500));
                for (size_t k = 0; k < n; ++k)
                    if (const double dd = toSegment(a, h[k], h[(k + 1) % n]); dd < bd) bd = dd, best = k;
                if (best < n) chosen[best] = false;
            }
            edgePaths(h, true, chosen, e, top, out);
        }
    }
    return out;
}

// Its own points split into paths by "breaks" (points per path).
std::vector<Path> ownPaths(const Data& d)
{
    std::vector<Path> out;
    size_t at = 0;
    if (const json::Value* b = d.params.get("breaks"); b && b->isArray())
        for (const auto& x : b->items) {
            if (!x.isNumber() || x.n < 2) continue;
            const size_t c = size_t(x.n);
            if (at + c > d.pts.size()) break;
            out.emplace_back(d.pts.begin() + long(at), d.pts.begin() + long(at + c));
            at += c;
        }
    if (out.empty() && d.pts.size() >= 2) out.push_back(d.pts);
    return out;
}

const RailingR* railingOf(const Model& m, size_t item)
{
    for (const RailingR& r : m.railings)
        if (r.item == item) return &r;
    return nullptr;
}

double railingHeight(const Model& m, const Data& d, int hostItem)
{
    const double h = num(d, "height", 0);
    if (h > m.tol) return h;
    return hostItem >= 0 && m.items[size_t(hostItem)].d.kind == Kind::Stair ? mm(*m.doc, 900) : mm(*m.doc, 1100);
}

double pathLength(const Path& p)
{
    double L = 0;
    for (size_t i = 1; i < p.size(); ++i) L += p[i - 1].DistanceTo(p[i]);
    return L;
}

// ---------------------------------------------------------------------------------------------------- geometry

std::unique_ptr<ON_Geometry> buildRailing(Model& m, size_t i, std::string& why, json::Value& facts)
{
    const RailingR* R = railingOf(m, i);
    const Data& d = m.items[i].d;
    if (!R || R->paths.empty()) {
        why = "it has no path";
        return nullptr;
    }
    const Document& doc = *m.doc;
    const double h = railingHeight(m, d, R->hostItem);
    const double rw = std::max(num(d, "rail_width", mm(doc, 50)), m.tol * 10);
    const double spacing = std::max(num(d, "post_spacing", mm(doc, 1500)), 4 * rw);
    const double gap = std::max(num(d, "bar_gap", mm(doc, 100)), m.tol * 10);
    const std::string infill = lower(str(d, "infill", "bars"));
    const double bottom = mm(doc, 100), bw = mm(doc, 20);
    const ON_3dVector Z = ON_3dVector::ZAxis;
    auto b = std::make_unique<ON_Brep>();
    // A bar from a to c (its bottom middle line), `w` across in plan, `t` high.
    auto bar = [&](const ON_3dPoint& a, const ON_3dPoint& c, double w, double t) {
        const ON_3dVector u = c - a;
        ON_3dVector hz(u.x, u.y, 0);
        if (!hz.Unitize()) return;
        const ON_3dVector v(-hz.y, hz.x, 0);
        bld::appendBox(*b, a - (w / 2) * v, u, w * v, t * Z);
    };
    // An upright `w` square on p, from z0 to z1 above it.
    auto upright = [&](const ON_3dPoint& p, const ON_3dVector& hz, double w, double z0, double z1) {
        if (!(z1 - z0 > m.tol)) return;
        const ON_3dVector v(-hz.y, hz.x, 0);
        bld::appendBox(*b, p + z0 * Z - (w / 2) * hz - (w / 2) * v, w * hz, w * v, (z1 - z0) * Z);
    };
    // Card 56C (fuzz): a path kilometres long, or a point typed far off, asked for billions of posts and bars (the
    // memory ran out). More than this many pieces is not a railing anyone draws: said instead.
    {
        double total = 0;
        for (const Path& path : R->paths) total += pathLength(path);
        const double step = std::min(spacing, infill == "bars" ? gap + bw : infill == "cables" ? spacing / 8 : spacing);
        if (!std::isfinite(total) || total / std::max(step, 1e-12) > 200000) {
            why = "its path is too long for its posts and bars (more than 200000 pieces)";
            return nullptr;
        }
    }
    int posts = 0, bars = 0;
    double length = 0;
    for (const Path& path : R->paths) {
        if (path.size() < 2) continue;
        length += pathLength(path);
        const bool closed = path.size() > 2 && path.front().DistanceTo(path.back()) < m.tol;
        for (size_t s = 0; s + 1 < path.size(); ++s) {
            const ON_3dPoint a = path[s], c = path[s + 1];
            const ON_3dVector u3 = c - a;
            ON_3dVector hz(u3.x, u3.y, 0);
            const double L2 = hz.Length();
            if (!(L2 > m.tol) || !hz.Unitize()) continue;
            const ON_3dVector ext = (rw / 2 / L2) * u3;
            bar(a - ext + (h - rw) * Z, c + ext + (h - rw) * Z, rw, rw);  // the top rail
            const int k = std::max(1, int(std::ceil(L2 / spacing - 1e-9)));
            const bool lastOpen = !closed && s + 2 == path.size();
            for (int j = 0; j <= k; ++j) {
                if (j == k && !lastOpen) break;  // the next segment's first post
                upright(a + (double(j) / k) * u3, hz, rw, 0, h - rw);
                ++posts;
            }
            for (int j = 0; j < k; ++j) {
                const ON_3dPoint pa = a + (double(j) / k) * u3 + (rw / 2 / L2) * u3, pb = a + (double(j + 1) / k) * u3 - (rw / 2 / L2) * u3;
                const ON_3dVector bay = pb - pa;
                const double bayLen = ON_3dVector(bay.x, bay.y, 0).Length();
                const double tall = h - rw - bottom;
                if (!(bayLen > m.tol) || !(tall > m.tol)) continue;
                if (infill == "bars") {
                    bar(pa + bottom * Z, pb + bottom * Z, 2 * bw, bw);  // the bottom rail
                    const int nb = std::max(1, int(std::ceil(bayLen / (gap + bw))));
                    for (int q = 1; q < nb; ++q) {
                        upright(pa + (double(q) / nb) * bay, hz, bw, bottom + bw, h - rw);
                        ++bars;
                    }
                } else if (infill == "glass" || infill == "panel") {
                    const double t = mm(doc, infill == "glass" ? 12 : 30);
                    const ON_3dVector v(-hz.y, hz.x, 0);
                    bld::appendBox(*b, pa + bottom * Z - (t / 2) * v, bay, t * v, (tall - mm(doc, 30)) * Z);
                } else if (infill == "cables") {
                    const int nc = std::max(2, int(std::floor(tall / mm(doc, 120))));
                    for (int q = 0; q < nc; ++q) {
                        const double z = bottom + q * tall / nc;
                        bar(pa + z * Z, pb + z * Z, mm(doc, 8), mm(doc, 8));
                    }
                }
            }
        }
    }
    if (b->m_F.Count() == 0) {
        why = "its path has no length";
        return nullptr;
    }
    facts.set("length", json::Value::number(length));
    facts.set("height", json::Value::number(h));
    facts.set("posts", json::Value::number(posts));
    if (bars) facts.set("bars", json::Value::number(bars));
    facts.set("infill", json::Value::string(infill));
    facts.set("paths", json::Value::number(double(R->paths.size())));
    if (h < mm(doc, 900) - m.tol) facts.set("note", json::Value::string("lower than 900: low for a guard at a drop"));
    else if (infill == "bars" && gap > mm(doc, 100) + m.tol) facts.set("note", json::Value::string("bars more than 100 apart: a child's head may pass"));
    return b;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------- the kinds

bool stairHasRailing(const Model& m, size_t stairItem)
{
    for (const RailingR& r : m.railings)
        if (r.hostItem == int(stairItem)) return true;
    return false;
}

void resolveMore53(Model& m)
{
    m.railings.clear();
    for (size_t i = 0; i < m.items.size(); ++i) {
        Data& d = m.items[i].d;
        if (d.kind != Kind::Railing) continue;
        RailingR R;
        R.item = i;
        const std::string host = str(d, "host");
        if (!host.empty()) {
            const auto it = m.byKey.find(host);
            const Kind hk = it == m.byKey.end() ? Kind::None : m.items[it->second].d.kind;
            if (hk != Kind::Stair && hk != Kind::Slab) {
                R.lost = true;  // its host went: it stays where it was, along its own points
                d.params.set("host", json::Value::string(""));
            } else if (m.items[i].before.moved && !m.items[it->second].before.moved) {
                R.letGo = true;  // moved on its own: it leaves its host
                d.params.set("host", json::Value::string(""));
            } else {
                R.hostItem = int(it->second);
            }
        }
        const double e = num(d, "inset", mm(*m.doc, 50));
        if (R.hostItem >= 0 && m.items[size_t(R.hostItem)].d.kind == Kind::Stair) {
            std::vector<Path> left, right;
            stairPaths(m, size_t(R.hostItem), e, left, right);
            const std::string side = lower(str(d, "side", "both"));
            if (side != "right") R.paths.insert(R.paths.end(), left.begin(), left.end());
            if (side != "left") R.paths.insert(R.paths.end(), right.begin(), right.end());
        } else if (R.hostItem >= 0) {
            R.paths = slabPaths(m, size_t(R.hostItem), d, e);
        } else {
            R.paths = ownPaths(d);
        }
        m.railings.push_back(std::move(R));
    }
}

const Keys& keysMore53(Kind k)
{
    static const Keys none{};
    if (k == Kind::Railing) return railingKeys();
    if (k == Kind::CurtainWall) return keysCurtain();
    return none;
}

void defaultsMore53(const Document& doc, Kind k, json::Value& p)
{
    if (k == Kind::CurtainWall) return defaultsCurtain(doc, p);
    if (k != Kind::Railing) return;
    p.set("host", json::Value::string(""));
    p.set("side", json::Value::string("both"));
    p.set("around", json::Value::string("outline"));
    p.set("height", json::Value::number(0));
    p.set("post_spacing", json::Value::number(mm(doc, 1500)));
    p.set("infill", json::Value::string("bars"));
    p.set("bar_gap", json::Value::number(mm(doc, 100)));
    p.set("rail_width", json::Value::number(mm(doc, 50)));
    p.set("inset", json::Value::number(mm(doc, 50)));
    p.set("material", json::Value::string("steel"));
}

bool prepareMore53(Document& doc, Kind k, const json::Value& given, Data& d, std::string& name, std::string* why)
{
    if (k == Kind::CurtainWall) return prepareCurtain(doc, given, d, name, why);
    if (k != Kind::Railing) return fail(why, tr("Not an architecture object kind."));
    std::string w;
    if (const json::Value* h = given.get("host")) {
        std::string hk;
        if (!hostOf(doc, *h, hk, w)) return fail(why, w);
        d.params.set("host", json::Value::string(hk));
    }
    const std::string infill = lower(str(d, "infill", "bars")), side = lower(str(d, "side", "both")), around = lower(str(d, "around", "outline"));
    if (!oneOf(infill, {"bars", "glass", "panel", "cables", "none"})) return fail(why, infillWhy());
    if (!oneOf(side, {"both", "left", "right"})) return fail(why, sideWhy());
    if (!oneOf(around, {"outline", "holes", "both"})) return fail(why, aroundWhy());
    d.params.set("infill", json::Value::string(infill));
    d.params.set("side", json::Value::string(side));
    d.params.set("around", json::Value::string(around));
    if (str(d, "host").empty()) {
        if (d.pts.size() < 2) return fail(why, tr("A railing needs a path (two points or more) or a host: a stair or a slab."));
        const std::string L = levelKeyFor(doc, given.get("level"), d.pts[0].z, why);
        if (L.empty() && given.get("level")) return false;
        d.params.set("level", json::Value::string(L));
        if (given.get("level")) {  // its points on that level
            Model m = readModel(doc, false);
            resolveLevels(m);
            if (const LevelR* lv = levelByKey(m, L))
                for (auto& p : d.pts) p.z = lv->elev;
        }
    }
    if (name.empty()) name = nextName(doc, Kind::Railing, "Railing");
    return true;
}

int patchMore53(Document& doc, Data& d, const std::string& k, const json::Value& v, json::Value& val, std::string& why)
{
    if (d.kind == Kind::CurtainWall) return patchCurtain(doc, d, k, v, val, why);
    if (d.kind != Kind::Railing) return 0;
    if (k == "host") {
        std::string hk;
        if (!hostOf(doc, v, hk, why)) return -1;
        val = json::Value::string(hk);
        return 1;
    }
    auto word = [&](std::initializer_list<const char*> list, const std::string& w) {
        if (!v.isString() || !oneOf(lower(v.s), list)) return why = w, -1;
        val = json::Value::string(lower(v.s));
        return 1;
    };
    if (k == "infill") return word({"bars", "glass", "panel", "cables", "none"}, infillWhy());
    if (k == "side") return word({"both", "left", "right"}, sideWhy());
    if (k == "around") return word({"outline", "holes", "both"}, aroundWhy());
    if (k == "edges") {
        if (!v.isArray()) return why = tr("Give a list."), -1;
        val = v;
        return 1;
    }
    if ((k == "post_spacing" || k == "bar_gap" || k == "rail_width") && (!v.isNumber() || v.n <= 0)) return why = tr("%1 must be more than 0.", k), -1;
    if (k == "height" && (!v.isNumber() || v.n < 0)) return why = tr("%1 must be more than 0.", k), -1;
    return 0;
}

std::string signatureMore53(const Model& m, size_t i)
{
    const Data& d = m.items[i].d;
    if (d.kind == Kind::CurtainWall) return signatureCurtain(m, i);
    Sig s;
    if (d.kind == Kind::Railing)
        if (const RailingR* R = railingOf(m, i)) {
            for (const Path& p : R->paths) {
                s.t("path");
                for (const auto& q : p) s.p(q);
            }
            s.n(railingHeight(m, d, R->hostItem));
            for (const char* k : {"post_spacing", "bar_gap", "rail_width"}) s.n(num(d, k, 0));
            s.t(str(d, "infill")), s.t(str(d, "material"));
        }
    return s.s;
}

std::unique_ptr<ON_Geometry> buildMore53(Model& m, size_t i, std::string& why, json::Value& facts)
{
    if (m.items[i].d.kind == Kind::Railing) return buildRailing(m, i, why, facts);
    if (m.items[i].d.kind == Kind::CurtainWall) return buildCurtain(m, i, why, facts);
    why = "not an architecture object";
    return nullptr;
}

void detailsMore53(const Document& doc, const Model& m, size_t i, Info& r)
{
    const Data& d = m.items[i].d;
    if (d.kind == Kind::CurtainWall) return detailsCurtain(doc, m, i, r);
    if (d.kind != Kind::Railing) return;
    const RailingR* R = railingOf(m, i);
    if (!R) return;
    if (R->hostItem >= 0) {
        Info h = ref(m, size_t(R->hostItem));
        const Data& hd = m.items[size_t(R->hostItem)].d;
        h.set("kind", Info::of(kindName(hd.kind)));
        r.set("host", h);
        r.set("level", Info::of(levelName(m, str(hd, hd.kind == Kind::Stair ? "from_level" : "level"))));
    } else {
        r.set("host", Info::of("none (along its own points)"));
        r.set("level", Info::of(levelName(m, str(d, "level"))));
    }
    double L = 0;
    for (const Path& p : R->paths) L += pathLength(p);
    r.set("length", Info::of(L));
    r.set("height", Info::of(railingHeight(m, d, R->hostItem)));
    r.set("paths", Info::of(double(R->paths.size())));
}

void pointsMore53(const Model& m, size_t i, Data& nd)
{
    if (m.items[i].d.kind != Kind::Railing) return;
    const RailingR* R = railingOf(m, i);
    if (!R || R->paths.empty()) return;
    nd.pts.clear();
    json::Value breaks = json::Value::array();
    for (const Path& p : R->paths) {
        nd.pts.insert(nd.pts.end(), p.begin(), p.end());
        breaks.push(json::Value::number(double(p.size())));
    }
    nd.params.set("breaks", std::move(breaks));
}

void notesMore53(const Model& m, std::vector<std::string>& notes)
{
    for (const RailingR& R : m.railings) {
        const Item& it = m.items[R.item];
        if (str(it.before, "host").empty() || !str(it.d, "host").empty()) continue;
        if (R.lost) notes.push_back(tr("%1's stair or slab went: it stays where it was.", label(m, R.item)));
        else if (R.letGo) notes.push_back(tr("%1 was moved on its own: it no longer follows its stair or slab.", label(m, R.item)));
    }
}

}  // namespace dn::arch::detail
