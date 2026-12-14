// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48B (docs/commands/proportions.md): proportion systems as data, layouts from the model, a building or typed
// numbers, and the search for relations with their errors and a random baseline (Proportion.h). The drawing and the
// generated control lines are in ProportionDraw.cpp and ProportionGenerate.cpp. Our own code.
#include "core/Proportion.h"
#include "SameRandom.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"

namespace dn::proportion {

namespace {

struct SystemText {
    const char* name;
    const char* text;
};
const SystemText kTexts[] = {
#include "core/ProportionSystemsData.inc"
};

std::string lower(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 0x80) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(std::string s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string fmt(double v, int decimals = 4)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}
std::string pct(double rel)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%+.2f%%", rel * 100);
    return buf;
}
std::vector<std::string> strings(const Json* a)
{
    std::vector<std::string> out;
    if (a && a->isArray())
        for (const Json& v : a->items)
            if (v.isString()) out.push_back(v.s);
    return out;
}

System readSystem(const Json& j)
{
    System s;
    s.json = j;
    s.id = j.str("id");
    s.name = j.str("name");
    s.nameZh = j.str("name_zh");
    s.family = j.str("family");
    s.summary = j.str("summary");
    s.summaryZh = j.str("summary_zh");
    s.principle = j.str("principle");
    s.aliases = strings(j.get("aliases"));
    s.sources = strings(j.get("sources"));
    s.notes = strings(j.get("notes"));
    if (const Json* r = j.get("ratios"); r && r->isArray())
        for (const Json& x : r->items) s.ratios.push_back({x.str("name"), x.num("value", 1), x.str("what")});
    if (const Json* se = j.get("series"); se && se->isObject()) {
        s.seriesRed = se->num("red");
        s.seriesBlue = se->num("blue");
        s.seriesFactor = se->num("factor");
        s.seriesFrom = int(se->num("from", -6));
        s.seriesTo = int(se->num("to", 4));
    }
    if (const Json* m = j.get("module"); m && m->isObject()) {
        s.moduleStepM = m->num("step_m");
        s.chiM = m->num("chi_m");
        s.fenPerCai = int(m->num("fen_per_cai", 15));
        if (const Json* g = m->get("grades"); g && g->isArray())
            for (const Json& x : g->items) s.grades.push_back({int(x.num("grade")), x.num("height_cun"), x.num("width_cun"), x.str("use"), x.str("use_zh")});
        if (const Json* r = m->get("rules"); r && r->isArray())
            for (const Json& x : r->items) s.rules.push_back(x.str("what")), s.rulesZh.push_back(x.str("what_zh"));
    }
    if (const Json* g = j.get("generate"); g && g->isObject()) {
        s.generator = g->str("kind");
        s.upto = int(g->num("upto", 0));
        s.levels = int(g->num("levels", 0));
    }
    return s;
}

const std::vector<std::string>& kOrder()
{
    static const std::vector<std::string> o = {"golden", "root2", "root3", "whole", "ad-quadratum", "ad-triangulum", "regulating-lines", "figure-series", "cai-fen", "tatami", "dynamic"};
    return o;
}

}  // namespace

std::vector<std::string> validateSystem(const Json& j)
{
    std::vector<std::string> p;
    if (!j.isObject()) return {"a system is a JSON object"};
    static const std::set<std::string> known = {"id", "name", "name_zh", "aliases", "family", "summary", "summary_zh", "principle",
                                                "ratios", "series", "module", "generate", "sources", "notes",
                                                "dynamic"};  // card 48D
    for (const auto& [k, v] : j.fields)
        if (!k.empty() && k[0] != '_' && !known.count(k)) p.push_back(k + ": no such key");
    for (const char* k : {"id", "name", "name_zh", "family", "summary", "summary_zh"})
        if (j.str(k).empty()) p.push_back(std::string(k) + ": missing");
    const std::string id = j.str("id");
    for (char c : id)
        if (!(std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '-')) {
            p.push_back("id: \"" + id + "\" is not lower case letters, digits and -");
            break;
        }
    static const std::set<std::string> families = {"ratio", "construction", "method", "series", "module", "dynamic"};
    if (!j.str("family").empty() && !families.count(j.str("family")))
        p.push_back("family: \"" + j.str("family") + "\" is not one of ratio, construction, method, series, module, dynamic");
    if (const Json* r = j.get("ratios")) {
        if (!r->isArray()) p.push_back("ratios: not an array");
        else
            for (size_t i = 0; i < r->items.size(); ++i) {
                const Json& x = r->items[i];
                if (x.str("name").empty()) p.push_back("ratios[" + std::to_string(i) + "].name: missing");
                if (!(x.num("value", 0) >= 1)) p.push_back("ratios[" + std::to_string(i) + "].value: a number of 1 or more (long over short)");
            }
    }
    const std::string fam = j.str("family");
    if (fam == "series") {
        const Json* s = j.get("series");
        if (!s || !(s->num("red") > 0) || !(s->num("blue") > 0) || !(s->num("factor") > 1)) p.push_back("series: red, blue (> 0) and factor (> 1) wanted");
    }
    if (fam == "module") {
        const Json* m = j.get("module");
        if (!m || !(m->num("step_m") > 0 || (m->num("chi_m") > 0 && m->get("grades")))) p.push_back("module: step_m, or chi_m and grades, wanted");
    }
    if (fam == "dynamic") {  // card 48D: root rectangles and armatures
        const Json* d = j.get("dynamic");
        if (!d || !d->isObject()) p.push_back("dynamic: roots and armatures wanted");
        else {
            const Json* roots = d->get("roots");
            if (!roots || !roots->isArray() || roots->items.empty()) p.push_back("dynamic.roots: a list wanted");
            else
                for (size_t i = 0; i < roots->items.size(); ++i) {
                    const Json& x = roots->items[i];
                    if (x.str("id").empty()) p.push_back("dynamic.roots[" + std::to_string(i) + "].id: missing");
                    if (!(x.num("value", 0) >= 1)) p.push_back("dynamic.roots[" + std::to_string(i) + "].value: a number of 1 or more (long over short)");
                }
            static const std::set<std::string> params = {"increment", "mad", "n", "eye"};
            const Json* arms = d->get("armatures");
            if (!arms || !arms->isArray() || arms->items.empty()) p.push_back("dynamic.armatures: a list wanted");
            else
                for (size_t i = 0; i < arms->items.size(); ++i) {
                    const Json& x = arms->items[i];
                    if (x.str("id").empty() || x.str("name").empty()) p.push_back("dynamic.armatures[" + std::to_string(i) + "]: id and name wanted");
                    if (const Json* ps = x.get("params"); ps && ps->isArray())
                        for (const Json& q : ps->items)
                            if (!q.isString() || !params.count(q.s)) p.push_back("dynamic.armatures[" + std::to_string(i) + "].params: \"" + q.s + "\" is not increment, mad, n or eye");
                }
        }
    }
    static const std::set<std::string> gens = {"golden", "root", "ratio", "ad_quadratum", "ad_triangulum", "regulating", "series", "module", "dynamic"};
    if (const Json* g = j.get("generate"); g && !gens.count(g->str("kind"))) p.push_back("generate.kind: \"" + g->str("kind") + "\" is not one we draw");
    return p;
}

const std::vector<System>& systems()
{
    static const std::vector<System> all = [] {
        std::vector<System> v;
        for (const SystemText& t : kTexts) {
            if (std::string(t.name) == "schema") continue;
            std::string why;
            auto j = json::parse(t.text, &why);
            if (!j || !validateSystem(*j).empty()) continue;  // the tests say why (test_proportions_48b)
            v.push_back(readSystem(*j));
        }
        std::stable_sort(v.begin(), v.end(), [](const System& a, const System& b) {
            auto rank = [](const std::string& id) {
                const auto& o = kOrder();
                const auto it = std::find(o.begin(), o.end(), id);
                return it == o.end() ? int(o.size()) : int(it - o.begin());
            };
            return rank(a.id) < rank(b.id) || (rank(a.id) == rank(b.id) && a.id < b.id);
        });
        return v;
    }();
    return all;
}

const System* findSystem(const std::string& name)
{
    const std::string n = lower(trim(name));
    if (n.empty()) return nullptr;
    for (const System& s : systems())
        if (lower(s.id) == n || lower(s.name) == n || s.nameZh == name) return &s;
    for (const System& s : systems())
        for (const std::string& a : s.aliases)
            if (lower(a) == n) return &s;
    // a start of an id ("quadr" no; "ad-q" yes) when only one fits
    const System* found = nullptr;
    for (const System& s : systems())
        if (s.id.rfind(n, 0) == 0) {
            if (found) return nullptr;
            found = &s;
        }
    return found;
}

std::optional<SystemRef> resolveSystemName(const std::string& name)
{
    const std::string n = trim(name);
    // a ratio of the whole-number system ("1:2"), before aliases
    if (const System* w = findSystem("whole"))
        for (const Ratio& r : w->ratios)
            if (r.name == n) return SystemRef{w, r.name};
    if (const System* s = findSystem(n)) return SystemRef{s, {}};
    return std::nullopt;
}

std::vector<SystemRef> systemsOfStyle(const Json& style, std::vector<std::string>* unknown)
{
    std::vector<SystemRef> out;
    const Json* p = style.get("proportion");
    if (!p) return out;
    for (const std::string& n : strings(p->get("ratios"))) {
        if (auto r = resolveSystemName(n)) out.push_back(*r);
        else if (unknown) unknown->push_back(n);
    }
    return out;
}

std::vector<SeriesTerm> seriesTerms(const System& s)
{
    std::vector<SeriesTerm> t;
    if (!(s.seriesFactor > 1)) return t;
    for (int k = s.seriesFrom; k <= s.seriesTo; ++k) {
        t.push_back({s.seriesRed * std::pow(s.seriesFactor, k), false, k});
        t.push_back({s.seriesBlue * std::pow(s.seriesFactor, k), true, k});
    }
    std::sort(t.begin(), t.end(), [](const SeriesTerm& a, const SeriesTerm& b) { return a.metres < b.metres; });
    return t;
}

double fenMetres(const System& s, int grade, double chiM)
{
    const double chi = chiM > 0 ? chiM : s.chiM;
    for (const CaiGrade& g : s.grades)
        if (g.grade == grade) return g.heightCun * chi / 10.0 / std::max(1, s.fenPerCai);
    return 0;
}

// ---------------------------------------------------------------- layouts

namespace {

std::string kindOfWords(const std::string& text)
{
    const std::string t = lower(text);
    auto has = [&](const char* w) { return t.find(w) != std::string::npos; };
    if (has("outline") || has("frame") || has("whole") || has("外框") || has("轮廓")) return "outline";
    if (has("window") || has("glass") || has("opening") || has("door") || has("窗") || has("门") || has("洞")) return "opening";
    if (has("bay") || has("开间") || has("间")) return "bay";
    if (has("storey") || has("story") || has("floor") || has("level") || has("层")) return "storey";
    return "part";
}
std::string kindWord(const std::string& w)
{
    const std::string t = lower(w);
    if (t == "outline" || t == "frame" || t == "whole") return "outline";
    if (t == "bay" || t == "bays") return "bay";
    if (t == "storey" || t == "story" || t == "floor" || t == "level") return "storey";
    if (t == "opening" || t == "window" || t == "door") return "opening";
    if (t == "part" || t == "rect" || t == "other") return "part";
    return {};
}
std::vector<double> numbersOf(const std::string& s)
{
    std::vector<double> v;
    std::string cur;
    std::stringstream ss(s);
    for (std::string x; std::getline(ss, x, ',');) {
        x = trim(x);
        if (x.empty()) return {};
        char* end = nullptr;
        const double d = std::strtod(x.c_str(), &end);
        if (end == x.c_str() || *end) return {};
        v.push_back(d);
    }
    return v;
}
void normalise(Rect& r)
{
    if (r.x0 > r.x1) std::swap(r.x0, r.x1);
    if (r.y0 > r.y1) std::swap(r.y0, r.y1);
}

}  // namespace

bool readLayoutText(const std::string& text, Layout& out, std::string& why)
{
    std::string t = text;
    for (char& c : t)
        if (c == '\n') c = ';';
    std::stringstream ss(t);
    int n = 0;
    for (std::string item; std::getline(ss, item, ';');) {
        item = trim(item);
        if (item.empty()) continue;
        std::string name, kind = "part";
        if (const auto eq = item.find('='); eq != std::string::npos) {
            name = trim(item.substr(0, eq));
            item = trim(item.substr(eq + 1));
        }
        if (const auto colon = item.find(':'); colon != std::string::npos) {
            const std::string k = trim(item.substr(0, colon));
            if (lower(k) == "point") {
                const auto v = numbersOf(item.substr(colon + 1));
                if (v.size() != 2) return why = "\"" + item + "\": a point is point:x,y", false;
                out.points.push_back({name.empty() ? "p" + std::to_string(out.points.size() + 1) : name, v[0], v[1]});
                continue;
            }
            kind = kindWord(k);
            if (kind.empty()) return why = "\"" + k + "\" is not a kind (outline, bay, storey, opening, part, point)", false;
            item = item.substr(colon + 1);
        }
        const auto v = numbersOf(item);
        if (v.size() != 4) return why = "\"" + item + "\": a rectangle is x0,y0,x1,y1 (two opposite corners)", false;
        Rect r{name, kind, v[0], v[1], v[2], v[3]};
        normalise(r);
        if (!(r.w() > 0) || !(r.h() > 0)) return why = "\"" + item + "\" has no area", false;
        out.rects.push_back(r);
        ++n;
    }
    if (out.rects.empty()) return why = "no rectangles given", false;
    return true;
}

Json layoutJson(const Layout& l)
{
    Json o = Json::object();
    Json rs = Json::array();
    for (const Rect& r : l.rects) {
        Json x = Json::object();
        x.set("name", Json::string(r.name));
        x.set("kind", Json::string(r.kind));
        x.set("x0", Json::number(r.x0));
        x.set("y0", Json::number(r.y0));
        x.set("x1", Json::number(r.x1));
        x.set("y1", Json::number(r.y1));
        rs.push(x);
    }
    o.set("rects", rs);
    Json ps = Json::array();
    for (const KeyPoint& p : l.points) {
        Json x = Json::object();
        x.set("name", Json::string(p.name));
        x.set("x", Json::number(p.x));
        x.set("y", Json::number(p.y));
        ps.push(x);
    }
    o.set("points", ps);
    o.set("source", Json::string(l.source));
    o.set("meters_per_unit", Json::number(l.metersPerUnit));
    return o;
}

bool readLayoutJson(const Json& j, Layout& out, std::string& why)
{
    if (const Json* rs = j.get("rects"); rs && rs->isArray()) {
        for (const Json& x : rs->items) {
            Rect r;
            if (x.isArray()) {
                if (x.items.size() != 4) return why = "a rectangle as an array is [x0, y0, x1, y1]", false;
                r.x0 = x.items[0].n, r.y0 = x.items[1].n, r.x1 = x.items[2].n, r.y1 = x.items[3].n;
            } else if (x.isObject()) {
                r.name = x.str("name");
                const std::string k = x.str("kind", "part");
                r.kind = kindWord(k);
                if (r.kind.empty()) return why = "kind \"" + k + "\" is not outline, bay, storey, opening or part", false;
                if (x.get("w") || x.get("width")) {
                    r.x0 = x.num("x"), r.y0 = x.num("y");
                    r.x1 = r.x0 + (x.get("w") ? x.num("w") : x.num("width"));
                    r.y1 = r.y0 + (x.get("h") ? x.num("h") : x.num("height"));
                } else {
                    r.x0 = x.num("x0"), r.y0 = x.num("y0"), r.x1 = x.num("x1"), r.y1 = x.num("y1");
                }
            } else {
                return why = "a rectangle is [x0, y0, x1, y1] or {kind, x0, y0, x1, y1}", false;
            }
            normalise(r);
            if (!(r.w() > 0) || !(r.h() > 0)) return why = "a rectangle has no area", false;
            out.rects.push_back(r);
        }
    }
    if (const Json* ps = j.get("points"); ps && ps->isArray())
        for (const Json& x : ps->items) {
            if (x.isArray() && x.items.size() >= 2) out.points.push_back({"p" + std::to_string(out.points.size() + 1), x.items[0].n, x.items[1].n});
            else if (x.isObject()) out.points.push_back({x.str("name", "p" + std::to_string(out.points.size() + 1)), x.num("x"), x.num("y")});
        }
    if (j.get("meters_per_unit")) out.metersPerUnit = j.num("meters_per_unit", out.metersPerUnit);
    if (out.rects.empty()) return why = "no rectangles given", false;
    return true;
}

std::optional<ON_Plane> viewPlane(const std::string& name, const ON_Plane& cplane)
{
    const std::string n = lower(trim(name));
    if (n.empty() || n == "front") return ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
    if (n == "back") return ON_Plane(ON_3dPoint::Origin, -ON_3dVector::XAxis, ON_3dVector::ZAxis);
    if (n == "right") return ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
    if (n == "left") return ON_Plane(ON_3dPoint::Origin, -ON_3dVector::YAxis, ON_3dVector::ZAxis);
    if (n == "top") return ON_xy_plane;
    if (n == "cplane") return cplane;
    return std::nullopt;
}

Layout layoutFromObjects(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& plane)
{
    Layout l;
    l.plane = plane;
    l.metersPerUnit = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
    if (!(l.metersPerUnit > 0)) l.metersPerUnit = 0.001;
    ON_Xform toPlane;
    toPlane.ChangeBasis(ON_Plane::World_xy, plane);
    std::map<std::string, int> counts;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        std::string name = o->name;
        std::string layerName = o->layer >= 0 && o->layer < int(doc.layers().size()) ? doc.layers()[size_t(o->layer)].name : std::string();
        if (const ON_Point* pt = ON_Point::Cast(o->geometry.get())) {
            ON_3dPoint p = pt->point;
            p.Transform(toPlane);
            l.points.push_back({name.empty() ? "p" + std::to_string(l.points.size() + 1) : name, p.x, p.y});
            continue;
        }
        ON_BoundingBox box;
        if (!o->geometry->GetTightBoundingBox(box, false, &toPlane) || !box.IsValid()) continue;
        Rect r;
        r.x0 = box.m_min.x, r.y0 = box.m_min.y, r.x1 = box.m_max.x, r.y1 = box.m_max.y;
        // a flat curve seen edge-on, or a line: no rectangle
        if (!(r.w() > 0) || !(r.h() > 0)) continue;
        if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get()); c && !c->IsClosed()) continue;
        r.kind = kindOfWords(name + " " + layerName);
        if (r.kind == "part" && name.empty()) r.kind = kindOfWords(layerName);
        r.name = name.empty() ? "#" + std::to_string(id) : name;
        l.rects.push_back(r);
        ++counts[r.kind];
    }
    std::string view = "the view plane";
    l.source = "selection, " + std::to_string(l.rects.size()) + " objects seen in " + view;
    return l;
}

Layout layoutFromBuilding(const arch::building::Building& b, int facade, double metersPerUnit)
{
    namespace bld = arch::building;
    Layout l;
    l.metersPerUnit = metersPerUnit;
    if (b.storeys.empty() || b.storeys[0].plan.outer.size() < 3) {
        l.notes.push_back("the building has no storeys");
        return l;
    }
    const bld::Ring& ring = b.storeys[0].plan.outer;
    const size_t n = ring.size();
    auto edgeLen = [&](size_t i) { return (ring[(i + 1) % n] - ring[i]).Length(); };
    if (facade < 0 || facade >= int(n)) {
        // the longest facade; the one looking furthest south among equals
        facade = 0;
        for (size_t i = 0; i < n; ++i) {
            const double li = edgeLen(i), lf = edgeLen(size_t(facade));
            const ON_2dVector d = ring[(i + 1) % n] - ring[i];
            const ON_2dVector df = ring[(size_t(facade) + 1) % n] - ring[size_t(facade)];
            // outward of a counterclockwise ring: the edge turned right
            const double southI = -(-d.x), southF = -(-df.x);  // outward y = -d.x; south-ness = -outward.y
            if (li > lf * 1.001 || (std::fabs(li - lf) <= lf * 0.001 && southI / std::max(li, 1e-12) > southF / std::max(lf, 1e-12))) facade = int(i);
        }
    }
    const ON_2dPoint a = ring[size_t(facade)], bpt = ring[(size_t(facade) + 1) % n];
    ON_2dVector u = bpt - a;
    const double L = u.Length();
    u.Unitize();
    const ON_2dVector out(u.y, -u.x);  // outward (right of a counterclockwise edge)
    const ON_3dPoint origin(a.x, a.y, b.storeys[0].z);
    l.plane = ON_Plane(origin, ON_3dVector(u.x, u.y, 0), ON_3dVector::ZAxis);
    auto uOf = [&](const ON_3dPoint& p) { return (ON_2dPoint(p.x, p.y) - a) * u; };
    auto zOf = [&](const ON_3dPoint& p) { return p.z - origin.z; };
    // the outline: the walls standing on this facade
    double u0 = 0, u1 = L, z0 = 0, z1 = b.height - origin.z;
    bool any = false;
    // openings: glass faces on this facade grouped by storey and bay
    std::map<std::pair<int, int>, ON_BoundingBox> openings;
    for (const bld::Piece& p : b.pieces) {
        if (!p.brep) continue;
        for (int fi = 0; fi < p.brep->m_F.Count() && fi < int(p.faces.size()); ++fi) {
            const bld::FaceInfo& info = p.faces[size_t(fi)];
            if (info.facade != facade) continue;
            const ON_BoundingBox fb = p.brep->m_F[fi].BoundingBox();
            if (!fb.IsValid()) continue;
            // only faces lying on the facade's plane side (not the far side of the building)
            const ON_3dPoint c = fb.Center();
            const double depth = (ON_2dPoint(c.x, c.y) - a) * out;
            if (depth < -3.0 / std::max(metersPerUnit, 1e-9)) continue;
            if (p.part == bld::Part::Wall || p.part == bld::Part::Roof) {
                const double fu0 = uOf(fb.m_min), fu1 = uOf(fb.m_max);
                if (!any) u0 = std::min(fu0, fu1), u1 = std::max(fu0, fu1), z0 = zOf(fb.m_min), z1 = zOf(fb.m_max), any = true;
                else u0 = std::min({u0, fu0, fu1}), u1 = std::max({u1, fu0, fu1}), z0 = std::min(z0, zOf(fb.m_min)), z1 = std::max(z1, zOf(fb.m_max));
            }
            if (p.part == bld::Part::Glass && info.bay >= 0) {
                ON_BoundingBox& ob = openings[{p.storey, info.bay}];
                ob.Union(fb);
            }
        }
    }
    l.rects.push_back({"outline", "outline", std::min(0.0, u0), 0.0, std::max(L, u1), z1});
    // storeys
    for (const bld::Storey& s : b.storeys) {
        Rect r{"storey " + std::to_string(s.index + 1), "storey", 0, s.z - origin.z, L, s.z - origin.z + s.height};
        l.rects.push_back(r);
    }
    // windows, and the bay width they stand at (their centres at the middles of equal bays)
    std::map<int, std::vector<double>> centresByBay;
    for (const auto& [key, ob] : openings) {
        if (!ob.IsValid()) continue;
        const double ou0 = std::min(uOf(ob.m_min), uOf(ob.m_max)), ou1 = std::max(uOf(ob.m_min), uOf(ob.m_max));
        Rect r{"window " + std::to_string(key.first + 1) + "." + std::to_string(key.second + 1), "opening", ou0, zOf(ob.m_min), ou1, zOf(ob.m_max)};
        if (r.w() > 0 && r.h() > 0) l.rects.push_back(r);
        centresByBay[key.second].push_back((ou0 + ou1) / 2);
    }
    // bays: from two windows of different bays, the bay width; else none
    double bayW = 0;
    if (centresByBay.size() >= 2) {
        const auto first = centresByBay.begin(), last = std::prev(centresByBay.end());
        auto mean = [](const std::vector<double>& v) {
            double s = 0;
            for (double x : v) s += x;
            return s / double(v.size());
        };
        bayW = (mean(last->second) - mean(first->second)) / double(last->first - first->first);
    }
    if (bayW > 0) {
        const int nb = std::max(1, int(std::lround(L / bayW)));
        const double w = L / nb;
        for (int j = 0; j < nb; ++j) l.rects.push_back({"bay " + std::to_string(j + 1), "bay", j * w, 0, (j + 1) * w, z1});
    }
    const ON_2dVector look = out;
    const double bear = arch::building::bearing(look);
    l.source = std::string("building facade ") + arch::building::compass(bear) + " (" + fmt(L * metersPerUnit, 2) + " m long)";
    return l;
}

bool styledFacade(const std::string& style, Layout& out, std::string& why, double width, double depth, double height)
{
    namespace st = arch::style;
    namespace bld = arch::building;
    Json s;
    if (!st::resolve(style, s, why)) return false;
    bld::Rules R;
    R.unit = 1;
    st::toRules(s, R, [](const std::string&) { return false; });
    R.detail = "simple";
    bld::Input in;
    in.footprint.outer = {ON_2dPoint(0, 0), ON_2dPoint(width, 0), ON_2dPoint(width, depth), ON_2dPoint(0, depth)};
    in.height = height;
    const bld::Building B = bld::build(in, R, 0.001);
    if (!B.ok) return why = "the building could not be made: " + B.why, false;
    out = layoutFromBuilding(B, -1, 1);
    out.source = "the " + s.str("name", style) + " style's " + fmt(width) + " x " + fmt(depth) + " m slab, " + fmt(height) + " m high: " + out.source;
    return true;
}

// ---------------------------------------------------------------- analysis

namespace {

struct Target {
    std::string name;
    double value = 1;
    std::vector<std::string> systems;
};

// The ratios of the systems tested, merged (√2 of root2 and ad-quadratum is one target).
std::vector<Target> targetsOf(const std::vector<SystemRef>& refs)
{
    std::vector<Target> t;
    for (const SystemRef& r : refs) {
        if (!r.system) continue;
        if (r.system->family == "series" || r.system->family == "module") continue;  // their own tests
        for (const Ratio& q : r.system->ratios) {
            if (!r.ratio.empty() && q.name != r.ratio) continue;
            auto it = std::find_if(t.begin(), t.end(), [&](const Target& x) { return std::fabs(x.value - q.value) < 1e-6; });
            if (it == t.end()) t.push_back({q.name, q.value, {r.system->id}});
            else if (std::find(it->systems.begin(), it->systems.end(), r.system->id) == it->systems.end()) it->systems.push_back(r.system->id);
        }
    }
    return t;
}

std::vector<SystemRef> defaultSystems()
{
    std::vector<SystemRef> v;
    for (const System& s : systems())
        if (s.family == "ratio" || s.family == "construction" || s.family == "method") v.push_back({&s, {}});
    return v;
}

bool usesFamily(const std::vector<SystemRef>& refs, const std::string& id)
{
    return std::any_of(refs.begin(), refs.end(), [&](const SystemRef& r) { return r.system && r.system->id == id; });
}

double relErr(double measured, double wanted) { return wanted != 0 ? measured / wanted - 1 : measured; }
bool within(double measured, double wanted, double tol) { return std::fabs(std::log(std::max(measured, 1e-300) / wanted)) <= tol; }

std::string typeLabel(const PartType& t)
{
    std::string s = t.id;
    if (t.members.size() > 1) s += " (x" + std::to_string(t.members.size()) + ")";
    return s;
}
std::string kindNoun(const std::string& kind)
{
    if (kind == "opening") return "window";
    if (kind == "outline") return "the outline";
    return kind;
}
std::string partName(const PartType& t)
{
    if (t.kind == "outline") return "the outline";
    return kindNoun(t.kind) + " " + typeLabel(t);
}

struct Dim {
    int type = -1;
    char which = 'w';
    double v = 0;
    std::string label;  // "W1 height"
};

}  // namespace

std::vector<Relation> findRelations(const Layout& layoutIn, const Options& opt, std::vector<PartType>* typesOut, int* caiGradeOut)
{
    std::vector<Relation> rel;
    Layout layout = layoutIn;
    for (Rect& r : layout.rects) normalise(r);
    if (layout.rects.empty()) return rel;
    const double tol = std::max(1e-6, opt.tolerance);
    const std::vector<SystemRef> refs = opt.systems.empty() ? defaultSystems() : opt.systems;
    const std::vector<Target> targets = targetsOf(refs);

    // the outline
    int outlineIndex = -1;
    for (size_t i = 0; i < layout.rects.size(); ++i)
        if (layout.rects[i].kind == "outline") {
            outlineIndex = int(i);
            break;
        }
    if (outlineIndex < 0) {
        Rect o{"outline", "outline", layout.rects[0].x0, layout.rects[0].y0, layout.rects[0].x1, layout.rects[0].y1};
        for (const Rect& r : layout.rects) o.x0 = std::min(o.x0, r.x0), o.y0 = std::min(o.y0, r.y0), o.x1 = std::max(o.x1, r.x1), o.y1 = std::max(o.y1, r.y1);
        layout.rects.push_back(o);
        outlineIndex = int(layout.rects.size()) - 1;
    }
    const Rect& outline = layout.rects[size_t(outlineIndex)];
    const double diag = std::hypot(outline.w(), outline.h());

    // part types: the same kind and size
    std::vector<PartType> types;
    std::map<std::string, int> numbering;
    for (size_t i = 0; i < layout.rects.size(); ++i) {
        const Rect& r = layout.rects[i];
        if (r.kind == "outline" && int(i) != outlineIndex) continue;
        bool placed = false;
        for (PartType& t : types)
            if (t.kind == r.kind && r.kind != "outline" && within(r.w(), t.w, tol / 2) && within(r.h(), t.h, tol / 2)) {
                t.members.push_back(int(i));
                placed = true;
                break;
            }
        if (placed) continue;
        PartType t;
        t.kind = r.kind;
        t.w = r.w(), t.h = r.h();
        t.members = {int(i)};
        if (r.kind == "outline") t.id = "outline";
        else {
            const char* prefix = r.kind == "opening" ? "W" : r.kind == "bay" ? "B" : r.kind == "storey" ? "S" : "P";
            t.id = prefix + std::to_string(++numbering[r.kind]);
        }
        types.push_back(t);
    }

    // ---- shapes: each type against the targets
    for (size_t ti = 0; ti < types.size(); ++ti) {
        const PartType& t = types[ti];
        // a bay or storey's shape is mostly the facade's: only when the bays (storeys) are not the outline's full height (width)
        const double lo = std::min(t.w, t.h), hi = std::max(t.w, t.h);
        if (!(lo > 0)) continue;
        const double r = hi / lo;
        for (const Target& g : targets) {
            if (!within(r, g.value, tol)) continue;
            Relation x;
            x.kind = "shape";
            x.parts = {t.id};
            x.target = g.name;
            x.systems = g.systems;
            x.measured = r, x.wanted = g.value, x.error = relErr(r, g.value), x.tolerance = tol;
            const std::string ratioName = t.h >= t.w ? "h/w" : "w/h";
            x.text = (t.kind == "outline" ? std::string("The outline") : "Every " + kindNoun(t.kind) + " " + typeLabel(t)) + " is a " + g.name +
                     (g.value == 1 ? " (square)" : " rectangle") + ": " + ratioName + " " + fmt(r) + " against " + fmt(g.value) + " (" + pct(x.error) + ")";
            const Rect& m = layout.rects[size_t(t.members[0])];
            x.lines.push_back({ON_2dPoint(m.x0, m.y0), ON_2dPoint(m.x1, m.y1)});
            x.label = g.name;
            x.labelAt = ON_2dPoint(m.x1, m.y1);
            x.score = 2.0 * (1 - std::fabs(std::log(r / g.value)) / tol) + (t.kind == "outline" ? 1.5 : 0.5) + std::log2(double(t.members.size()) + 1) * 0.3;
            rel.push_back(x);
        }
    }

    // ---- dimensions
    std::vector<Dim> dims;
    for (size_t ti = 0; ti < types.size(); ++ti) {
        const PartType& t = types[ti];
        const std::string base = t.kind == "outline" ? "outline" : t.id;
        if (t.kind != "storey") dims.push_back({int(ti), 'w', t.w, base + " width"});
        if (t.kind != "bay") dims.push_back({int(ti), 'h', t.h, base + " height"});
    }
    // ---- equal lengths across parts ("window height = bay width")
    for (size_t i = 0; i < dims.size(); ++i)
        for (size_t j = i + 1; j < dims.size(); ++j) {
            const Dim &a = dims[i], &b = dims[j];
            if (a.type == b.type) continue;
            const PartType &ta = types[size_t(a.type)], &tb = types[size_t(b.type)];
            // the same kind's same dimension (two window types of one width) is an alignment: kept, scored lower
            if (!within(a.v, b.v, tol)) continue;
            Relation x;
            x.kind = "equal";
            x.parts = {ta.id, tb.id};
            x.target = "=";
            x.measured = a.v / b.v, x.wanted = 1, x.error = relErr(a.v, b.v), x.tolerance = tol;
            x.text = a.label + " = " + b.label + ": " + fmt(a.v, 3) + " and " + fmt(b.v, 3) + " (" + pct(x.error) + ")";
            const Rect& ra = layout.rects[size_t(ta.members[0])];
            const Rect& rb = layout.rects[size_t(tb.members[0])];
            auto edge = [](const Rect& r, char w) {
                return w == 'w' ? std::make_pair(ON_2dPoint(r.x0, r.y0), ON_2dPoint(r.x1, r.y0)) : std::make_pair(ON_2dPoint(r.x0, r.y0), ON_2dPoint(r.x0, r.y1));
            };
            x.lines = {edge(ra, a.which), edge(rb, b.which)};
            x.label = "=";
            x.labelAt = ON_2dPoint((ra.x0 + ra.x1) / 2, ra.y0);
            const bool sameKind = ta.kind == tb.kind && a.which == b.which;
            x.score = (1 - std::fabs(std::log(a.v / b.v)) / tol) + (sameKind ? 0.2 : 1.2) + (a.which != b.which ? 0.6 : 0);
            rel.push_back(x);
        }
    // ---- cells (a bay by a storey) and windows in their bay and storey
    std::vector<int> bayTypes, storeyTypes, openingTypes;
    for (size_t ti = 0; ti < types.size(); ++ti) {
        if (types[ti].kind == "bay") bayTypes.push_back(int(ti));
        if (types[ti].kind == "storey") storeyTypes.push_back(int(ti));
        if (types[ti].kind == "opening") openingTypes.push_back(int(ti));
    }
    auto ratioRelation = [&](const std::string& what, double a, double b, const std::vector<std::string>& parts, const Rect& drawn, double weight) {
        const double lo = std::min(a, b), hi = std::max(a, b);
        if (!(lo > 0)) return;
        const double r = hi / lo;
        for (const Target& g : targets) {
            if (g.value == 1 || !within(r, g.value, tol)) continue;  // 1 is an equal length (above)
            Relation x;
            x.kind = "ratio";
            x.parts = parts;
            x.target = g.name;
            x.systems = g.systems;
            x.measured = r, x.wanted = g.value, x.error = relErr(r, g.value), x.tolerance = tol;
            x.text = what + " is " + g.name + ": " + fmt(r) + " against " + fmt(g.value) + " (" + pct(x.error) + ")";
            x.lines.push_back({ON_2dPoint(drawn.x0, drawn.y0), ON_2dPoint(drawn.x1, drawn.y1)});
            x.label = g.name;
            x.labelAt = ON_2dPoint(drawn.x1, drawn.y1);
            x.score = (1 - std::fabs(std::log(r / g.value)) / tol) + weight;
            rel.push_back(x);
        }
    };
    for (int bt : bayTypes)
        for (int sti : storeyTypes) {
            const PartType &B = types[size_t(bt)], &S = types[size_t(sti)];
            const Rect& rb = layout.rects[size_t(B.members[0])];
            const Rect& rs = layout.rects[size_t(S.members[0])];
            const Rect cell{"cell", "part", rb.x0, rs.y0, rb.x1, rs.y1};
            ratioRelation("A bay " + B.id + " by storey " + S.id + " (" + fmt(B.w, 3) + " x " + fmt(S.h, 3) + ")", B.w, S.h, {B.id, S.id}, cell, 1.0);
        }
    for (int ot : openingTypes) {
        const PartType& W = types[size_t(ot)];
        const Rect& rw = layout.rects[size_t(W.members[0])];
        const double cx = (rw.x0 + rw.x1) / 2, cy = (rw.y0 + rw.y1) / 2;
        for (int bt : bayTypes)
            for (int m : types[size_t(bt)].members) {
                const Rect& rb = layout.rects[size_t(m)];
                if (cx >= rb.x0 && cx <= rb.x1) {
                    ratioRelation("Bay " + types[size_t(bt)].id + " width over window " + W.id + " width", rb.w(), rw.w(), {types[size_t(bt)].id, W.id},
                                  Rect{"", "", rb.x0, rw.y0, rb.x1, rw.y1}, 0.4);
                    goto bayDone;
                }
            }
    bayDone:
        for (int sti : storeyTypes)
            for (int m : types[size_t(sti)].members) {
                const Rect& rs = layout.rects[size_t(m)];
                if (cy >= rs.y0 && cy <= rs.y1) {
                    ratioRelation("Storey " + types[size_t(sti)].id + " height over window " + W.id + " height", rs.h(), rw.h(), {types[size_t(sti)].id, W.id},
                                  Rect{"", "", rw.x0, rs.y0, rw.x1, rs.y1}, 0.4);
                    goto storeyDone;
                }
            }
    storeyDone:;
    }

    // ---- rows: the bays left to right, the storeys bottom up
    auto row = [&](const std::string& kind, bool horizontal) {
        std::vector<const Rect*> rs;
        for (const Rect& r : layout.rects)
            if (r.kind == kind) rs.push_back(&r);
        if (rs.size() < 2) return;
        std::sort(rs.begin(), rs.end(), [&](const Rect* a, const Rect* b) { return horizontal ? a->x0 < b->x0 : a->y0 < b->y0; });
        std::vector<double> v;
        for (const Rect* r : rs) v.push_back(horizontal ? r->w() : r->h());
        const double mn = *std::min_element(v.begin(), v.end());
        bool allEqual = true;
        for (double x : v) allEqual = allEqual && within(x, mn, tol);
        std::string pattern;
        double worst = 0;
        std::vector<std::string> sys;
        if (allEqual) {
            pattern = "equal";
            for (double x : v) worst = std::max(worst, std::fabs(relErr(x, mn)));
        } else {
            for (double x : v) {
                const double q = x / mn;
                const Target* best = nullptr;
                if (within(q, 1, tol)) {
                    pattern += std::string(pattern.empty() ? "" : " : ") + "1";
                    worst = std::max(worst, std::fabs(relErr(q, 1)));
                    continue;
                }
                for (const Target& g : targets)
                    if (within(q, g.value, tol)) best = &g;
                if (!best) return;  // a row only when every member fits
                pattern += std::string(pattern.empty() ? "" : " : ") + best->name;
                worst = std::max(worst, std::fabs(relErr(q, best->value)));
                for (const std::string& s : best->systems)
                    if (std::find(sys.begin(), sys.end(), s) == sys.end()) sys.push_back(s);
            }
        }
        Relation x;
        x.kind = "row";
        x.parts = {kind + "s"};
        x.target = pattern;
        x.systems = sys;
        x.measured = v.size(), x.wanted = v.size(), x.error = worst, x.tolerance = tol;
        x.text = "The " + std::to_string(v.size()) + " " + kind + "s " + (horizontal ? "left to right" : "bottom up") + " are " +
                 (allEqual ? "equal (" + fmt(mn, 3) + ")" : pattern + " (the smallest " + fmt(mn, 3) + ")") + ", worst " + pct(worst);
        for (const Rect* r : rs)
            if (horizontal) x.marks.push_back(ON_2dPoint(r->x0, outline.y0));
            else x.marks.push_back(ON_2dPoint(outline.x0, r->y0));
        x.label = allEqual ? "=" : pattern;
        x.labelAt = horizontal ? ON_2dPoint(outline.x0, outline.y0) : ON_2dPoint(outline.x0, outline.y1);
        x.score = allEqual ? 0.8 : 2.5 + 0.2 * double(v.size());
        rel.push_back(x);
    };
    row("bay", true);
    row("storey", false);

    // ---- key points on a diagonal (outline, bays, storeys, large parts)
    std::vector<ON_2dPoint> keys;
    std::vector<std::string> keyNames;
    for (size_t i = 0; i < layout.rects.size(); ++i) {
        const Rect& r = layout.rects[i];
        if (int(i) == outlineIndex) continue;
        const ON_2dPoint c[4] = {ON_2dPoint(r.x0, r.y0), ON_2dPoint(r.x1, r.y0), ON_2dPoint(r.x1, r.y1), ON_2dPoint(r.x0, r.y1)};
        for (const ON_2dPoint& p : c) {
            bool dup = false;
            for (const ON_2dPoint& q : keys) dup = dup || q.DistanceTo(p) < 1e-6 * diag;
            if (!dup) keys.push_back(p), keyNames.push_back(r.name);
        }
    }
    for (const KeyPoint& k : layout.points) keys.push_back(ON_2dPoint(k.x, k.y)), keyNames.push_back(k.name);
    // Only rectangles of a reasonable shape (long side at most 3 times the short): in a thin strip (a storey band) every
    // point is near the diagonal anyway. A point counts within tolerance/2 of the rectangle's own diagonal length, so
    // by chance a point anywhere in it is that close about tol * (w/h + h/w) of the time (2-3% at 1%).
    std::vector<int> big;
    for (size_t i = 0; i < layout.rects.size(); ++i) {
        const Rect& r = layout.rects[i];
        const double aspect = std::max(r.w(), r.h()) / std::max(1e-300, std::min(r.w(), r.h()));
        if (aspect > 3.0) continue;
        if (int(i) == outlineIndex || r.kind == "bay" || r.kind == "storey" || r.w() * r.h() >= 0.04 * outline.w() * outline.h()) big.push_back(int(i));
    }
    // the best instance of each type, each way
    std::map<std::pair<std::string, int>, Relation> bestOf;
    std::map<std::pair<std::string, int>, int> instancesWith;
    for (int bi : big) {
        const Rect& r = layout.rects[size_t(bi)];
        const PartType* owner = nullptr;
        for (const PartType& t : types)
            if (std::find(t.members.begin(), t.members.end(), bi) != t.members.end()) owner = &t;
        const std::pair<ON_2dPoint, ON_2dPoint> ds[2] = {{ON_2dPoint(r.x0, r.y0), ON_2dPoint(r.x1, r.y1)}, {ON_2dPoint(r.x1, r.y0), ON_2dPoint(r.x0, r.y1)}};
        for (int d = 0; d < 2; ++d) {
            const ON_2dPoint A = ds[d].first, Bp = ds[d].second;
            ON_2dVector dir = Bp - A;
            const double len = dir.Length();
            if (!(len > 0)) continue;
            dir.Unitize();
            const double maxDist = 0.5 * tol * len;
            std::vector<ON_2dPoint> on;
            double worst = 0;
            for (const ON_2dPoint& p : keys) {
                const ON_2dVector v = p - A;
                const double t = v * dir;
                if (t < 0.03 * len || t > 0.97 * len) continue;
                const double dist = std::fabs(v.x * dir.y - v.y * dir.x);
                if (dist > maxDist) continue;
                on.push_back(p);
                worst = std::max(worst, dist);
            }
            if (on.size() < 2) continue;
            const std::string typeId = owner ? owner->id : r.name;
            ++instancesWith[{typeId, d}];
            auto it = bestOf.find({typeId, d});
            if (it != bestOf.end() && (it->second.points > int(on.size()) || (it->second.points == int(on.size()) && it->second.error <= worst / len))) continue;
            Relation x;
            x.kind = "diagonal";
            const std::string whose = int(bi) == outlineIndex ? "the outline's" : r.name + "'s";
            x.parts = {typeId};
            x.target = "on a line";
            x.systems = {"regulating-lines"};
            x.points = int(on.size());
            x.measured = worst / len, x.wanted = 0, x.error = worst / len, x.tolerance = 0.5 * tol;
            x.text = std::to_string(on.size()) + " key points lie on " + whose + " " + (d == 0 ? "rising" : "falling") + " diagonal, the worst " +
                     fmt(worst / len * 100, 2) + "% of its length off it";
            x.lines.push_back({A, Bp});
            x.marks = on;
            x.label = std::to_string(on.size()) + " pts";
            x.labelAt = Bp;
            const double aspect = std::max(r.w(), r.h()) / std::min(r.w(), r.h());
            const double chance = std::min(1.0, tol * (aspect + 1 / aspect));  // a point in it that close by chance
            x.score = 0.5 + 0.6 * double(on.size()) * (1 - chance * 8) + (int(bi) == outlineIndex ? 1.0 : 0) - worst / std::max(maxDist, 1e-12) * 0.5;
            bestOf[{typeId, d}] = x;
        }
    }
    for (auto& [key, x] : bestOf) {
        const int n = instancesWith[key];
        if (n > 1) x.text += " (the best of " + std::to_string(n) + " " + key.first + " with points on it)";
        rel.push_back(x);
    }

    // ---- parallel and perpendicular diagonals: types of the same shape and different size (regulating lines)
    {
        std::vector<int> cand;
        for (size_t ti = 0; ti < types.size(); ++ti)
            if (types[ti].w > 0 && types[ti].h > 0) cand.push_back(int(ti));
        std::vector<char> used(types.size(), 0);
        for (size_t ai = 0; ai < cand.size(); ++ai) {
            const int a = cand[ai];
            if (used[size_t(a)]) continue;
            const double ra = std::max(types[size_t(a)].w, types[size_t(a)].h) / std::min(types[size_t(a)].w, types[size_t(a)].h);
            if (ra < 1.04) continue;  // squares are all alike
            std::vector<int> cls = {a};
            for (size_t bi = ai + 1; bi < cand.size(); ++bi) {
                const int b = cand[bi];
                if (used[size_t(b)]) continue;
                const PartType &A = types[size_t(a)], &B = types[size_t(b)];
                const double rb = std::max(B.w, B.h) / std::min(B.w, B.h);
                if (!within(ra, rb, tol)) continue;
                if (within(A.w, B.w, tol) && within(A.h, B.h, tol)) continue;  // the same size: a repeat, not a relation
                cls.push_back(b);
            }
            if (cls.size() < 2) continue;
            for (int c : cls) used[size_t(c)] = 1;
            bool rotated = false;
            const bool aPortrait = types[size_t(a)].h > types[size_t(a)].w;
            double worst = 0;
            std::string names;
            Relation x;
            for (int c : cls) {
                const PartType& t = types[size_t(c)];
                rotated = rotated || ((t.h > t.w) != aPortrait);
                worst = std::max(worst, std::fabs(std::log((std::max(t.w, t.h) / std::min(t.w, t.h)) / ra)));
                names += std::string(names.empty() ? "" : ", ") + partName(t);
                x.parts.push_back(t.id);
                const Rect& m = layout.rects[size_t(t.members[0])];
                // the diagonal from the lower left (portrait and landscape alike: parallel when the shapes agree)
                x.lines.push_back({ON_2dPoint(m.x0, m.y0), ON_2dPoint(m.x1, m.y1)});
            }
            // nested: two of them share a corner and their diagonals from it lie on one line
            bool nested = false;
            for (size_t i = 0; i < cls.size() && !nested; ++i)
                for (size_t j = i + 1; j < cls.size() && !nested; ++j)
                    for (int mi : types[size_t(cls[i])].members)
                        for (int mj : types[size_t(cls[j])].members) {
                            const Rect &p = layout.rects[size_t(mi)], &q = layout.rects[size_t(mj)];
                            const double e = 0.5 * tol * diag;
                            if ((std::fabs(p.x0 - q.x0) < e && std::fabs(p.y0 - q.y0) < e) || (std::fabs(p.x1 - q.x1) < e && std::fabs(p.y1 - q.y1) < e) ||
                                (std::fabs(p.x0 - q.x0) < e && std::fabs(p.y1 - q.y1) < e) || (std::fabs(p.x1 - q.x1) < e && std::fabs(p.y0 - q.y0) < e))
                                nested = !rotated;
                        }
            x.kind = rotated ? "perpendicular" : "parallel";
            x.target = rotated ? "⊥ diagonals" : "∥ diagonals";
            x.systems = {"regulating-lines"};
            x.measured = ra, x.wanted = ra, x.error = std::exp(worst) - 1, x.tolerance = tol;
            x.text = names + (rotated ? " are the same shape, some turned: their diagonals cross at right angles" : " are the same shape: their diagonals run parallel") +
                     " (ratio " + fmt(ra) + ", spread " + fmt(x.error * 100, 2) + "%)" + (nested ? "; two share a corner and one diagonal" : "");
            x.label = rotated ? "⊥" : "∥";
            x.labelAt = x.lines.front().second;
            x.score = 1.2 + 0.5 * double(cls.size()) + (nested ? 1.5 : 0) - worst / tol;
            rel.push_back(x);
        }
    }

    // ---- series and modules (only when asked for)
    std::vector<Dim> principal;
    for (const Dim& d : dims) principal.push_back(d);
    const double mpu = layout.metersPerUnit > 0 ? layout.metersPerUnit : 0.001;
    for (const SystemRef& r : refs) {
        if (!r.system) continue;
        const System& s = *r.system;
        if (s.family == "series") {
            const auto terms = seriesTerms(s);
            int fit = 0;
            std::string list;
            double worst = 0;
            Relation x;
            for (const Dim& d : principal) {
                const double m = d.v * mpu;
                const SeriesTerm* best = nullptr;
                for (const SeriesTerm& t : terms)
                    if (!best || std::fabs(std::log(m / t.metres)) < std::fabs(std::log(m / best->metres))) best = &t;
                if (!best || !within(m, best->metres, tol)) continue;
                ++fit;
                worst = std::max(worst, std::fabs(relErr(m, best->metres)));
                list += std::string(list.empty() ? "" : ", ") + d.label + " " + fmt(m, 3) + " m ~ " + (best->blue ? "blue " : "red ") + fmt(best->metres, 3);
            }
            if (fit == 0) continue;
            // chance: the terms' spacing in log, both series
            double gap = 0;
            for (size_t i = 1; i < terms.size(); ++i) gap += std::log(terms[i].metres / terms[i - 1].metres);
            gap /= std::max<size_t>(1, terms.size() - 1);
            const double chance = std::min(1.0, 2 * tol / std::max(gap, 1e-9));
            x.kind = "series";
            x.parts = {"dimensions"};
            x.target = s.id;
            x.systems = {s.id};
            x.measured = fit, x.wanted = double(principal.size()) * chance, x.error = worst, x.tolerance = tol;
            x.points = fit;
            x.text = std::to_string(fit) + " of " + std::to_string(principal.size()) + " dimensions are on the " + s.name + " (chance alone: about " +
                     fmt(double(principal.size()) * chance, 1) + "): " + list;
            x.label = std::to_string(fit) + "/" + std::to_string(principal.size());
            x.labelAt = ON_2dPoint(outline.x1, outline.y0);
            x.score = 0.5 + double(fit) - double(principal.size()) * chance;
            rel.push_back(x);
        }
        if (s.family == "module") {
            std::vector<std::pair<int, double>> steps;  // (grade, step in model units)
            if (!s.grades.empty()) {
                if (opt.grade > 0) steps.push_back({opt.grade, fenMetres(s, opt.grade, opt.chiM) * s.fenPerCai / mpu});
                else
                    for (const CaiGrade& g : s.grades) steps.push_back({g.grade, fenMetres(s, g.grade, opt.chiM) * s.fenPerCai / mpu});
            } else if (s.moduleStepM > 0) {
                steps.push_back({0, s.moduleStepM / mpu});
            }
            int bestFit = -1, bestGrade = 0;
            double bestStep = 0;
            std::string bestList;
            double bestWorst = 0;
            int counted = 0;
            for (const auto& [grade, step] : steps) {
                if (!(step > 0)) continue;
                int fit = 0, n = 0;
                double worst = 0;
                std::string list;
                for (const Dim& d : principal) {
                    const double q = d.v / step;
                    if (q < 0.9) continue;
                    ++n;
                    const double off = std::fabs(q - std::round(q));
                    if (off > opt.moduleTolerance) continue;
                    ++fit;
                    worst = std::max(worst, off);
                    list += std::string(list.empty() ? "" : ", ") + d.label + " " + fmt(std::round(q), 0) + (s.grades.empty() ? " steps" : " cai");
                }
                if (fit > bestFit) bestFit = fit, bestGrade = grade, bestStep = step, bestList = list, bestWorst = worst, counted = n;
            }
            if (bestFit <= 0) continue;
            if (caiGradeOut && !s.grades.empty()) *caiGradeOut = bestGrade;
            const double chance = 2 * opt.moduleTolerance;
            Relation x;
            x.kind = "module";
            x.parts = {"dimensions"};
            x.target = s.id;
            x.systems = {s.id};
            x.measured = bestFit, x.wanted = counted * chance, x.error = bestWorst, x.tolerance = opt.moduleTolerance;
            x.points = bestFit;
            const std::string unitName = s.grades.empty() ? fmt(bestStep * mpu, 3) + " m steps" :
                                                            "cai of grade " + std::to_string(bestGrade) + " (1 cai = 15 fen = " + fmt(bestStep * mpu, 3) + " m)";
            x.text = std::to_string(bestFit) + " of " + std::to_string(counted) + " dimensions are whole " + unitName + " within " +
                     fmt(opt.moduleTolerance * 100, 0) + "% of a step (chance alone: about " + fmt(counted * chance, 1) +
                     (steps.size() > 1 ? ", more with the grade picked to fit" : "") + "): " + bestList;
            x.label = std::to_string(bestFit) + "/" + std::to_string(counted);
            x.labelAt = ON_2dPoint(outline.x1, outline.y0);
            x.score = 0.5 + double(bestFit) - counted * chance * (steps.size() > 1 ? 1.6 : 1.0);
            rel.push_back(x);
            // cai-fen's rule: columns (the ground storey) not taller than the bay is wide
            if (!s.grades.empty() && !bayTypes.empty() && !storeyTypes.empty()) {
                double ground = 0, groundY = 1e300;
                for (const Rect& rr : layout.rects)
                    if (rr.kind == "storey" && rr.y0 < groundY) groundY = rr.y0, ground = rr.h();
                const double bay = types[size_t(bayTypes[0])].w;
                Relation y;
                y.kind = "rule";
                y.parts = {types[size_t(bayTypes[0])].id, "ground storey"};
                y.target = "h <= bay";
                y.systems = {s.id};
                y.measured = ground / bay, y.wanted = 1, y.error = std::max(0.0, ground / bay - 1), y.tolerance = 0;
                const bool ok = ground <= bay * (1 + 1e-9);
                y.text = std::string(ok ? "Kept" : "Broken") + ": the ground storey (" + fmt(ground * mpu, 2) + " m) is " + (ok ? "not taller than" : "taller than") +
                         " the bay is wide (" + fmt(bay * mpu, 2) + " m), as the Yingzao Fashi asks of a tingtang's columns";
                y.score = ok ? 0.6 : 0.3;
                rel.push_back(y);
            }
        }
    }
    std::stable_sort(rel.begin(), rel.end(), [](const Relation& a, const Relation& b) { return a.score > b.score; });
    if (typesOut) *typesOut = types;
    return rel;
}

namespace {

// A random layout of the same parts: the same outline; bays and storeys cut at random; each window type a random size
// near its own, its copies at random places.
Layout randomLayout(const Layout& l, const std::vector<PartType>& types, std::mt19937& rng)
{
    Layout r;
    r.metersPerUnit = l.metersPerUnit;
    Rect outline = l.rects[0];
    bool have = false;
    for (const Rect& x : l.rects)
        if (x.kind == "outline") {
            outline = x;
            have = true;
            break;
        }
    if (!have)
        for (const Rect& x : l.rects) outline.x0 = std::min(outline.x0, x.x0), outline.y0 = std::min(outline.y0, x.y0), outline.x1 = std::max(outline.x1, x.x1), outline.y1 = std::max(outline.y1, x.y1);
    outline.kind = "outline";
    dn::UniformReal U(0, 1);
    // its shape is not given either: the width 0.7 to 1.3 times its own
    outline.x1 = outline.x0 + outline.w() * (0.7 + 0.6 * U(rng));
    r.rects.push_back(outline);
    auto cuts = [&](int n, double a, double b) {
        std::vector<double> c = {a, b};
        for (int i = 1; i < n; ++i) c.push_back(a + (b - a) * U(rng));
        std::sort(c.begin(), c.end());
        return c;
    };
    int bays = 0, storeys = 0;
    for (const Rect& x : l.rects) bays += x.kind == "bay", storeys += x.kind == "storey";
    if (bays > 0) {
        const auto c = cuts(bays, outline.x0, outline.x1);
        for (int i = 0; i < bays; ++i) r.rects.push_back({"bay", "bay", c[size_t(i)], outline.y0, c[size_t(i) + 1], outline.y1});
    }
    if (storeys > 0) {
        const auto c = cuts(storeys, outline.y0, outline.y1);
        for (int i = 0; i < storeys; ++i) r.rects.push_back({"storey", "storey", outline.x0, c[size_t(i)], outline.x1, c[size_t(i) + 1]});
    }
    for (const PartType& t : types) {
        if (t.kind == "outline" || t.kind == "bay" || t.kind == "storey") continue;
        const double w = std::min(outline.w() * 0.95, t.w * (0.5 + U(rng))), h = std::min(outline.h() * 0.95, t.h * (0.5 + U(rng)));
        for (size_t k = 0; k < t.members.size(); ++k) {
            const double x = outline.x0 + (outline.w() - w) * U(rng), y = outline.y0 + (outline.h() - h) * U(rng);
            r.rects.push_back({t.id, t.kind, x, y, x + w, y + h});
        }
    }
    for (size_t k = 0; k < l.points.size(); ++k) r.points.push_back({"p", outline.x0 + outline.w() * U(rng), outline.y0 + outline.h() * U(rng)});
    return r;
}

}  // namespace

Analysis analyze(const Layout& layout, const Options& opt)
{
    Analysis a;
    a.layout = layout;
    a.tolerance = opt.tolerance;
    if (layout.rects.empty()) {
        a.why = "nothing to analyse: no rectangles (select objects, or give rectangles)";
        return a;
    }
    // the outline: the one called so, else the box round them all (kept in the layout, so the types' members and the
    // drawing agree)
    if (std::none_of(a.layout.rects.begin(), a.layout.rects.end(), [](const Rect& r) { return r.kind == "outline"; })) {
        Rect o{"outline", "outline", a.layout.rects[0].x0, a.layout.rects[0].y0, a.layout.rects[0].x1, a.layout.rects[0].y1};
        for (const Rect& r : a.layout.rects) o.x0 = std::min(o.x0, r.x0), o.y0 = std::min(o.y0, r.y0), o.x1 = std::max(o.x1, r.x1), o.y1 = std::max(o.y1, r.y1);
        a.layout.rects.push_back(o);
        a.notes.push_back("No outline was given: the box round all the parts stands for it.");
    }
    for (Rect& r : a.layout.rects) normalise(r);
    a.relations = findRelations(a.layout, opt, &a.types, &a.caiGrade);
    const std::vector<SystemRef> refs = opt.systems.empty() ? defaultSystems() : opt.systems;
    for (const SystemRef& r : refs)
        if (r.system) a.systemsUsed.push_back(r.ratio.empty() ? r.system->id : r.system->id + " " + r.ratio);
    a.ok = true;
    // the baseline
    Baseline& b = a.baseline;
    b.trials = std::max(0, opt.trials);
    if (b.trials > 0) {
        std::mt19937 rng(opt.seed);
        std::vector<int> counts;
        std::map<std::string, double> byKind;
        Options o = opt;
        for (int i = 0; i < b.trials; ++i) {
            const Layout rl = randomLayout(a.layout, a.types, rng);
            const auto rr = findRelations(rl, o);
            counts.push_back(int(rr.size()));
            for (const Relation& x : rr) byKind[x.kind] += 1;
        }
        double sum = 0;
        for (int c : counts) sum += c;
        b.mean = sum / b.trials;
        std::sort(counts.begin(), counts.end());
        b.p90 = counts[size_t(std::min<double>(counts.size() - 1, std::floor(0.9 * double(counts.size()))))];
        for (auto& [k, v] : byKind) b.byKind.push_back({k, v / b.trials});
        const double found = double(a.relations.size());
        b.beyond = found - b.mean;
        if (found <= b.p90)
            b.verdict = "no more than chance: one random layout in ten of the same parts finds as many; do not read these as the design's intent";
        else if (found <= 2 * b.mean + 2)
            b.verdict = "somewhat more than chance: read the best few, not the whole list";
        else
            b.verdict = "well beyond chance: the layout follows rules; the top relations are likely meant";
    }
    // honest notes
    a.notes.push_back("A relation counts only within " + fmt(opt.tolerance * 100, 2) + "% (points: " + fmt(opt.tolerance * 50, 2) +
                      "% of the diagonal's own length, on rectangles at most 3:1). Measured off an image, expect errors of 1-3%: raise Tolerance, and the baseline rises with it.");
    if (std::any_of(a.relations.begin(), a.relations.end(), [](const Relation& r) { return r.kind == "equal"; }))
        a.notes.push_back("Equal lengths between parts of one grid (window widths over all storeys) come from the grid itself, not a proportion system.");
    if (a.caiGrade > 0 && opt.grade == 0) a.notes.push_back("The cai-fen grade was picked to fit best (grade " + std::to_string(a.caiGrade) + "): that alone finds some fits.");
    return a;
}

// ---------------------------------------------------------------- report

std::vector<std::string> reportColumns() { return {"#", "kind", "relation", "measured", "target", "error", "systems"}; }

std::vector<std::vector<std::string>> reportTable(const Analysis& a)
{
    std::vector<std::vector<std::string>> rows;
    int i = 0;
    for (const Relation& r : a.relations) {
        std::string sys;
        for (const std::string& s : r.systems) sys += (sys.empty() ? "" : ", ") + s;
        std::string err;
        if (r.kind == "diagonal") err = fmt(r.error * 100, 2) + "% off";
        else if (r.kind == "series" || r.kind == "module") err = "worst " + fmt(r.error * 100, 1) + "%";
        else if (r.kind == "rule") err = r.error > 0 ? pct(r.error) : "kept";
        else err = pct(r.error);
        std::string measured = r.kind == "diagonal" ? std::to_string(r.points) + " points" : r.kind == "series" || r.kind == "module" ? fmt(r.measured, 0) : fmt(r.measured);
        rows.push_back({std::to_string(++i), r.kind, r.text, measured, r.target, err, sys});
    }
    return rows;
}

std::string reportText(const Analysis& a, bool zh, int maxRows)
{
    if (!a.ok) return a.why;
    std::ostringstream o;
    int counts[5] = {0, 0, 0, 0, 0};
    for (const PartType& t : a.types) {
        if (t.kind == "outline") counts[0]++;
        else if (t.kind == "storey") counts[1]++;
        else if (t.kind == "bay") counts[2]++;
        else if (t.kind == "opening") counts[3]++;
        else counts[4]++;
    }
    const Baseline& b = a.baseline;
    if (zh) {
        o << "比例分析：" << (a.layout.source.empty() ? std::string("这组矩形") : a.layout.source) << "。" << a.types.size() << " 种部件（层 " << counts[1] << "、开间 " << counts[2] << "、窗 " << counts[3] << "、其他 "
          << counts[4] << "），容差 " << fmt(a.tolerance * 100, 2) << "%。\n";
        o << "找到 " << a.relations.size() << " 条关系";
        if (b.trials > 0) o << "；同样部件的随机布置平均也能找到 " << fmt(b.mean, 1) << " 条（九成不超过 " << b.p90 << " 条）";
        o << "。\n";
    } else {
        o << "Proportions of " << (a.layout.source.empty() ? std::string("the layout") : a.layout.source) << ": " << a.types.size() << " part types (storeys " << counts[1] << ", bays " << counts[2] << ", windows " << counts[3]
          << ", other " << counts[4] << "), tolerance " << fmt(a.tolerance * 100, 2) << "%.\n";
        o << "Found " << a.relations.size() << " relations";
        if (b.trials > 0) o << "; random layouts of the same parts find " << fmt(b.mean, 1) << " on average (90% find at most " << b.p90 << "): " << b.verdict;
        o << ".\n";
    }
    int i = 0;
    for (const Relation& r : a.relations) {
        if (++i > maxRows) {
            o << "  ... " << (a.relations.size() - size_t(maxRows)) << " more\n";
            break;
        }
        o << "  " << i << ". [" << r.kind << "] " << r.text << "\n";
    }
    for (const std::string& n : a.notes) o << "  Note: " << n << "\n";
    return o.str();
}

Json analysisJson(const Analysis& a)
{
    Json o = Json::object();
    o.set("ok", Json::boolean(a.ok));
    if (!a.ok) {
        o.set("error", Json::string(a.why));
        return o;
    }
    o.set("source", Json::string(a.layout.source));
    o.set("tolerance", Json::number(a.tolerance));
    Json sys = Json::array();
    for (const std::string& s : a.systemsUsed) sys.push(Json::string(s));
    o.set("systems", sys);
    Json ts = Json::array();
    for (const PartType& t : a.types) {
        Json x = Json::object();
        x.set("id", Json::string(t.id));
        x.set("kind", Json::string(t.kind));
        x.set("w", Json::number(t.w));
        x.set("h", Json::number(t.h));
        x.set("count", Json::number(double(t.members.size())));
        ts.push(x);
    }
    o.set("types", ts);
    Json rs = Json::array();
    for (const Relation& r : a.relations) {
        Json x = Json::object();
        x.set("kind", Json::string(r.kind));
        x.set("text", Json::string(r.text));
        Json ps = Json::array();
        for (const std::string& p : r.parts) ps.push(Json::string(p));
        x.set("parts", ps);
        x.set("target", Json::string(r.target));
        Json ss = Json::array();
        for (const std::string& s : r.systems) ss.push(Json::string(s));
        x.set("systems", ss);
        x.set("measured", Json::number(r.measured));
        x.set("wanted", Json::number(r.wanted));
        x.set("error", Json::number(r.error));
        x.set("tolerance", Json::number(r.tolerance));
        if (r.points) x.set("points", Json::number(r.points));
        x.set("score", Json::number(std::round(r.score * 100) / 100));
        rs.push(x);
    }
    o.set("relations", rs);
    Json b = Json::object();
    b.set("trials", Json::number(a.baseline.trials));
    b.set("found", Json::number(double(a.relations.size())));
    b.set("random_mean", Json::number(std::round(a.baseline.mean * 100) / 100));
    b.set("random_p90", Json::number(a.baseline.p90));
    b.set("beyond_chance", Json::number(std::round(a.baseline.beyond * 100) / 100));
    Json bk = Json::object();
    for (const auto& [k, v] : a.baseline.byKind) bk.set(k, Json::number(std::round(v * 100) / 100));
    b.set("random_by_kind", bk);
    b.set("verdict", Json::string(a.baseline.verdict));
    o.set("baseline", b);
    Json ns = Json::array();
    for (const std::string& n : a.notes) ns.push(Json::string(n));
    o.set("notes", ns);
    if (a.caiGrade) o.set("cai_grade", Json::number(a.caiGrade));
    o.set("layout", layoutJson(a.layout));
    return o;
}

}  // namespace dn::proportion
