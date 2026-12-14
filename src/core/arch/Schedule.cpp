// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51B: see Schedule.h.
#include "core/arch/Schedule.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <map>
#include <set>
#include <sstream>

#include "core/DesignOptions.h"  // card 51C
#include "core/NamedItems.h"
#include "core/StructureLayoutDoc.h"
#include "core/UrbanPlan.h"
#include "core/Units.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ArchObjectModel.h"
#include "core/arch/Floors.h"

namespace dn::arch::schedule {

namespace {

using urban::Pt;
using urban::Region;
using urban::Ring;

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

std::string fmt(double v, const char* f)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, f, v);
    return buf;
}

// ---------------------------------------------------------------- plan shapes of objects

// A closed curve as a ring in plan (dense enough for its area); empty when it is not closed.
Ring curveRing(const ON_Curve& c)
{
    Ring r;
    if (!c.IsClosed()) return r;
    ON_SimpleArray<ON_3dPoint> pts;
    if (c.IsPolyline(&pts) && pts.Count() >= 4) {
        for (int i = 0; i + 1 < pts.Count(); ++i) r.push_back(Pt(pts[i].x, pts[i].y));
        return r;
    }
    const int spans = std::max(1, c.SpanCount());
    const int n = std::clamp(spans * 16, 64, 1024);
    const ON_Interval d = c.Domain();
    for (int i = 0; i < n; ++i) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(double(i) / n));
        r.push_back(Pt(p.x, p.y));
    }
    return r;
}

// The up-facing flat faces of a brep, as regions in plan.
std::vector<Region> upFaces(const ON_Brep& b, double tol)
{
    std::vector<Region> out;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        ON_Plane pl;
        if (!f.IsPlanar(&pl, tol)) continue;
        ON_3dVector n = pl.zaxis;
        if (f.m_bRev) n = -n;
        if (n.z < 0.99) continue;
        Region g;
        for (int k = 0; k < f.m_li.Count(); ++k) {
            const ON_BrepLoop* L = b.Loop(f.m_li[k]);
            if (!L) continue;
            Ring r;
            for (int t = 0; t < L->m_ti.Count(); ++t) {
                const ON_BrepTrim* tr = b.Trim(L->m_ti[t]);
                if (!tr) continue;
                const ON_Interval d = tr->Domain();
                const int steps = tr->IsLinear() ? 1 : 24;
                for (int i = 0; i < steps; ++i) {
                    const ON_2dPoint uv = ON_2dPoint(tr->PointAt(d.ParameterAt(double(i) / steps)));
                    const ON_3dPoint p = f.PointAt(uv.x, uv.y);
                    if (r.empty() || r.back().DistanceTo(Pt(p.x, p.y)) > tol) r.push_back(Pt(p.x, p.y));
                }
            }
            if (r.size() >= 3 && r.front().DistanceTo(r.back()) <= tol) r.pop_back();
            if (r.size() < 3) continue;
            if (L->m_type == ON_BrepLoop::outer) {
                if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
                g.outer = r;
            } else {
                if (urban::signedArea(r) > 0) std::reverse(r.begin(), r.end());
                g.holes.push_back(r);
            }
        }
        if (g.outer.size() >= 3) out.push_back(std::move(g));
    }
    return out;
}

// A shape's plan: a closed curve's inside, a flat brep's (or extrusion's, or surface's) up-facing faces.
std::vector<Region> planOf(const ON_Geometry& g, double tol)
{
    if (const auto* c = ON_Curve::Cast(&g)) {
        Ring r = curveRing(*c);
        if (r.size() < 3) return {};
        if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
        Region reg;
        reg.outer = std::move(r);
        return {reg};
    }
    if (const auto* b = ON_Brep::Cast(&g)) return upFaces(*b, tol);
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        return b ? upFaces(*b, tol) : std::vector<Region>{};
    }
    if (const auto* s = ON_Surface::Cast(&g)) {
        ON_Surface* dup = s->DuplicateSurface();
        ON_Brep b;
        if (dup && b.Create(dup)) return upFaces(b, tol);
        delete dup;
    }
    return {};
}

double areaOf(const std::vector<Region>& rs)
{
    double a = 0;
    for (const auto& r : rs) a += r.area();
    return a;
}

// The union's area of regions in plan (a cache by their points: worked out again only when they change).
double unionArea(const std::vector<Region>& rs, double eps)
{
    if (rs.empty()) return 0;
    if (rs.size() == 1) return rs[0].area();
    // A print of the points.
    unsigned long long h = 1469598103934665603ull;
    auto mix = [&h](double v) {
        const long long q = std::llround(v * 1000);
        h ^= (unsigned long long)q;
        h *= 1099511628211ull;
    };
    for (const auto& r : rs) {
        for (const auto& p : r.outer) mix(p.x), mix(p.y);
        for (const auto& hole : r.holes)
            for (const auto& p : hole) mix(p.x), mix(p.y);
        mix(1e9);
    }
    static std::mutex mu;
    static std::map<unsigned long long, double> cache;
    {
        std::lock_guard<std::mutex> lock(mu);
        if (auto it = cache.find(h); it != cache.end()) return it->second;
    }
    // Rings simplified first (a curved floor's ring has hundreds of points; the footprint needs far fewer).
    std::vector<Region> simple;
    for (const auto& r : rs) {
        Region s;
        s.outer = urban::simplify(r.outer, eps * 5);
        for (const auto& hole : r.holes) s.holes.push_back(urban::simplify(hole, eps * 5));
        if (s.outer.size() >= 3) simple.push_back(std::move(s));
    }
    // Rings the same as one already taken (a stack of equal floors) once only.
    std::vector<Region> distinct;
    for (auto& s : simple) {
        bool same = false;
        for (const auto& d : distinct)
            if (d.outer.size() == s.outer.size() && d.holes.size() == s.holes.size() &&
                std::equal(d.outer.begin(), d.outer.end(), s.outer.begin(), [eps](const Pt& a, const Pt& b) { return a.DistanceTo(b) <= eps; })) {
                same = true;
                break;
            }
        if (!same) distinct.push_back(std::move(s));
    }
    double area = 0;
    if (distinct.size() == 1) {
        area = distinct[0].area();
    } else {
        std::vector<urban::Seg> segs;
        for (const auto& r : distinct) urban::addSegments(r, segs);
        const auto parts = urban::regionWhere(segs, eps, [&distinct](const Pt& p) {
            for (const auto& r : distinct)
                if (r.contains(p)) return true;
            return false;
        });
        area = areaOf(parts);
    }
    std::lock_guard<std::mutex> lock(mu);
    if (cache.size() > 64) cache.clear();
    cache[h] = area;
    return area;
}

const char* const kUseKeys[] = {"res", "off", "com", "pub", "edu", "trn", "her"};

bool isProgrammeKey(const std::string& k)
{
    for (const char* u : kUseKeys)
        if (k == u) return true;
    return false;
}

std::string boundText(const Bound& b, const std::string& unit, const std::function<std::string(double)>& f)
{
    const std::string u = unit.empty() ? std::string() : (unit == "%" ? " %" : " " + unit);
    if (b.lo && b.hi) return f(*b.lo) + "–" + f(*b.hi) + u;
    if (b.hi) return "≤ " + f(*b.hi) + u;
    if (b.lo) return "≥ " + f(*b.lo) + u;
    return {};
}

std::string groupDigits(long long v)
{
    std::string s = std::to_string(v < 0 ? -v : v);
    for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), ",");
    return (v < 0 ? "-" : "") + s;
}

}  // namespace

// ================================================================================================== settings

bool Targets::any() const
{
    if (far.any() || coverage.any() || gfa.any() || floor.any()) return true;
    for (const auto& [k, b] : uses)
        if (b.any()) return true;
    return false;
}

bool parseBound(const json::Value& v, Bound& out, std::string* why)
{
    out = Bound{};
    auto number = [&](const json::Value& x, std::optional<double>& to) {
        if (x.isNull()) return true;
        if (!x.isNumber() || !std::isfinite(x.n)) return false;
        to = x.n;
        return true;
    };
    bool ok = true;
    if (v.isNull()) return true;
    if (v.isNumber()) ok = number(v, out.hi);
    else if (v.isArray()) ok = v.items.size() == 2 && number(v.items[0], out.lo) && number(v.items[1], out.hi);
    else if (v.isObject()) {
        for (const auto& [k, x] : v.fields) {
            if (k == "min") ok = ok && number(x, out.lo);
            else if (k == "max") ok = ok && number(x, out.hi);
            else ok = false;
        }
    } else ok = false;
    if (ok && out.lo && out.hi && *out.lo > *out.hi) ok = false;
    if (!ok && why) *why = "a target is a number (the most), [min, max] (null for an open end) or {\"min\": ..., \"max\": ...}, min not over max";
    return ok;
}

namespace {
json::Value boundJson(const Bound& b)
{
    json::Value o = json::Value::object();
    if (b.lo) o.set("min", json::Value::number(*b.lo));
    if (b.hi) o.set("max", json::Value::number(*b.hi));
    return o;
}
}  // namespace

json::Value settingsJson(const Settings& s)
{
    json::Value v = json::Value::object();
    if (!s.site.empty()) v.set("site", json::Value::string(s.site));
    json::Value t = json::Value::object();
    if (s.targets.far.any()) t.set("far", boundJson(s.targets.far));
    if (s.targets.coverage.any()) t.set("coverage", boundJson(s.targets.coverage));
    if (s.targets.gfa.any()) t.set("gfa", boundJson(s.targets.gfa));
    if (s.targets.floor.any()) t.set("floor", boundJson(s.targets.floor));
    json::Value u = json::Value::object();
    for (const auto& [k, b] : s.targets.uses)
        if (b.any()) u.set(k, boundJson(b));
    if (!u.fields.empty()) t.set("uses", std::move(u));
    if (!t.fields.empty()) v.set("targets", std::move(t));
    return v;
}

bool parseSettings(const json::Value& v, Settings& out, std::string* why)
{
    if (!v.isObject()) {
        if (why) *why = "the schedule's settings are an object";
        return false;
    }
    Settings s;
    if (const auto* site = v.get("site")) {
        if (!site->isString() && !site->isNull()) {
            if (why) *why = "site is an object's id (text)";
            return false;
        }
        s.site = site->isString() ? site->s : std::string();
    }
    if (const auto* t = v.get("targets")) {
        if (!t->isObject()) {
            if (why) *why = "targets is an object";
            return false;
        }
        for (const auto& [k, x] : t->fields) {
            std::string w;
            Bound* b = k == "far" ? &s.targets.far : k == "coverage" ? &s.targets.coverage : k == "gfa" ? &s.targets.gfa : k == "floor" ? &s.targets.floor : nullptr;
            if (b) {
                if (!parseBound(x, *b, &w)) {
                    if (why) *why = k + ": " + w;
                    return false;
                }
                continue;
            }
            if (k == "uses") {
                if (!x.isObject()) {
                    if (why) *why = "uses is an object: use -> [min, max] percent";
                    return false;
                }
                for (const auto& [use, ub] : x.fields) {
                    Bound bb;
                    if (!parseBound(ub, bb, &w)) {
                        if (why) *why = "uses." + use + ": " + w;
                        return false;
                    }
                    const std::string key = useKey(use);
                    auto it = std::find_if(s.targets.uses.begin(), s.targets.uses.end(), [&](const auto& p) { return p.first == key; });
                    if (it != s.targets.uses.end()) it->second = bb;
                    else s.targets.uses.push_back({key, bb});
                }
                continue;
            }
            if (why) *why = "targets." + k + ": no such target (far, coverage, gfa, floor, uses)";
            return false;
        }
    }
    out = std::move(s);
    return true;
}

Settings settingsOf(const Document& doc)
{
    Settings s;
    bool found = false;
    const std::string text = documentTextValue(doc, kKey, &found);
    if (!found || text.empty()) return s;
    if (auto v = json::parse(text)) parseSettings(*v, s);
    return s;
}

void setSettings(Document& doc, const Settings& s, const std::string& step)
{
    const json::Value v = settingsJson(s);
    doc.changeDocumentText(kKey, v.fields.empty() ? std::string() : json::write(v), step);
}

std::optional<double> siteArea(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return std::nullopt;
    const double metre = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const double a = areaOf(planOf(*o->geometry, 1e-4 * metre)) / (metre * metre);
    return a > 0 ? std::optional<double>(a) : std::nullopt;
}

std::string useKey(const std::string& use)
{
    const std::string u = lower(use);
    auto any = [&u](std::initializer_list<const char*> words) {
        for (const char* w : words)
            if (has(u, w)) return true;
        return false;
    };
    if (u.empty()) return {};
    if (isProgrammeKey(u)) return u;
    if (any({"retail", "shop", "commerc", "store", "restaurant", "cafe", "market", "mall", "商业", "商铺", "零售", "餐"})) return "com";
    if (any({"office", "work", "办公"})) return "off";
    if (any({"school", "educat", "class", "teach", "教育", "学校", "教室"})) return "edu";
    if (any({"transport", "parking", "garage", "station", "car park", "交通", "停车", "车库"})) return "trn";
    if (any({"heritage", "historic", "保留", "历史"})) return "her";
    if (any({"public", "lobby", "communit", "culture", "cultural", "museum", "library", "civic", "gallery", "公共", "文化", "大堂", "社区"}))
        return "pub";
    if (any({"resid", "housing", "house", "home", "apartment", "flat", "dwelling", "living", "bedroom", "kitchen", "住宅", "居住", "公寓",
             "卧室", "客厅", "厨房"}))
        return "res";
    return u;
}

std::string useLabel(const std::string& key, bool zh)
{
    if (key.empty()) return zh ? "未分配" : "Unassigned";
    const DiagramStyle& st = diagramStyle();
    if (auto it = st.programs.find(key); it != st.programs.end() && !it->second.label.empty())
        return zh && !it->second.labelZh.empty() ? it->second.labelZh : it->second.label;
    std::string s = key;
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = char(s[0] - 'a' + 'A');
    return s;
}

// ================================================================================================== the table

const FloorRow* Table::largest() const
{
    const FloorRow* best = nullptr;
    for (const auto& f : floors)
        if (!best || f.m2 > best->m2) best = &f;
    return best;
}

std::string areaText(double m2) { return groupDigits(std::llround(m2)); }
std::string farText(double v) { return fmt(v, "%.2f"); }
std::string percentText(double v) { return fmt(v, "%.1f"); }

Table compute(const Document& doc) { return compute(doc, options::modelFilter(doc)); }

Table compute(const Document& doc, const std::function<bool(const Object&)>& counts)
{
    auto left = [&](const Object& o) { return counts && !counts(o); };  // card 51C: another design option
    Table t;
    t.units = unitsShort(doc.units());
    t.metre = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    if (!(t.metre > 0)) t.metre = 1;
    const double M2 = t.metre * t.metre;
    const double tol = 1e-4 * t.metre;
    const Settings settings = settingsOf(doc);
    t.targets = settings.targets;

    // Levels: name and elevation by lasting id.
    struct Lv {
        std::string name;
        double z = 0;
    };
    std::map<std::string, Lv> levels;
    std::map<std::string, std::string> levelByName;
    for (const Object& o : doc.objects()) {
        if (!ON_UuidIsNil(o.space)) continue;
        if (auto d = dataOf(o); d && d->kind == Kind::Level) {
            Lv l;
            l.name = o.name.empty() ? "Level " + std::to_string(o.id) : o.name;
            l.z = d->params.num("elevation", 0);
            levels[key(o.uuid)] = l;
            levelByName[l.name] = key(o.uuid);
        }
    }

    std::vector<Region> plan;  // every floor's, for the footprint (model units)
    std::map<std::string, FloorRow> rows;  // by row key

    // 51A: the mass floors.
    std::set<std::string> massLevels;
    for (const auto& f : floors::floorAreas(doc, counts)) {
        FloorRow& r = rows["mass:" + f.level];
        if (r.objects.empty()) {
            r.label = f.levelName.empty() ? "?" : f.levelName;
            r.z = f.elevation;
            r.source = "mass";
            r.pieces = 0;
        }
        r.m2 += f.counted / M2;
        r.lowM2 += f.lowArea / M2;
        r.pieces += 1;
        r.objects.push_back(f.slab);
        massLevels.insert(f.level);
        if (const Object* o = doc.find(f.slab))
            if (auto d = dataOf(*o)) {
                Region g;
                const auto loops = detail::loopsOf(*d);
                for (size_t k = 0; k < loops.size(); ++k) {
                    Ring ring;
                    for (const auto& q : loops[k]) ring.push_back(Pt(q.x, q.y));
                    if (ring.size() < 3) continue;
                    if (k == 0) {
                        if (urban::signedArea(ring) < 0) std::reverse(ring.begin(), ring.end());
                        g.outer = ring;
                    } else {
                        if (urban::signedArea(ring) > 0) std::reverse(ring.begin(), ring.end());
                        g.holes.push_back(ring);
                    }
                }
                if (g.outer.size() >= 3) plan.push_back(std::move(g));
            }
    }

    // 35A rooms: their uses; on a level with no mass floor, its floor area too.
    std::map<std::string, std::map<std::string, double>> roomUses;  // row key -> use -> m2
    for (const Object& o : doc.objects()) {
        if (!ON_UuidIsNil(o.space) || left(o)) continue;
        auto d = dataOf(o);
        if (!d || d->kind != Kind::Room || ON_Point::Cast(o.geometry.get())) continue;
        const double a = std::abs(d->facts.num("area", 0)) / M2;
        if (!(a > 0)) continue;
        std::string lk = d->params.str("level");
        if (!levels.count(lk))
            if (auto it = levelByName.find(lk); it != levelByName.end()) lk = it->second;
        const bool onMass = massLevels.count(lk) > 0;
        const std::string rowKey = (onMass ? "mass:" : "rooms:") + lk;
        FloorRow& r = rows[rowKey];
        if (!onMass) {
            if (r.objects.empty()) {
                auto lv = levels.find(lk);
                r.label = lv != levels.end() ? lv->second.name : (o.geometry ? "+" + fmt(o.geometry->BoundingBox().m_min.z / t.metre, "%.1f") + " m" : "?");
                r.z = lv != levels.end() ? lv->second.z : (o.geometry ? o.geometry->BoundingBox().m_min.z : 0);
                r.source = "rooms";
                r.pieces = 0;
            }
            r.m2 += a;
            r.pieces += 1;
            if (o.geometry)
                for (auto& g : planOf(*o.geometry, tol)) plan.push_back(std::move(g));
        }
        r.objects.push_back(o.id);
        roomUses[rowKey][useKey(d->params.str("use"))] += a;
    }

    // Floor plates with a programme role (not architecture objects).
    for (const Object& o : doc.objects()) {
        if (!ON_UuidIsNil(o.space) || !o.geometry || isArch(o) || left(o)) continue;
        const std::string role = diagramRoleOf(o.userStrings);
        if (role.rfind("program:", 0) != 0) continue;
        auto regions = planOf(*o.geometry, tol);
        const double a = areaOf(regions) / M2;
        if (!(a > 0)) continue;
        const ON_BoundingBox bb = o.geometry->BoundingBox();
        std::string label = diagramFloorFromName(o.name);
        std::string rowKey;
        if (label.empty()) {
            // By height: plates within 0.25 m are one floor.
            const long long band = std::llround(bb.m_min.z / (0.25 * t.metre));
            rowKey = "plates:z" + std::to_string(band);
            label = "+" + fmt(bb.m_min.z / t.metre, "%.1f") + " m";
        } else {
            rowKey = "plates:" + label;
        }
        FloorRow& r = rows[rowKey];
        if (r.objects.empty()) {
            r.label = label;
            r.z = bb.m_min.z;
            r.source = "plates";
            r.pieces = 0;
        }
        r.z = std::min(r.z, bb.m_min.z);
        r.m2 += a;
        r.pieces += 1;
        r.objects.push_back(o.id);
        roomUses[rowKey][role.substr(8)] += a;
        for (auto& g : regions) plan.push_back(std::move(g));
    }

    // Each row's uses (rooms on a floor never count for more than the floor).
    for (auto& [k, r] : rows) {
        auto it = roomUses.find(k);
        if (it == roomUses.end()) continue;
        double sum = 0;
        for (const auto& [u, a] : it->second)
            if (!u.empty()) sum += a;
        const double scale = sum > r.m2 && sum > 0 ? r.m2 / sum : 1;
        for (const auto& [u, a] : it->second)
            if (!u.empty() && a > 0) r.uses.push_back({u, a * scale, r.m2 > 0 ? 100 * a * scale / r.m2 : 0});
        std::sort(r.uses.begin(), r.uses.end(), [](const UseArea& a, const UseArea& b) { return a.m2 > b.m2; });
    }
    for (auto& [k, r] : rows)
        if (r.m2 > 0 || r.lowM2 > 0) t.floors.push_back(std::move(r));
    std::stable_sort(t.floors.begin(), t.floors.end(), [](const FloorRow& a, const FloorRow& b) { return a.z < b.z; });

    std::map<std::string, double> uses;
    for (const auto& f : t.floors) {
        t.gfa += f.m2;
        t.low += f.lowM2;
        for (const auto& u : f.uses) uses[u.key] += u.m2;
    }
    double assigned = 0;
    for (const auto& [k, a] : uses) {
        t.uses.push_back({k, a, t.gfa > 0 ? 100 * a / t.gfa : 0});
        assigned += a;
    }
    std::sort(t.uses.begin(), t.uses.end(), [](const UseArea& a, const UseArea& b) { return a.m2 > b.m2; });
    t.unassigned = std::max(0.0, t.gfa - assigned);
    t.footprint = unionArea(plan, 0.001 * t.metre) / M2;

    // The site.
    auto siteOf = [&](const Object& o) -> std::optional<double> {
        if (!o.geometry) return std::nullopt;
        const double a = areaOf(planOf(*o.geometry, tol)) / M2;
        return a > 0 ? std::optional<double>(a) : std::nullopt;
    };
    if (!settings.site.empty()) {
        const Object* o = byKey(doc, settings.site);
        if (o) t.site = siteOf(*o);
        if (o && t.site) {
            t.siteId = o->id;
            t.siteName = o->name.empty() ? "picked" : o->name;
        } else {
            t.siteGone = true;
            t.notes.push_back(o ? "the site picked is not a closed curve or a flat plate" : "the site picked is no longer in the model");
        }
    } else {
        std::vector<const Object*> found;
        for (const Object& o : doc.objects()) {
            if (!ON_UuidIsNil(o.space) || !o.geometry || left(o)) continue;
            const std::string n = lower(o.name);
            const bool named = n.rfind("site", 0) == 0 || has(n, "用地") || has(n, "红线");
            if ((diagramRoleOf(o.userStrings) == "lot" || named) && siteOf(o)) found.push_back(&o);
        }
        if (found.size() == 1) {
            t.site = siteOf(*found[0]);
            t.siteId = found[0]->id;
            t.siteAuto = true;
            t.siteName = found[0]->name.empty() ? "lot" : found[0]->name;
        } else if (found.size() > 1) {
            t.notes.push_back(std::to_string(found.size()) + " objects could be the site (lots or named Site): pick one");
        }
    }
    if (t.site && *t.site > 0) {
        t.far = t.gfa / *t.site;
        t.coverage = 100 * t.footprint / *t.site;
    }

    // The checks.
    auto check = [&](const std::string& id, const std::string& label, const Bound& b, std::optional<double> value, const std::string& unit,
                     const std::function<std::string(double)>& f) {
        if (!b.any()) return;
        Check c;
        c.id = id, c.label = label, c.bound = b, c.value = value, c.unit = unit;
        const std::string u = unit.empty() ? std::string() : (unit == "%" ? " %" : " " + unit);
        if (!value) {
            c.text = label + ": no site picked (target " + boundText(b, unit, f) + ")";
        } else {
            if (b.hi && *value > *b.hi + 1e-9) c.over = *value - *b.hi;
            else if (b.lo && *value < *b.lo - 1e-9) c.over = *value - *b.lo;
            // Within what is shown (FAR 2.504 shown as 2.50 under a 2.50 target passes).
            if (f(std::abs(c.over)) == f(0)) c.over = 0;
            c.ok = c.over == 0;
            c.text = label + " " + f(*value) + u +
                     (c.over > 0 ? " over " + f(*b.hi) + u + " by " + f(c.over)
                                 : c.over < 0 ? " under " + f(*b.lo) + u + " by " + f(-c.over)
                                              : " within " + boundText(b, unit, f));
        }
        t.checks.push_back(c);
    };
    check("far", "FAR", t.targets.far, t.far, "", farText);
    check("coverage", "Coverage", t.targets.coverage, t.coverage, "%", percentText);
    check("gfa", "GFA", t.targets.gfa, t.gfa, "m2", areaText);
    if (t.targets.floor.any()) {
        const Bound& b = t.targets.floor;
        Check c;
        c.id = "floor", c.label = "Floor area", c.bound = b, c.unit = "m2";
        std::vector<std::string> over;
        double worst = 0;
        for (const auto& f : t.floors) {
            double o = 0;
            if (b.hi && f.m2 > *b.hi + 1e-9) o = f.m2 - *b.hi;
            else if (b.lo && f.m2 < *b.lo - 1e-9) o = f.m2 - *b.lo;
            if (areaText(std::abs(o)) == "0") o = 0;
            if (o != 0) {
                over.push_back(f.label);
                if (std::abs(o) > std::abs(worst)) worst = o;
            }
        }
        const FloorRow* big = t.largest();
        c.value = big ? big->m2 : 0;
        c.over = worst;
        c.ok = over.empty();
        for (size_t i = 0; i < over.size(); ++i) c.where += (i ? ", " : "") + over[i];
        if (c.ok) c.text = "Every floor within " + boundText(b, "m2", areaText);
        else
            c.text = std::to_string(over.size()) + (over.size() == 1 ? " floor " : " floors ") + (worst > 0 ? "over " + areaText(*b.hi) : "under " + areaText(*b.lo)) +
                     " m2 (" + c.where + "), the most by " + areaText(std::abs(worst)) + " m2";
        t.checks.push_back(c);
    }
    for (const auto& [k, b] : t.targets.uses) {
        double share = 0;
        for (const auto& u : t.uses)
            if (u.key == k) share = u.share;
        check("use:" + k, useLabel(k) + " share", b, t.gfa > 0 ? std::optional<double>(share) : std::nullopt, "%", percentText);
    }
    for (const auto& c : t.checks)
        if (!c.ok) ++t.failing;
    // Card 52C: the structure layouts' totals (member length, nodes, panels), as their summary dots carry them.
    for (const auto& lt : structure::layoutTotals(doc, counts))  // card 51C: the primary options' only
        t.structure.push_back({lt.system, lt.name, lt.lengthM, lt.nodes, lt.panels, lt.nonPlanar, lt.members, lt.leaveMm, lt.outOfRange, lt.quickLine});
    // Card 59F: the curtain walls' totals, once a building (each of its pieces carries them).
    {
        std::set<std::string> seen;
        Table::CurtainRow cw;
        for (const Object& o : doc.objects()) {
            if (counts && !counts(o)) continue;
            std::string totals, run;
            for (const auto& [k, v] : o.userStrings) {
                if (k == "building.curtain") totals = v;
                else if (k == "mass.building.run") run = v;
            }
            if (totals.empty() || !seen.insert(run.empty() ? std::to_string(o.id) : run).second) continue;
            std::map<std::string, std::string> f;
            std::stringstream ss(totals);
            for (std::string item; std::getline(ss, item, ';');)
                if (const size_t eq = item.find('='); eq != std::string::npos) f[item.substr(0, eq)] = item.substr(eq + 1);
            auto n = [&](const char* key) { return f.count(key) ? std::atof(f[key].c_str()) : 0.0; };
            ++cw.buildings;
            cw.panels += int(n("panels")), cw.flat += int(n("flat")), cw.coldBent += int(n("cold_bent")), cw.curved += int(n("curved"));
            cw.glassM2 += n("glass_m2"), cw.spandrelM2 += n("spandrel_m2"), cw.maxWarpMm = std::max(cw.maxWarpMm, n("max_warp_mm"));
        }
        // Batch 53E: curtain wall objects count as their own (their glass, spandrels and flat panels); with them the
        // components: columns, beams, railings, curtain walls, stairs.
        Table::ComponentsRow cr;
        const double m = t.metre > 0 ? t.metre : 1;
        for (const Object& o : doc.objects()) {
            if (counts && !counts(o)) continue;
            const Kind k = kindOf(o);
            if (k != Kind::Column && k != Kind::Beam && k != Kind::Railing && k != Kind::CurtainWall && k != Kind::Stair) continue;
            const auto d = dataOf(o);
            if (!d) continue;
            if (k == Kind::Column) ++cr.columns;
            else if (k == Kind::Beam) ++cr.beams, cr.beamM += d->facts.num("span", 0) / m;
            else if (k == Kind::Railing) ++cr.railings, cr.railingM += d->facts.num("length", 0) / m;
            else if (k == Kind::Stair) ++cr.stairs;
            else {
                ++cr.curtainWalls;
                const double g = d->facts.num("glass_area", 0) / (m * m), sp = d->facts.num("spandrel_area", 0) / (m * m);
                cr.curtainM2 += g + sp;
                const int panels = int(d->facts.num("panels", 0)), flat = int(d->facts.num("flat_panels", 0));
                ++cw.objects;
                cw.panels += panels, cw.flat += flat, cw.coldBent += std::max(0, panels - flat);
                cw.glassM2 += g, cw.spandrelM2 += sp;
            }
        }
        if (cw.buildings > 0 || cw.objects > 0) t.curtain = cw;
        if (cr.columns + cr.beams + cr.railings + cr.curtainWalls > 0) t.components = cr;  // stairs alone: no section
    }
    return t;
}

// ================================================================================================== changes

std::map<std::string, double> numbers(const Table& t)
{
    std::map<std::string, double> n;
    n["gfa"] = t.gfa;
    n["low"] = t.low;
    n["footprint"] = t.footprint;
    n["floors"] = double(t.floors.size());
    n["unassigned"] = t.unassigned;
    if (t.site) n["site"] = *t.site;
    if (t.far) n["far"] = *t.far;
    if (t.coverage) n["coverage"] = *t.coverage;
    for (const auto& u : t.uses) n["use:" + u.key] = u.share;
    for (const auto& f : t.floors) {
        n["floor:" + f.label] += f.m2;
        n["floorlow:" + f.label] += f.lowM2;
    }
    if (t.curtain) n["curtain:glass"] = t.curtain->glassM2;  // card 59F
    if (t.components) {  // batch 53E
        n["components:columns"] = t.components->columns;
        n["components:beams"] = t.components->beams;
    }
    return n;
}

namespace {
// The kind of number a key holds: 0 area, 1 FAR, 2 percent, 3 a count.
int kindOfKey(const std::string& k)
{
    if (k == "far") return 1;
    if (k == "coverage" || k.rfind("use:", 0) == 0) return 2;
    if (k == "floors" || k.rfind("components:", 0) == 0) return 3;  // batch 53E: counts
    return 0;
}
std::string signedText(int kind, double d)
{
    const std::string sign = d >= 0 ? "+" : "−";
    const double a = std::abs(d);
    switch (kind) {
    case 1: return sign + farText(a);
    case 2: return sign + percentText(a) + " %";
    case 3: return sign + std::to_string(std::llround(a));
    default: return sign + areaText(a) + " m²";
    }
}
}  // namespace

std::vector<Change> changes(const Table& before, const Table& after)
{
    std::vector<Change> out;
    const auto a = numbers(before), b = numbers(after);
    std::set<std::string> keys;
    for (const auto& [k, v] : a) keys.insert(k);
    for (const auto& [k, v] : b) keys.insert(k);
    for (const auto& k : keys) {
        const auto ia = a.find(k), ib = b.find(k);
        const double va = ia != a.end() ? ia->second : 0, vb = ib != b.end() ? ib->second : 0;
        const int kind = kindOfKey(k);
        const double step = kind == 1 ? 0.005 : kind == 2 ? 0.05 : kind == 3 ? 0.5 : 0.5;
        // A number that came or went (a site picked, a floor added) is no change of a number: the row is new or gone.
        if (ia == a.end() || ib == b.end()) continue;
        if (std::abs(vb - va) < step) continue;
        out.push_back({k, va, vb, signedText(kind, vb - va)});
    }
    return out;
}

// ================================================================================================== JSON and CSV

json::Value toJson(const Table& t)
{
    auto num = [](double v) { return json::Value::number(std::round(v * 1000) / 1000); };
    json::Value v = json::Value::object();
    v.set("units", json::Value::string(t.units));
    v.set("gfa_m2", num(t.gfa));
    v.set("low_headroom_m2", num(t.low));
    v.set("footprint_m2", num(t.footprint));
    v.set("floors_count", json::Value::number(double(t.floors.size())));
    if (const FloorRow* big = t.largest()) {
        json::Value l = json::Value::object();
        l.set("floor", json::Value::string(big->label));
        l.set("m2", num(big->m2));
        v.set("largest_floor", std::move(l));
    }
    if (t.site) {
        json::Value s = json::Value::object();
        s.set("m2", num(*t.site));
        s.set("id", json::Value::number(double(t.siteId)));
        s.set("name", json::Value::string(t.siteName));
        s.set("found", json::Value::string(t.siteAuto ? "found (the lot or the object named Site)" : "picked"));
        v.set("site", std::move(s));
    } else {
        v.set("site", json::Value());
    }
    v.set("far", t.far ? num(*t.far) : json::Value());
    v.set("coverage_pct", t.coverage ? num(*t.coverage) : json::Value());
    json::Value uses = json::Value::array();
    for (const auto& u : t.uses) {
        json::Value e = json::Value::object();
        e.set("use", json::Value::string(u.key));
        e.set("label", json::Value::string(useLabel(u.key)));
        e.set("m2", num(u.m2));
        e.set("share_pct", num(u.share));
        uses.push(std::move(e));
    }
    v.set("uses", std::move(uses));
    v.set("unassigned_m2", num(t.unassigned));
    json::Value fl = json::Value::array();
    for (const auto& f : t.floors) {
        json::Value e = json::Value::object();
        e.set("floor", json::Value::string(f.label));
        e.set("elevation_m", num(f.z / t.metre));
        e.set("m2", num(f.m2));
        e.set("low_headroom_m2", num(f.lowM2));
        e.set("pieces", json::Value::number(f.pieces));
        e.set("from", json::Value::string(f.source));
        json::Value fu = json::Value::object();
        for (const auto& u : f.uses) fu.set(u.key, num(u.m2));
        e.set("uses_m2", std::move(fu));
        json::Value ids = json::Value::array();
        for (ObjectId id : f.objects) ids.push(json::Value::number(double(id)));
        e.set("ids", std::move(ids));
        fl.push(std::move(e));
    }
    v.set("floors", std::move(fl));
    json::Value checks = json::Value::array();
    for (const auto& c : t.checks) {
        json::Value e = json::Value::object();
        e.set("target", json::Value::string(c.id));
        e.set("ok", json::Value::boolean(c.ok));
        e.set("value", c.value ? num(*c.value) : json::Value());
        e.set("bound", boundJson(c.bound));
        if (c.over != 0) e.set(c.over > 0 ? "over_by" : "under_by", num(std::abs(c.over)));
        if (!c.where.empty()) e.set("floors", json::Value::string(c.where));
        e.set("text", json::Value::string(c.text));
        checks.push(std::move(e));
    }
    v.set("checks", std::move(checks));
    v.set("failing", json::Value::number(t.failing));
    if (!t.notes.empty()) {
        json::Value n = json::Value::array();
        for (const auto& s : t.notes) n.push(json::Value::string(s));
        v.set("notes", std::move(n));
    }
    if (!t.structure.empty()) {  // card 52C
        json::Value a = json::Value::array();
        for (const auto& r : t.structure) {
            json::Value e = json::Value::object();
            e.set("system", json::Value::string(r.system));
            e.set("name", json::Value::string(r.name));
            e.set("total_length_m", num(r.lengthM));
            e.set("members", json::Value::number(r.members));
            e.set("nodes", json::Value::number(r.nodes));
            e.set("panels", json::Value::number(r.panels));
            e.set("panels_not_flat", json::Value::number(r.notFlat));
            if (r.outOfRange >= 0) {  // card 52D
                e.set("leave_mm", json::Value::number(std::round(r.leaveMm)));
                e.set("out_of_range", json::Value::number(r.outOfRange));
                e.set("quick", json::Value::string(r.quick));
            }
            a.push(std::move(e));
        }
        v.set("structure", std::move(a));
    }
    if (t.curtain) {  // card 59F
        const Table::CurtainRow& c = *t.curtain;
        json::Value e = json::Value::object();
        e.set("buildings", json::Value::number(c.buildings));
        e.set("glass_m2", num(c.glassM2));
        e.set("spandrel_m2", num(c.spandrelM2));
        e.set("panels", json::Value::number(c.panels));
        e.set("flat", json::Value::number(c.flat));
        e.set("cold_bent", json::Value::number(c.coldBent));
        e.set("curved_or_folded", json::Value::number(c.curved));
        e.set("max_warp_mm", json::Value::number(std::round(c.maxWarpMm)));
        if (c.objects) e.set("objects", json::Value::number(c.objects));  // batch 53E
        v.set("curtain_wall", std::move(e));
    }
    if (t.components) {  // batch 53E
        const Table::ComponentsRow& c = *t.components;
        json::Value e = json::Value::object();
        e.set("columns", json::Value::number(c.columns));
        e.set("beams", json::Value::number(c.beams));
        e.set("beams_m", num(c.beamM));
        e.set("railings", json::Value::number(c.railings));
        e.set("railings_m", num(c.railingM));
        e.set("curtain_walls", json::Value::number(c.curtainWalls));
        e.set("curtain_walls_m2", num(c.curtainM2));
        e.set("stairs", json::Value::number(c.stairs));
        v.set("components", std::move(e));
    }
    return v;
}

std::string csv(const Table& t)
{
    auto q = [](const std::string& s) {
        if (s.find_first_of(",\"\n") == std::string::npos) return s;
        std::string o = "\"";
        for (char c : s) o += c == '"' ? std::string("\"\"") : std::string(1, c);
        return o + "\"";
    };
    auto plain = [](double v, const char* f) { return fmt(v, f); };
    auto targetOf = [&t](const std::string& id) -> const Check* {
        for (const auto& c : t.checks)
            if (c.id == id) return &c;
        return nullptr;
    };
    auto boundPlain = [](const Bound& b) {
        std::string s;
        if (b.lo) s += ">=" + fmt(*b.lo, "%g");
        if (b.hi) s += std::string(s.empty() ? "" : " ") + "<=" + fmt(*b.hi, "%g");
        return s;
    };
    std::string o = "item,value,unit,target,status\n";
    auto row = [&](const std::string& item, const std::string& value, const std::string& unit, const std::string& id) {
        const Check* c = id.empty() ? nullptr : targetOf(id);
        std::string status;
        if (c) status = !c->value ? "no site" : c->ok ? "ok" : (c->over > 0 ? "over by " : "under by ") + fmt(std::abs(c->over), unit == "m2" ? "%.0f" : unit == "%" ? "%.1f" : "%.2f");
        o += q(item) + "," + value + "," + unit + "," + q(c ? boundPlain(c->bound) : std::string()) + "," + q(status) + "\n";
    };
    row("GFA", plain(t.gfa, "%.1f"), "m2", "gfa");
    row("Low headroom", plain(t.low, "%.1f"), "m2", "");
    row("Footprint", plain(t.footprint, "%.1f"), "m2", "");
    row("Site", t.site ? plain(*t.site, "%.1f") : std::string(), "m2", "");
    row("FAR", t.far ? plain(*t.far, "%.3f") : std::string(), "", "far");
    row("Coverage", t.coverage ? plain(*t.coverage, "%.2f") : std::string(), "%", "coverage");
    row("Floors", std::to_string(t.floors.size()), "", "");
    if (const FloorRow* big = t.largest()) row("Largest floor (" + big->label + ")", plain(big->m2, "%.1f"), "m2", "floor");
    for (const auto& u : t.uses) row(useLabel(u.key) + " share", plain(u.share, "%.2f"), "%", "use:" + u.key);
    row("Unassigned", plain(t.unassigned, "%.1f"), "m2", "");
    o += "\nfloor,elevation_m,area_m2,low_headroom_m2,pieces,from";
    std::vector<std::string> keys;
    for (const auto& u : t.uses) keys.push_back(u.key);
    for (const auto& k : keys) o += "," + q(useLabel(k) + " m2");
    o += "\n";
    for (auto it = t.floors.rbegin(); it != t.floors.rend(); ++it) {
        const FloorRow& f = *it;
        o += q(f.label) + "," + plain(f.z / t.metre, "%.3f") + "," + plain(f.m2, "%.2f") + "," + plain(f.lowM2, "%.2f") + "," + std::to_string(f.pieces) + "," + f.source;
        for (const auto& k : keys) {
            double a = 0;
            for (const auto& u : f.uses)
                if (u.key == k) a = u.m2;
            o += "," + plain(a, "%.2f");
        }
        o += "\n";
    }
    if (!t.structure.empty()) {  // card 52C
        o += "\nstructure,total_length_m,members,nodes,panels,panels_not_flat,leave_mm,out_of_range\n";
        for (const auto& r : t.structure)
            o += q(r.name) + "," + plain(r.lengthM, "%.1f") + "," + std::to_string(r.members) + "," + std::to_string(r.nodes) + "," + std::to_string(r.panels) + "," +
                 std::to_string(r.notFlat) + "," + (r.outOfRange >= 0 ? plain(r.leaveMm, "%.0f") : std::string()) + "," +
                 (r.outOfRange >= 0 ? std::to_string(r.outOfRange) : std::string()) + "\n";
    }
    if (t.curtain) {  // card 59F
        const Table::CurtainRow& c = *t.curtain;
        o += "\ncurtain_wall,glass_m2,spandrel_m2,panels,flat,cold_bent,curved_or_folded,max_warp_mm\n";
        o += std::to_string(c.buildings) + "," + plain(c.glassM2, "%.1f") + "," + plain(c.spandrelM2, "%.1f") + "," + std::to_string(c.panels) + "," + std::to_string(c.flat) + "," +
             std::to_string(c.coldBent) + "," + std::to_string(c.curved) + "," + plain(c.maxWarpMm, "%.0f") + "\n";
    }
    if (t.components) {  // batch 53E
        const Table::ComponentsRow& c = *t.components;
        o += "\ncomponents,columns,beams,beams_m,railings,railings_m,curtain_walls,curtain_walls_m2,stairs\n";
        o += "objects," + std::to_string(c.columns) + "," + std::to_string(c.beams) + "," + plain(c.beamM, "%.1f") + "," + std::to_string(c.railings) + "," +
             plain(c.railingM, "%.1f") + "," + std::to_string(c.curtainWalls) + "," + plain(c.curtainM2, "%.1f") + "," + std::to_string(c.stairs) + "\n";
    }
    return o;
}

// ================================================================================================== the card

namespace {

struct Words {
    const char *gfa, *floors1, *floorsN, *largest, *far, *coverage, *site, *low, *footprint, *uses, *byFloor, *unassigned, *noSite,
        *pickSite, *target, *over, *under, *missed1, *missedN, *more, *fewer, *empty1, *empty2, *average, *title, *siteFound, *floorWord,
        *maxWord;
};
const Words kEn = {"GROSS FLOOR AREA", "1 floor", "%d floors", "largest", "FAR", "Coverage", "Site", "Low headroom", "Footprint", "USE",
                   "BY FLOOR", "Unassigned", "—", "pick a site", "target", "over by", "under by", "1 target missed", "%d targets missed",
                   "Show all numbers", "Show fewer", "No floors yet.", "Cut floors from a mass (FloorsFromMass), draw rooms, or give flat plates a programme role.",
                   "Average floor", "AREA SCHEDULE", "found", "Floor", "max"};
const Words kZh = {"总建筑面积", "1 层", "%d 层", "最大", "容积率", "建筑密度", "用地", "净高不足", "基底", "功能", "按层", "未分配", "—",
                   "选用地红线", "目标", "超出", "不足", "1 项未达标", "%d 项未达标", "显示全部", "收起", "还没有楼层。",
                   "从体块切出楼层（FloorsFromMass）、画房间，或给平板设功能角色。", "平均每层", "面积明细", "自动", "楼层", "最大"};

struct Pen {
    DiagramTile* tile;
    const DiagramStyle* st;
    void text(double x, double y, const std::string& s, double size, double weight, const DiagramColor& c, bool end = false, double spacing = 0,
              double opacity = 1)
    {
        if (s.empty()) return;
        DiagramItem it;
        it.kind = DiagramItem::Kind::Text;
        it.layer = "text";
        it.center = ON_2dPoint(x, y);
        it.text = s;
        it.size = size;
        it.weight = weight;
        it.fill = true;
        it.fillColor = c;
        it.anchorEnd = end;
        it.letterSpacing = spacing;
        it.opacity = opacity;
        tile->items.push_back(std::move(it));
    }
    void rect(double x, double y, double w, double h, const DiagramColor& c, double opacity = 1, const std::string& layer = "fill")
    {
        if (w <= 0 || h <= 0) return;
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = layer;
        it.rings = {{ON_2dPoint(x, y), ON_2dPoint(x + w, y), ON_2dPoint(x + w, y + h), ON_2dPoint(x, y + h)}};
        it.fill = true;
        it.fillColor = c;
        it.fillOpacity = opacity;
        tile->items.push_back(std::move(it));
    }
    void frame(double x, double y, double w, double h, const DiagramColor& c, double width)
    {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = "line";
        it.rings = {{ON_2dPoint(x, y), ON_2dPoint(x + w, y), ON_2dPoint(x + w, y + h), ON_2dPoint(x, y + h)}};
        it.stroke = true;
        it.strokeColor = c;
        it.width = width;
        tile->items.push_back(std::move(it));
    }
    void line(double x0, double y0, double x1, double y1, const DiagramColor& c, double width, std::vector<double> dash = {}, double opacity = 1)
    {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polyline;
        it.layer = "line";
        it.rings = {{ON_2dPoint(x0, y0), ON_2dPoint(x1, y1)}};
        it.stroke = true;
        it.strokeColor = c;
        it.strokeOpacity = opacity;
        it.width = width;
        it.dash = std::move(dash);
        tile->items.push_back(std::move(it));
    }
    static double width(const std::string& s, double size, double spacing = 0)
    {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Text;
        it.text = s;
        it.size = size;
        it.letterSpacing = spacing;
        const ON_BoundingBox b = it.box();
        return b.IsValid() ? b.m_max.x - b.m_min.x : 0;
    }
};

// Words broken into lines no wider than `w` (estimated).
std::vector<std::string> wrap(const std::string& s, double size, double w)
{
    std::vector<std::string> lines;
    std::string cur;
    size_t i = 0;
    while (i < s.size()) {
        // The next word (a CJK character is a word of its own).
        size_t j = i;
        const unsigned char c = (unsigned char)s[i];
        if (c >= 0xE0) j = i + (c < 0xF0 ? 3 : 4);
        else {
            while (j < s.size() && s[j] != ' ' && (unsigned char)s[j] < 0xE0) ++j;
            if (j < s.size() && s[j] == ' ') ++j;
        }
        const std::string word = s.substr(i, j - i);
        if (!cur.empty() && Pen::width(cur + word, size) > w) {
            while (!cur.empty() && cur.back() == ' ') cur.pop_back();
            lines.push_back(cur);
            cur.clear();
        }
        cur += word;
        i = j;
    }
    while (!cur.empty() && cur.back() == ' ') cur.pop_back();
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

DiagramColor useColour(const DiagramStyle& st, const std::string& key, const std::vector<std::string>& others)
{
    if (auto it = st.programs.find(key); it != st.programs.end()) return it->second.color;
    // Uses outside the programmes: greys, darker each.
    static const char* const greys[] = {"#a7aaa5", "#8a8e89", "#c2c4bf", "#6f736e", "#b4b0a6"};
    const auto pos = std::find(others.begin(), others.end(), key);
    const size_t i = pos == others.end() ? 0 : size_t(pos - others.begin());
    return DiagramColor::parse(greys[i % 5]);
}

}  // namespace

CardLayout card(const Table& t, const DiagramStyle& st, const CardOptions& o)
{
    CardLayout out;
    DiagramTile& tile = out.tile;
    tile.w = o.width;
    Pen pen{&tile, &st};
    const Words& w = o.zh ? kZh : kEn;
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2"), rule = st.color("line"), red = st.color("op"), paper = st.color("paper");
    const DiagramColor none = st.color("side_dark");
    const DiagramColor sand{238, 230, 211};
    const double M = 16, W = o.width, right = W - M;
    const double spaced = 0.8;
    double y = o.panel ? 10 : 18;
    auto checkOf = [&t](const std::string& id) -> const Check* {
        for (const auto& c : t.checks)
            if (c.id == id) return &c;
        return nullptr;
    };
    auto flashOf = [&o](const std::string& k) -> const Flash* {
        auto it = o.flash.find(k);
        return it == o.flash.end() ? nullptr : &it->second;
    };
    auto wash = [&](const std::string& k, double y0, double h) {
        if (const Flash* f = flashOf(k); f && f->alpha > 0.002) pen.rect(0, y0, W, h, red, 0.16 * f->alpha, "flash");
    };
    auto deltaAt = [&](const std::string& k, double x, double yy, double size) {
        if (const Flash* f = flashOf(k); f && !f->delta.empty() && f->deltaAlpha > 0.01) pen.text(x, yy, f->delta, size, 600, red, true, 0, f->deltaAlpha);
    };
    auto header = [&](const std::string& s, const std::string& rightText = {}) {
        pen.text(M, y + 10, s, 8, 600, ink2, false, o.zh ? 0 : spaced);
        if (!rightText.empty()) pen.text(right, y + 10, rightText, 8, 400, ink2, true);
        y += 18;
    };
    auto hair = [&] {
        pen.line(M, y, right, y, rule, 0.75);
        y += 10;
    };

    if (!o.panel) {
        pen.text(M, y + 6, o.title.empty() ? w.title : o.title, 11, 700, ink, false, o.zh ? 0 : 0.1 * 11);
        y += 20;
    }

    // ---- the main number
    const FloorRow* big = t.largest();
    wash("gfa", y - 4, 70);
    pen.text(M, y + 10, w.gfa, 8, 600, ink2, false, o.zh ? 0 : spaced);
    const std::string gfaText = t.floors.empty() ? std::string("—") : areaText(t.gfa);
    const Check* gfaCheck = checkOf("gfa");
    const bool gfaBad = gfaCheck && !gfaCheck->ok;
    pen.text(M - 1, y + 44, gfaText, 28, 600, gfaBad ? red : ink);
    if (!t.floors.empty()) pen.text(M + Pen::width(gfaText, 28) + 3, y + 44, "m²", 12, 400, ink2);
    deltaAt("gfa", right, y + 44, 10);
    std::string sub;
    if (!t.floors.empty()) {
        char buf[64];
        std::snprintf(buf, sizeof buf, t.floors.size() == 1 ? w.floors1 : w.floorsN, int(t.floors.size()));
        sub = buf;
        if (big && t.floors.size() > 1) sub += std::string(" · ") + w.largest + " " + areaText(big->m2) + " m² (" + big->label + ")";
    } else {
        sub = w.empty1;
    }
    pen.text(M, y + 62, sub, 9, 400, ink2);
    y += 70;
    if (gfaBad) {
        pen.text(M, y + 4, std::string(gfaCheck->over > 0 ? w.over : w.under) + " " + areaText(std::abs(gfaCheck->over)) + " m² (" + w.target + " " +
                               boundText(gfaCheck->bound, "m²", areaText) + ")",
                 8.5, 600, red);
        y += 14;
    }
    if (t.failing > 0) {
        char buf[64];
        std::snprintf(buf, sizeof buf, t.failing == 1 ? w.missed1 : w.missedN, t.failing);
        const double bw = Pen::width(buf, 8.5) + 14;
        pen.rect(M, y, bw, 16, red, 1, "mark");
        pen.text(M + 7, y + 11.5, buf, 8.5, 600, paper);
        y += 24;
    }
    if (t.floors.empty()) {
        for (const auto& l : wrap(w.empty2, 9, right - M)) {
            pen.text(M, y + 8, l, 9, 400, ink2);
            y += 13;
        }
        y += 6;
    }
    hair();

    // ---- one number a row
    auto row = [&](const std::string& k, const std::string& label, const std::string& value, const std::string& unit, const Check* c,
                   const std::string& note, bool hotSite = false) {
        const bool bad = c && !c->ok;
        const bool second = !note.empty() || c || (o.flash.count(k) && !o.flash.at(k).delta.empty());
        const double h = second ? 34 : 26;
        wash(k, y - 4, h);
        pen.text(M, y + 13, label, 10, 400, ink);
        std::string under = note;
        if (c && !bad) under = std::string(w.target) + " " + boundText(c->bound, c->unit == "m2" ? "m²" : c->unit, c->id == "far" ? farText : c->unit == "%" ? percentText : areaText);
        if (c && bad && c->value) {
            const std::function<std::string(double)> f = c->id == "far" ? farText : c->unit == "%" ? percentText : areaText;
            under = std::string(w.target) + " " + boundText(c->bound, c->unit == "m2" ? "m²" : c->unit, f);
        }
        pen.text(M, y + 26, under, 8.5, 400, ink2);
        const double unitW = unit.empty() ? 0 : Pen::width(unit, 9) + 3;
        pen.text(right - unitW, y + 15, value, 15, 500, bad ? red : ink, true);
        if (!unit.empty()) pen.text(right, y + 15, unit, 9, 400, ink2, true);
        if (bad && c->value) {
            const std::function<std::string(double)> f = c->id == "far" ? farText : c->unit == "%" ? percentText : areaText;
            const std::string u = c->unit == "m2" ? " m²" : c->unit == "%" ? " %" : "";
            pen.text(right, y + 27, std::string(c->over > 0 ? w.over : w.under) + " " + f(std::abs(c->over)) + u, 8.5, 600, red, true);
        } else {
            deltaAt(k, right, y + 27, 8.5);
        }
        if (bad) pen.rect(0, y - 2, 3, h - 6, red, 1, "mark");
        if (hotSite) {
            ON_BoundingBox b;
            b.Set(ON_3dPoint(0, y - 4, 0), true);
            b.Set(ON_3dPoint(W, y + h - 4, 0), true);
            out.hot.push_back({"site", b});
        }
        y += h;
    };
    const bool noSite = !t.site;
    const std::string pick = t.siteGone ? std::string(o.zh ? "用地已不在，重选" : "site gone: pick again") : std::string(w.pickSite);
    row("far", w.far, t.far ? farText(*t.far) : std::string(w.noSite), "", checkOf("far"), noSite ? pick : std::string(), noSite && o.panel);
    row("coverage", w.coverage, t.coverage ? percentText(*t.coverage) : std::string(w.noSite), t.coverage ? "%" : "", checkOf("coverage"),
        noSite ? pick : std::string(), noSite && o.panel);
    row("site", w.site, t.site ? areaText(*t.site) : std::string(w.noSite), t.site ? "m²" : "", nullptr,
        t.site ? (t.siteAuto ? std::string(w.siteFound) + ": " + t.siteName : t.siteName == "picked" ? std::string() : t.siteName) : pick, o.panel);
    row("low", w.low, areaText(t.low), "m²", nullptr, t.gfa + t.low > 0 && t.low > 0 ? percentText(100 * t.low / (t.gfa + t.low)) + " % " + (o.zh ? "另计" : "apart") : std::string());
    if (o.all) {
        row("footprint", w.footprint, areaText(t.footprint), "m²", nullptr, {});
        if (!t.floors.empty()) row("average", w.average, areaText(t.gfa / double(t.floors.size())), "m²", nullptr, {});
    }

    // ---- uses
    std::vector<std::string> others;
    for (const auto& u : t.uses)
        if (!isProgrammeKey(u.key)) others.push_back(u.key);
    bool anyUseTarget = false;
    for (const auto& [k, b] : t.targets.uses) anyUseTarget = anyUseTarget || b.any();
    if (t.gfa > 0 && (!t.uses.empty() || anyUseTarget)) {
        y += 4;
        hair();
        header(w.uses);
        // A bar of shares.
        double x = M;
        const double bw = right - M;
        for (const auto& u : t.uses) {
            const double len = bw * u.m2 / t.gfa;
            pen.rect(x, y, std::max(0.0, len - 1), 10, useColour(st, u.key, others));
            x += len;
        }
        if (t.unassigned > 0) pen.rect(x, y, std::max(0.0, right - x), 10, none);
        // The share targets on it: a tick at each end.
        for (const auto& [k, b] : t.targets.uses) {
            double from = M;
            for (const auto& u : t.uses) {
                if (u.key == k) break;
                from += bw * u.m2 / t.gfa;
            }
            for (const auto& v : {b.lo, b.hi})
                if (v) pen.line(from + bw * *v / 100, y - 3, from + bw * *v / 100, y + 13, ink, 1);
        }
        y += 18;
        std::vector<UseArea> list = t.uses;
        for (const auto& [k, b] : t.targets.uses)
            if (std::none_of(list.begin(), list.end(), [&](const UseArea& u) { return u.key == k; })) list.push_back({k, 0, 0});
        for (const auto& u : list) {
            const Check* c = checkOf("use:" + u.key);
            const bool bad = c && !c->ok;
            const bool moved = o.flash.count("use:" + u.key) && !o.flash.at("use:" + u.key).delta.empty();
            const double h = c || moved ? 30 : 20;
            wash("use:" + u.key, y - 3, h);
            pen.rect(M, y + 2, 9, 9, useColour(st, u.key, others));
            pen.text(M + 16, y + 10.5, useLabel(u.key, o.zh), 10, 400, ink);
            pen.text(right - 78, y + 10.5, areaText(u.m2) + " m²", 8.5, 400, ink2, true);
            pen.text(right - 12, y + 11, percentText(u.share), 11, 500, bad ? red : ink, true);
            pen.text(right, y + 11, "%", 8.5, 400, ink2, true);
            if (c) {
                pen.text(M + 16, y + 23, std::string(w.target) + " " + boundText(c->bound, "%", percentText), 8.5, 400, ink2);
                if (bad) pen.text(right, y + 23, std::string(c->over > 0 ? w.over : w.under) + " " + percentText(std::abs(c->over)) + " %", 8.5, 600, red, true);
                else deltaAt("use:" + u.key, right, y + 23, 8.5);
            } else {
                deltaAt("use:" + u.key, right, y + 23, 8.5);
            }
            if (bad) pen.rect(0, y - 1, 3, h - 6, red, 1, "mark");
            y += h;
        }
        if (t.unassigned > 0.05) {
            pen.rect(M, y + 2, 9, 9, none);
            pen.text(M + 16, y + 10.5, w.unassigned, 10, 400, ink2);
            pen.text(right - 78, y + 10.5, areaText(t.unassigned) + " m²", 8.5, 400, ink2, true);
            pen.text(right - 12, y + 11, percentText(100 * t.unassigned / t.gfa), 11, 400, ink2, true);
            pen.text(right, y + 11, "%", 8.5, 400, ink2, true);
            y += 20;
        }
    }

    // ---- the floors, stacked as in a section (the top floor at the top)
    if (!t.floors.empty()) {
        y += 4;
        hair();
        double most = 0;
        for (const auto& f : t.floors) most = std::max(most, f.m2 + f.lowM2);
        const Check* fc = checkOf("floor");
        // The floor target drawn across the bars when it is near them; far above them it is only said.
        const bool lineShown = fc && fc->bound.hi && *fc->bound.hi <= most * 1.25;
        if (lineShown) most = std::max(most, *fc->bound.hi * 1.04);
        std::string right2 = std::string(w.maxWord) + " " + areaText(big ? big->m2 : 0) + " m²";
        if (fc && fc->bound.hi && !lineShown) right2 += std::string(" · ") + w.target + " ≤ " + areaText(*fc->bound.hi);
        header(w.byFloor, right2);
        std::set<std::string> overFloors;
        if (fc && !fc->ok)
            for (size_t a = 0; a <= fc->where.size();) {
                const size_t b = std::min(fc->where.find(", ", a), fc->where.size());
                overFloors.insert(fc->where.substr(a, b - a));
                a = b + 2;
            }
        const size_t n = t.floors.size();
        const double barH = std::clamp(168.0 / double(n), 3.0, 13.0), gap = barH >= 8 ? 3 : barH >= 5 ? 2 : 1;
        const double x0 = M + 30, x1 = right - (barH >= 8 ? 40 : 0), bw = x1 - x0;
        const size_t every = barH >= 8 ? 1 : size_t(std::ceil(9.0 / (barH + gap)));
        const double top = y;
        for (size_t i = 0; i < n; ++i) {
            const FloorRow& f = t.floors[n - 1 - i];
            const double yy = top + double(i) * (barH + gap);
            const bool bad = overFloors.count(f.label) > 0;
            wash("floor:" + f.label, yy - gap / 2, barH + gap);
            double x = x0;
            double used = 0;
            for (const auto& u : f.uses) {
                const double len = bw * u.m2 / most;
                pen.rect(x, yy, len, barH, useColour(st, u.key, others));
                x += len;
                used += u.m2;
            }
            const double rest = std::max(0.0, f.m2 - used);
            pen.rect(x, yy, bw * rest / most, barH, none);
            x += bw * rest / most;
            if (f.lowM2 > 0) pen.rect(x, yy, bw * f.lowM2 / most, barH, sand);
            if (bad) pen.frame(x0, yy, bw * f.m2 / most, barH, red, 1.2);
            if (i % every == 0 || bad || &f == big) {
                const double size = std::clamp(barH * 0.8, 6.5, 8.0);
                pen.text(x0 - 5, yy + barH / 2 + size * 0.36, f.label, size, bad ? 600 : 400, bad ? red : ink2, true);
                if (barH >= 8) pen.text(right, yy + barH / 2 + size * 0.36, areaText(f.m2), size, bad ? 600 : 400, bad ? red : ink2, true);
            }
        }
        const double bottom = top + double(n) * (barH + gap) - gap;
        // The floor target as a dashed line across the stack.
        if (lineShown) {
            const double xl = x0 + bw * *fc->bound.hi / most;
            pen.line(xl, top - 4, xl, bottom + 4, ink, 0.9, {3, 2});
            pen.text(xl, bottom + 13, areaText(*fc->bound.hi), 7.5, 500, ink, true);
        }
        y = bottom + (lineShown ? 18 : 8);
        if (fc && !fc->ok) {
            for (const auto& l : wrap(std::string(fc->over > 0 ? w.over : w.under) + " " + areaText(std::abs(fc->over)) + " m²: " + fc->where, 8.5, right - M)) {
                pen.text(M, y + 8, l, 8.5, 600, red);
                y += 12;
            }
        }
        y += 4;
    }

    // ---- every floor's numbers
    if (o.all && !t.floors.empty()) {
        hair();
        header(o.zh ? "每层" : "EVERY FLOOR", o.zh ? "面积 / 净高不足" : "area / low");
        for (auto it = t.floors.rbegin(); it != t.floors.rend(); ++it) {
            const std::string k = "floor:" + it->label;
            wash(k, y - 3, 16);
            pen.text(M, y + 9, it->label, 9, 400, ink);
            if (it->lowM2 > 0) pen.text(right - 60, y + 9, areaText(it->lowM2), 8.5, 400, ink2, true);
            pen.text(right, y + 9, areaText(it->m2), 9.5, 500, ink, true);
            deltaAt(k, right - 110, y + 9, 8);
            y += 16;
        }
        y += 4;
    }
    // ---- batch 53E: the components (columns, beams, railings, curtain walls), as MCP schedule and the CSV give them
    if (t.components) {
        const Table::ComponentsRow& c = *t.components;
        hair();
        header(o.zh ? "构件" : "COMPONENTS", o.zh ? "个数 / 长度、面积" : "count / length, area");
        auto row = [&](const char* en, const char* zh, int count, const std::string& amount, const std::string& key) {
            if (count <= 0) return;
            wash(key, y - 3, 16);
            pen.text(M, y + 9, std::string(o.zh ? zh : en) + "  " + std::to_string(count), 9, 400, ink);
            if (!amount.empty()) pen.text(right, y + 9, amount, 9.5, 500, ink, true);
            deltaAt(key, right - 110, y + 9, 8);
            y += 16;
        };
        auto metres = [](double v) {
            char b[32];
            std::snprintf(b, sizeof b, "%.0f m", v);
            return std::string(b);
        };
        row("Columns", "柱", c.columns, {}, "components:columns");
        row("Beams", "梁", c.beams, metres(c.beamM), "components:beams");
        row("Railings", "栏杆", c.railings, metres(c.railingM), "components:railings");
        row("Curtain walls", "幕墙", c.curtainWalls, areaText(c.curtainM2) + " m2", "components:curtain");
        row("Stairs", "楼梯", c.stairs, {}, "components:stairs");
        y += 4;
    }
    for (const auto& n : t.notes) {
        for (const auto& l : wrap(n, 8.5, right - M)) {
            pen.text(M, y + 8, l, 8.5, 400, ink2);
            y += 12;
        }
    }

    // ---- the panel's "more" line, or the card's band
    if (o.panel) {
        y += 2;
        hair();
        const std::string m = o.all ? std::string(w.fewer) + " ▴" : std::string(w.more) + " ▾";
        pen.text(M, y + 6, m, 9, 500, ink2);
        ON_BoundingBox b;
        b.Set(ON_3dPoint(0, y - 6, 0), true);
        b.Set(ON_3dPoint(W, y + 14, 0), true);
        out.hot.push_back({"more", b});
        y += 18;
    } else {
        y += 6;
        pen.line(M, y, right, y, ink, 1);
        y += 18;
        std::string cap = "GFA " + areaText(t.gfa) + " m²";
        if (t.far) cap += " · FAR " + farText(*t.far);
        if (t.coverage) cap += " · " + percentText(*t.coverage) + " %";
        pen.text(M, y, cap, 9, 400, ink2);
        if (t.failing > 0) {
            char buf[64];
            std::snprintf(buf, sizeof buf, t.failing == 1 ? w.missed1 : w.missedN, t.failing);
            pen.text(right, y, buf, 9, 600, red, true);
        }
        y += 14;
    }
    out.height = y;
    tile.h = y;
    tile.drawingBottom = y;
    return out;
}

DiagramSheet cardSheet(const Table& t, const DiagramStyle& style, const CardOptions& o)
{
    DiagramSheet s;
    CardLayout c = card(t, style, o);
    s.width = o.width;
    s.height = std::ceil(c.height);
    s.style = &style;
    s.kind = DiagramKind::Steps;
    s.tiles.push_back(std::move(c.tile));
    return s;
}

}  // namespace dn::arch::schedule
