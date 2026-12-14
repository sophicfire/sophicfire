// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51D: live diagram views (core/DiagramViews.h).
#include "core/DiagramViews.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#include "core/DesignOptions.h"
#include "core/DiagramStoryboard.h"
#include "core/Document.h"
#include "core/LayerNames.h"
#include "core/NamedItems.h"
#include "core/Storyboard.h"
#include "core/StructureLayoutDoc.h"
#include "core/StructureQuick.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"
#include "core/arch/Schedule.h"

namespace dn::dviews {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

std::string fmt(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

double metersPerUnit(const Document& doc) { return ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters); }
double unitsPerMetre(const Document& doc)
{
    const double m = metersPerUnit(doc);
    return m > 0 ? 1 / m : 1;
}

const std::vector<std::pair<Kind, std::array<const char*, 3>>>& kinds()
{
    // name, English title, Chinese title
    static const std::vector<std::pair<Kind, std::array<const char*, 3>>> k{
        {Kind::Plan, {"plan", "PLAN", "平面"}},
        {Kind::Section, {"section", "SECTION", "剖面"}},
        {Kind::Axon, {"axon", "AXON", "轴测"}},
        {Kind::Elevation, {"elevation", "ELEVATION", "立面"}},
        {Kind::Steps, {"steps", "STEPS", "分步体量"}},
        {Kind::Analysis, {"analysis", "ANALYSIS", "分析"}},
        {Kind::Schedule, {"schedule", "SCHEDULE", "明细表"}},
        {Kind::Structure, {"structure", "STRUCTURE", "结构"}},
        {Kind::Options, {"options", "OPTIONS", "方案比较"}},
    };
    return k;
}

json::Value point(const ON_3dPoint& p)
{
    return json::Value::array({json::Value::number(p.x), json::Value::number(p.y), json::Value::number(p.z)});
}
bool readPoint(const json::Value& v, ON_3dPoint& p)
{
    if (!v.isArray() || v.items.size() < 2 || v.items.size() > 3) return false;
    for (const auto& n : v.items)
        if (!n.isNumber()) return false;
    p = ON_3dPoint(v.items[0].n, v.items[1].n, v.items.size() > 2 ? v.items[2].n : 0);
    return true;
}

bool facingOk(const std::string& f)
{
    const std::string l = lower(f);
    if (l == "south" || l == "north" || l == "east" || l == "west") return true;
    char* end = nullptr;
    std::strtod(l.c_str(), &end);
    return !l.empty() && end && *end == 0;
}

// The side looked at as the direction the eye is in (0 degrees: south, anticlockwise).
ON_3dVector facingFrom(const std::string& f)
{
    const std::string l = lower(f);
    double a = 0;
    if (l == "north") a = 180;
    else if (l == "east") a = 90;
    else if (l == "west") a = 270;
    else if (l != "south") a = std::strtod(l.c_str(), nullptr);
    a *= ON_PI / 180;
    return ON_3dVector(std::sin(a), -std::cos(a), 0);
}

std::string compass(ON_3dVector d)
{
    d.z = 0;
    if (!d.Unitize()) return "down";
    const char* names[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    double a = std::atan2(d.x, d.y) * 180 / ON_PI;  // from north, clockwise
    if (a < 0) a += 360;
    return names[int(std::lround(a / 45)) % 8];
}

// ---- what is drawn

struct Picked {
    std::vector<ObjectId> ids;
    std::function<bool(const Object&)> counts;  // the scheme drawn (null: the model as it is)
    std::string optionText;                     // "option B" when one is asked for
};

// A floor 51A cut from a mass (its slab, its low-headroom part): drawn in plans; left out of sections, axons and
// elevations, where each slab's edges would stripe the mass's faces.
bool floorPiece(const Object& o)
{
    if (!o.geometry) return false;
    if (ON_wString v; o.geometry->GetUserString(L"sophicfire.low_headroom_of", v)) return true;
    const auto d = arch::dataOf(o);
    return d && arch::floors::isMassSlab(*d);
}

Picked pick(const Document& doc, const View& v, std::vector<std::string>& notes, bool rooms, bool floors = true)
{
    Picked out;
    std::set<int> only;
    for (const std::string& name : v.layers) {
        const int idx = findLayer(doc, name);
        if (idx < 0) {
            notes.push_back("no layer " + name + ": left out of the view");
            continue;
        }
        for (int i = 0; i < int(doc.layers().size()); ++i)
            for (int p = i; p >= 0; p = doc.layers()[size_t(p)].parent)
                if (p == idx) {
                    only.insert(i);
                    break;
                }
    }
    const bool layerFilter = !v.layers.empty() && !only.empty();
    std::set<int> optionLayers;
    if (!v.group.empty()) {
        const options::Set s = options::read(doc);
        const int g = s.find(v.group);
        if (g < 0) {
            notes.push_back("no design option group " + v.group + ": the model is drawn as it is");
        } else {
            const options::Group& G = s.groups[size_t(g)];
            const int oi = v.option.empty() ? G.primaryIndex() : G.find(v.option);
            if (oi < 0) {
                notes.push_back("no option " + v.option + " in " + G.name + ": the primary option is drawn");
            } else {
                const std::string opt = G.options[size_t(oi)].name;
                out.counts = options::optionFilter(doc, G.name, opt);
                optionLayers = options::optionLayers(doc, G.name, opt);
                out.optionText = G.name + " " + opt;
            }
        }
    }
    for (const Object& o : doc.objects()) {
        if (!o.geometry || o.hidden || o.space != ON_nil_uuid || o.reference) continue;
        const arch::Kind ak = arch::kindOf(o);
        if (ak == arch::Kind::Level || ak == arch::Kind::Grid) continue;  // drawing aids, not the building
        if (ak != arch::Kind::None && ON_Point::Cast(o.geometry.get())) continue;  // not made yet
        if (!rooms && ak == arch::Kind::Room) continue;
        if (!floors && floorPiece(o)) continue;
        if (!(doc.layerShown(o.layer) || optionLayers.count(o.layer))) continue;
        if (out.counts && !out.counts(o)) continue;
        if (layerFilter && !only.count(o.layer)) continue;
        out.ids.push_back(o.id);
    }
    return out;
}

ON_BoundingBox boxOf(const DiagramStep& st)
{
    ON_BoundingBox box;
    for (const auto& o : st.objects)
        if (o.geometry && o.role != "context" && o.role != "previous" && o.role != "removed") o.geometry->GetBoundingBox(box, true);
    return box;
}

// The up-facing flat faces of a shape as polygons (outer first, then holes), a closed curve's inside.
std::vector<std::vector<std::vector<ON_2dPoint>>> planRegions(const ON_Geometry& g, double tol)
{
    std::vector<std::vector<std::vector<ON_2dPoint>>> out;
    auto ringOf = [&](const ON_Curve& c) {
        std::vector<ON_2dPoint> r;
        ON_Polyline pl;
        if (c.IsPolyline(&pl) && pl.Count() >= 4) {
            for (int i = 0; i + 1 < pl.Count(); ++i) r.push_back(ON_2dPoint(pl[i].x, pl[i].y));
            return r;
        }
        const ON_Interval d = c.Domain();
        const int n = 64;
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint p = c.PointAt(d.ParameterAt(double(i) / n));
            r.push_back(ON_2dPoint(p.x, p.y));
        }
        return r;
    };
    if (const auto* c = ON_Curve::Cast(&g)) {
        if (c->IsClosed()) out.push_back({ringOf(*c)});
        return out;
    }
    std::unique_ptr<ON_Brep> owned;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const auto* e = ON_Extrusion::Cast(&g)) owned.reset(e->BrepForm()), b = owned.get();
    if (!b) return out;
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        const ON_BrepFace& f = b->m_F[fi];
        ON_Plane pl;
        if (!f.IsPlanar(&pl, tol)) continue;
        ON_3dVector n = pl.zaxis;
        if (f.m_bRev) n = -n;
        if (n.z < 0.99) continue;
        std::vector<std::vector<ON_2dPoint>> region;
        for (int k = 0; k < f.m_li.Count(); ++k) {
            const ON_BrepLoop* L = b->Loop(f.m_li[k]);
            if (!L) continue;
            std::vector<ON_2dPoint> r;
            for (int t = 0; t < L->m_ti.Count(); ++t) {
                const ON_BrepTrim* tr = b->Trim(L->m_ti[t]);
                if (!tr) continue;
                const ON_Interval d = tr->Domain();
                const int steps = tr->IsLinear() ? 1 : 24;
                for (int i = 0; i < steps; ++i) {
                    const ON_2dPoint uv = ON_2dPoint(tr->PointAt(d.ParameterAt(double(i) / steps)));
                    const ON_3dPoint p = f.PointAt(uv.x, uv.y);
                    const ON_2dPoint q(p.x, p.y);
                    if (r.empty() || r.back().DistanceTo(q) > tol) r.push_back(q);
                }
            }
            if (r.size() >= 3 && r.front().DistanceTo(r.back()) <= tol) r.pop_back();
            if (r.size() < 3) continue;
            if (L->m_type == ON_BrepLoop::outer) region.insert(region.begin(), r);
            else region.push_back(r);
        }
        if (!region.empty()) out.push_back(std::move(region));
    }
    return out;
}

double signedArea(const std::vector<ON_2dPoint>& r)
{
    double a = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const ON_2dPoint& p = r[i];
        const ON_2dPoint& q = r[(i + 1) % r.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
}

// A prism from z0 to z1 over a region (outer ring, then holes), as a closed polysurface.
std::shared_ptr<const ON_Geometry> prism(std::vector<std::vector<ON_2dPoint>> region, double z0, double z1)
{
    if (region.empty() || region[0].size() < 3) return nullptr;
    auto curve = [](std::vector<ON_2dPoint> ring, bool ccw) {
        if ((signedArea(ring) > 0) != ccw) std::reverse(ring.begin(), ring.end());
        ON_Polyline pl;
        for (const auto& p : ring) pl.Append(ON_3dPoint(p.x, p.y, 0));
        pl.Append(pl[0]);
        return new ON_PolylineCurve(pl);
    };
    ON_Extrusion e;
    if (!e.SetPathAndUp(ON_3dPoint(0, 0, z0), ON_3dPoint(0, 0, z1), ON_3dVector::YAxis)) return nullptr;
    if (!e.SetOuterProfile(curve(region[0], true), true)) return nullptr;
    for (size_t h = 1; h < region.size(); ++h)
        if (region[h].size() >= 3) e.AddInnerProfile(curve(region[h], false));
    if (!e.IsValid()) return nullptr;
    std::shared_ptr<ON_Brep> b(e.BrepForm());
    return b;
}

std::string titleFor(const View& v)
{
    if (!v.title.empty()) return v.title;
    for (const auto& [k, t] : kinds())
        if (k == v.kind) return std::string(t[1]) + "  " + (v.name.empty() ? t[2] : v.name);
    return v.name;
}

// A tile saying why there is nothing to draw.
DiagramSheet emptySheet(const DiagramStyle& st, const std::string& title, const std::string& why)
{
    DiagramSheet sh;
    sh.style = &st;
    sh.width = st.tileWidth, sh.height = st.tileHeight;
    DiagramTile t;
    t.w = sh.width, t.h = sh.height, t.drawingBottom = sh.height - st.band;
    t.number = "00", t.title = title, t.caption = why;
    DiagramItem frame;
    frame.kind = DiagramItem::Kind::Polygon;
    frame.layer = "context";
    const double m = st.marginSide;
    frame.rings = {{ON_2dPoint(m, st.marginTop), ON_2dPoint(sh.width - m, st.marginTop), ON_2dPoint(sh.width - m, t.drawingBottom),
                    ON_2dPoint(m, t.drawingBottom)}};
    frame.stroke = true;
    frame.strokeColor = st.color("line");
    frame.width = 0.8;
    frame.dash = {2, 3};
    t.items.push_back(frame);
    auto text = [&](const std::string& s, double y, double size, double weight, const DiagramColor& c) {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Text;
        it.layer = "text";
        it.text = s;
        it.center = ON_2dPoint(m, y);
        it.size = size, it.weight = weight;
        it.fill = true;
        it.fillColor = c;
        t.items.push_back(it);
    };
    text(title, sh.height - st.title.yFromBottom, st.title.size, st.title.weight, st.title.color);
    text(why, sh.height - st.caption.yFromBottom, st.caption.size, st.caption.weight, st.caption.color);
    sh.tiles.push_back(std::move(t));
    return sh;
}

void checkInto(Drawn& d, const DiagramSheet& sh, const DiagramRequest& rq, const std::string& name)
{
    const DiagramCheck c = checkDiagram(sh, &rq);
    for (const auto& p : c.problems) d.problems.push_back((name.empty() ? std::string() : name + ": ") + p);
}

// Plan: the floor's prisms standing through the cut (caps tinted by use), the rest cut as it is.
void planStep(const Document& doc, const View& v, const DiagramStyle& st, const Picked& pk, DiagramRequest& rq, Drawn& d, std::string& caption)
{
    const double M = unitsPerMetre(doc);
    const arch::schedule::Table t = pk.counts ? arch::schedule::compute(doc, pk.counts) : arch::schedule::compute(doc);
    const arch::schedule::FloorRow* row = nullptr;
    if (!v.level.empty()) {
        for (const auto& r : t.floors)
            if (lower(r.label) == lower(v.level)) row = &r;
        if (!row) {
            char* end = nullptr;
            const long n = std::strtol(v.level.c_str(), &end, 10);
            if (end && *end == 0 && n >= 1 && size_t(n) <= t.floors.size()) row = &t.floors[size_t(n - 1)];
        }
        if (!row) {
            std::string all;
            for (const auto& r : t.floors) all += (all.empty() ? "" : ", ") + r.label;
            d.notes.push_back("no floor " + v.level + (all.empty() ? std::string(" (the model has no floors: FloorsFromMass cuts them)") : " (floors: " + all + ")"));
        }
    }
    std::optional<double> z0;
    if (row) z0 = row->z;
    else if (v.z) z0 = *v.z;
    DiagramStep step = diagramStepFromDocument(doc, pk.ids, "", "");
    if (!z0) {
        rq.view.kind = DiagramViewKind::Plan;  // a roof plan: seen from above, nothing cut
        if (v.level.empty()) caption = "seen from above";
        rq.steps.push_back(std::move(step));
        return;
    }
    const double zc = *z0 + v.cut * M;
    rq.view.kind = DiagramViewKind::Section;
    rq.view.section = ON_Plane(ON_3dPoint(0, 0, zc), ON_3dVector::ZAxis);
    if (row) {
        const std::set<ObjectId> mine(row->objects.begin(), row->objects.end());
        std::set<ObjectId> drop;
        std::vector<DiagramObject> add;
        // The floor's one use (when one use covers it), for a slab without rooms.
        std::string slabRole;
        double used = 0;
        for (const auto& u : row->uses) used += u.m2;
        if (row->uses.size() == 1 && st.programs.count(row->uses[0].key) && used > 0.98 * row->m2) slabRole = "program:" + row->uses[0].key;
        bool rooms = false;
        for (ObjectId id : row->objects)
            if (const Object* o = doc.find(id))
                if (arch::kindOf(*o) == arch::Kind::Room) rooms = true;
        for (const DiagramObject& o : step.objects) {
            const Object* obj = doc.find(o.id);
            if (!obj) continue;
            const auto data = arch::dataOf(*obj);
            if (!data) continue;
            const bool massSlab = data->kind == arch::Kind::Slab && arch::floors::isMassSlab(*data);
            if (massSlab || data->kind == arch::Kind::Room) drop.insert(o.id);  // the floor's own are drawn as prisms
            if (!massSlab || !mine.count(o.id)) continue;
            if (const auto* ms = data->params.get("masses"))
                for (const auto& k : ms->items)
                    if (k.isString())
                        if (const Object* m = arch::byKey(doc, k.s)) drop.insert(m->id);
        }
        const double top = zc + std::max(0.3 * M, 0.1 * v.cut * M);
        (void)rooms;
        // Rooms first (each its use's colour), then the slabs (the floor's one use when no room drew); slabs go in front
        // of the list so the rooms' caps are drawn over theirs.
        std::vector<DiagramObject> roomPrisms, slabPrisms;
        for (int pass = 0; pass < 2; ++pass)
            for (ObjectId id : row->objects) {
                const Object* o = doc.find(id);
                if (!o || !o->geometry) continue;
                const auto data = arch::dataOf(*o);
                if (!data) continue;  // a plate with a programme role: cut as it is
                const bool room = data->kind == arch::Kind::Room;
                if (room != (pass == 0)) continue;
                if (!room && !(data->kind == arch::Kind::Slab && arch::floors::isMassSlab(*data))) continue;
                if (!room && std::find(pk.ids.begin(), pk.ids.end(), id) == pk.ids.end()) continue;
                std::string role = diagramRoleOf(o->userStrings);
                if (role.empty() && room) {
                    const std::string key = arch::schedule::useKey(data->params.str("use"));
                    if (st.programs.count(key)) role = "program:" + key;
                }
                if (role.empty() && !room && roomPrisms.empty()) role = slabRole;
                for (auto& region : planRegions(*o->geometry, doc.absoluteTolerance())) {
                    auto g = prism(std::move(region), *z0 + (room ? 0.02 * M : 0), top);
                    if (!g) continue;
                    DiagramObject p;
                    p.geometry = g;
                    p.role = role;
                    p.id = id;
                    p.floor = row->label;
                    (room ? roomPrisms : slabPrisms).push_back(std::move(p));
                }
            }
        add = slabPrisms;
        add.insert(add.end(), roomPrisms.begin(), roomPrisms.end());
        step.objects.erase(std::remove_if(step.objects.begin(), step.objects.end(), [&](const DiagramObject& o) { return drop.count(o.id) > 0; }),
                           step.objects.end());
        step.objects.insert(step.objects.end(), add.begin(), add.end());
        caption = row->label + "  " + fmt("%+.2f m", *z0 / M) + " · " + arch::schedule::areaText(row->m2) + " m2" + " · cut +" + fmt("%.1f m", v.cut);
        d.numbers.push_back(row->label + " " + arch::schedule::areaText(row->m2) + " m2");
    } else {
        caption = fmt("%+.2f m", *z0 / M) + " · cut +" + fmt("%.1f m", v.cut);
    }
    rq.steps.push_back(std::move(step));
}

}  // namespace

// ---------------------------------------------------------------- names

std::string kindName(Kind k)
{
    for (const auto& [kk, t] : kinds())
        if (kk == k) return t[0];
    return "axon";
}

std::optional<Kind> kindFromName(const std::string& name)
{
    const std::string l = lower(name);
    for (const auto& [k, t] : kinds())
        if (l == t[0]) return k;
    if (l == "axonometric") return Kind::Axon;
    if (l == "storyboard" || l == "step") return Kind::Steps;
    if (l == "card" || l == "numbers") return Kind::Schedule;
    if (l == "comparison" || l == "option") return Kind::Options;
    return std::nullopt;
}

const std::vector<std::string>& kindNames()
{
    static const std::vector<std::string> n = [] {
        std::vector<std::string> v;
        for (const auto& [k, t] : kinds()) v.push_back(t[0]);
        return v;
    }();
    return n;
}

std::string kindTitle(Kind k)
{
    for (const auto& [kk, t] : kinds())
        if (kk == k) return std::string(t[1]) + "  " + t[2];
    return {};
}

bool drawsModel(Kind k) { return k == Kind::Plan || k == Kind::Section || k == Kind::Axon || k == Kind::Elevation; }

int Set::findView(const std::string& name) const
{
    for (size_t i = 0; i < views.size(); ++i)
        if (lower(views[i].name) == lower(name)) return int(i);
    return -1;
}

int Set::findSheet(const std::string& name) const
{
    for (size_t i = 0; i < sheets.size(); ++i)
        if (lower(sheets[i].name) == lower(name)) return int(i);
    return -1;
}

// ---------------------------------------------------------------- JSON

json::Value viewJson(const View& v)
{
    json::Value o = json::Value::object();
    o.set("name", json::Value::string(v.name));
    o.set("kind", json::Value::string(kindName(v.kind)));
    if (!v.style.empty()) o.set("style", json::Value::string(v.style));
    if (!v.title.empty()) o.set("title", json::Value::string(v.title));
    if (!v.caption.empty()) o.set("caption", json::Value::string(v.caption));
    if (!v.layers.empty()) {
        json::Value a = json::Value::array();
        for (const auto& l : v.layers) a.push(json::Value::string(l));
        o.set("layers", std::move(a));
    }
    if (!v.group.empty()) o.set("group", json::Value::string(v.group));
    if (!v.option.empty()) o.set("option", json::Value::string(v.option));
    if (!v.level.empty()) o.set("level", json::Value::string(v.level));
    if (v.z) o.set("z", json::Value::number(*v.z));
    if (v.cut != 1.2) o.set("cut", json::Value::number(v.cut));
    if (v.line) o.set("line", json::Value::array({point((*v.line)[0]), point((*v.line)[1])}));
    if (v.from.IsValid()) o.set("from", point(ON_3dPoint(v.from)));
    if (v.facing != "south") o.set("facing", json::Value::string(v.facing));
    if (v.hidden != "none") o.set("hidden", json::Value::string(v.hidden));
    if (!v.look.empty()) o.set("look", json::Value::string(v.look));
    if (!v.frames.empty()) {
        json::Value a = json::Value::array();
        for (int f : v.frames) a.push(json::Value::number(f));
        o.set("frames", std::move(a));
    }
    if (!v.system.empty()) o.set("system", json::Value::string(v.system));
    if (v.all) o.set("all", json::Value::boolean(true));
    if (v.zh) o.set("zh", json::Value::boolean(true));
    if (v.columns > 0) o.set("columns", json::Value::number(v.columns));
    return o;
}

bool parseView(const json::Value& v, View& out, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (!v.isObject()) return fail("a view is an object {name, kind, ...}");
    View r = out;
    for (const auto& [k, x] : v.fields) {
        auto str = [&](std::string& s) {
            if (x.isNull()) return s.clear(), true;
            if (!x.isString()) return false;
            s = x.s;
            return true;
        };
        bool ok = true;
        if (k == "name") ok = x.isString() && !x.s.empty() && (r.name = x.s, true);
        else if (k == "kind") {
            const auto kk = x.isString() ? kindFromName(x.s) : std::nullopt;
            if (!kk) return fail("kind: " + (x.isString() ? x.s : std::string("?")) + " is not one of plan, section, axon, elevation, steps, analysis, schedule, structure, options");
            r.kind = *kk;
        } else if (k == "style") ok = str(r.style);
        else if (k == "title") ok = str(r.title);
        else if (k == "caption") ok = str(r.caption);
        else if (k == "group") ok = str(r.group);
        else if (k == "option") ok = str(r.option);
        else if (k == "level") {
            if (x.isNumber()) r.level = std::to_string(int(x.n));
            else ok = str(r.level);
        } else if (k == "system") ok = str(r.system);
        else if (k == "look") {
            ok = str(r.look);
            if (ok && !r.look.empty() && lower(r.look) != "axon" && lower(r.look) != "plan") return fail("look is axon or plan");
            r.look = lower(r.look);
        } else if (k == "facing") {
            std::string f;
            if (x.isNumber()) f = fmt("%g", x.n);
            else if (!str(f)) return fail("facing is south, north, east, west or degrees");
            if (f.empty()) f = "south";
            if (!facingOk(f)) return fail("facing: " + f + " is not south, north, east, west or degrees (0 = south, anticlockwise)");
            r.facing = lower(f);
        } else if (k == "hidden") {
            std::string h;
            if (x.isBool()) h = x.b ? "style" : "none";
            else if (!str(h)) return fail("hidden is none, light or style");
            h = lower(h.empty() ? "none" : h);
            if (h != "none" && h != "light" && h != "style") return fail("hidden: " + h + " is not none, light or style");
            r.hidden = h;
        } else if (k == "layers") {
            r.layers.clear();
            if (x.isString()) r.layers.push_back(x.s);
            else if (x.isArray()) {
                for (const auto& l : x.items)
                    if (l.isString() && !l.s.empty()) r.layers.push_back(l.s);
                    else return fail("layers: a list of layer names");
            } else if (!x.isNull()) return fail("layers: a list of layer names");
        } else if (k == "z") {
            if (x.isNull()) r.z.reset();
            else if (x.isNumber()) r.z = x.n;
            else ok = false;
        } else if (k == "cut") ok = x.isNumber() && x.n >= 0 && (r.cut = x.n, true);
        else if (k == "line") {
            if (x.isNull()) r.line.reset();
            else {
                ON_3dPoint a, b;
                if (!x.isArray() || x.items.size() != 2 || !readPoint(x.items[0], a) || !readPoint(x.items[1], b) || a.DistanceTo(b) <= 0)
                    return fail("line: two different points [[x, y], [x, y]] (the view looks to the left of the first to the second)");
                r.line = std::array<ON_3dPoint, 2>{a, b};
            }
        } else if (k == "from") {
            ON_3dPoint p;
            if (x.isNull()) r.from = ON_3dVector::UnsetVector;
            else if (readPoint(x, p) && ON_3dVector(p).Length() > 0) r.from = ON_3dVector(p);
            else return fail("from: a direction [x, y, z] towards the eye");
        } else if (k == "frames") {
            r.frames.clear();
            if (x.isArray()) {
                for (const auto& f : x.items)
                    if (f.isNumber() && f.n >= 0) r.frames.push_back(int(f.n));
                    else return fail("frames: storyboard frame indices from 0");
            } else if (!x.isNull()) return fail("frames: storyboard frame indices from 0");
        } else if (k == "all") ok = x.isBool() && (r.all = x.b, true);
        else if (k == "zh") ok = x.isBool() && (r.zh = x.b, true);
        else if (k == "columns") ok = x.isNumber() && x.n >= 0 && x.n <= 12 && (r.columns = int(x.n), true);
        else return fail("view: no field " + k + " (name, kind, style, title, caption, layers, group, option, level, z, cut, line, from, facing, hidden, look, frames, system, all, zh, columns)");
        if (!ok) return fail("view: " + k + " cannot be read");
    }
    out = std::move(r);
    return true;
}

json::Value sheetJson(const Sheet& s)
{
    json::Value o = json::Value::object();
    o.set("name", json::Value::string(s.name));
    if (!s.title.empty()) o.set("title", json::Value::string(s.title));
    if (!s.caption.empty()) o.set("caption", json::Value::string(s.caption));
    json::Value a = json::Value::array();
    for (const auto& v : s.views) a.push(json::Value::string(v));
    o.set("views", std::move(a));
    if (s.columns != 3) o.set("columns", json::Value::number(s.columns));
    return o;
}

bool parseSheet(const json::Value& v, Sheet& out, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (!v.isObject()) return fail("a sheet is an object {name, views, ...}");
    Sheet r = out;
    for (const auto& [k, x] : v.fields) {
        if (k == "name") {
            if (!x.isString() || x.s.empty()) return fail("sheet: name is a text");
            r.name = x.s;
        } else if (k == "title" || k == "caption") {
            if (!x.isString() && !x.isNull()) return fail("sheet: " + k + " is a text");
            (k == "title" ? r.title : r.caption) = x.isString() ? x.s : std::string();
        } else if (k == "views") {
            if (!x.isArray()) return fail("sheet: views is a list of view names");
            r.views.clear();
            for (const auto& n : x.items) {
                if (!n.isString() || n.s.empty()) return fail("sheet: views is a list of view names");
                r.views.push_back(n.s);
            }
        } else if (k == "columns") {
            if (!x.isNumber() || x.n < 1 || x.n > 8) return fail("sheet: columns is 1 to 8");
            r.columns = int(x.n);
        } else {
            return fail("sheet: no field " + k + " (name, title, caption, views, columns)");
        }
    }
    out = std::move(r);
    return true;
}

json::Value setJson(const Set& s)
{
    json::Value o = json::Value::object();
    json::Value vs = json::Value::array(), ss = json::Value::array();
    for (const auto& v : s.views) vs.push(viewJson(v));
    for (const auto& sh : s.sheets) ss.push(sheetJson(sh));
    o.set("views", std::move(vs));
    o.set("sheets", std::move(ss));
    return o;
}

std::optional<Set> parseSet(const json::Value& v, std::string* why)
{
    Set s;
    if (!v.isObject()) {
        if (why) *why = "not an object";
        return std::nullopt;
    }
    if (const auto* vs = v.get("views"))
        for (const auto& x : vs->items) {
            View w;
            if (!parseView(x, w, why)) return std::nullopt;
            if (w.name.empty() || s.findView(w.name) >= 0) continue;
            s.views.push_back(std::move(w));
        }
    if (const auto* ss = v.get("sheets"))
        for (const auto& x : ss->items) {
            Sheet w;
            if (!parseSheet(x, w, why)) return std::nullopt;
            if (w.name.empty() || s.findSheet(w.name) >= 0) continue;
            s.sheets.push_back(std::move(w));
        }
    return s;
}

Set read(const Document& doc)
{
    bool found = false;
    const std::string text = documentTextValue(doc, kKey, &found);
    if (!found || text.empty()) return {};
    const auto v = json::parse(text);
    if (!v) return {};
    auto s = parseSet(*v);
    return s ? *s : Set{};
}

void store(Document& doc, const Set& s, const std::string& step)
{
    const bool empty = s.views.empty() && s.sheets.empty();
    doc.changeDocumentText(kKey, empty ? std::string() : json::write(setJson(s)), step);
}

std::string freeName(const Set& s, const std::string& base)
{
    const std::string b = base.empty() ? "View" : base;
    if (s.findView(b) < 0 && s.findSheet(b) < 0) return b;
    for (int i = 2;; ++i) {
        const std::string n = b + " " + std::to_string(i);
        if (s.findView(n) < 0 && s.findSheet(n) < 0) return n;
    }
}

// ---------------------------------------------------------------- styles

const DiagramStyle& viewStyle(const View& v)
{
    return styleWithHidden(diagramStyle(v.style), v.hidden);
}

const DiagramStyle& styleWithHidden(const DiagramStyle& base, const std::string& hidden)
{
    if (hidden == "style") return base;
    static std::mutex mu;
    static std::map<std::pair<const DiagramStyle*, std::string>, std::unique_ptr<DiagramStyle>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto& slot = cache[{&base, hidden}];
    if (!slot) {
        auto s = std::make_unique<DiagramStyle>(base);
        if (hidden == "light") {
            // Very light grey, thin and solid: not the black dashes of the step before.
            DiagramLine l = s->line("hidden");
            l.color = s->color("line");
            l.width = 0.55;
            l.dash.clear();
            l.opacity = 0.8;
            s->lines["hidden"] = l;
            if (s->hiddenEdges == "none") s->hiddenEdges = "all";
        } else {
            s->hiddenEdges = "none";
            s->ruleHiddenEdges = false;
        }
        slot = std::move(s);
    }
    return *slot;
}

// ---------------------------------------------------------------- drawing

Drawn draw(const Document& doc, const View& v, const Sources& src, int number)
{
    Drawn d;
    const DiagramStyle& st = viewStyle(v);
    if (!v.style.empty() && !findDiagramStyle(v.style)) d.notes.push_back("no style " + v.style + ": drawn in " + st.id);
    const std::string title = titleFor(v);
    DiagramRequest rq;
    rq.style = &st;
    rq.metersPerUnit = metersPerUnit(doc);
    std::string caption;
    if (drawsModel(v.kind)) {
        const Picked pk = pick(doc, v, d.notes, v.kind == Kind::Plan, v.kind == Kind::Plan);
        if (pk.ids.empty()) {
            d.sheet = emptySheet(st, title, "nothing shown to draw");
            d.notes.push_back(v.name + ": nothing shown to draw (layers or option left nothing)");
            return d;
        }
        if (v.kind == Kind::Plan) {
            planStep(doc, v, st, pk, rq, d, caption);
        } else {
            DiagramStep step = diagramStepFromDocument(doc, pk.ids, "", "");
            const ON_BoundingBox box = boxOf(step);
            if (v.kind == Kind::Section) {
                rq.view.kind = DiagramViewKind::Section;
                ON_3dPoint a = box.IsValid() ? box.Center() : ON_3dPoint::Origin, b = a + ON_3dVector::XAxis;
                if (v.line) a = (*v.line)[0], b = (*v.line)[1];
                ON_3dVector dir = b - a;
                dir.z = 0;
                if (!dir.Unitize()) dir = ON_3dVector::XAxis;
                const ON_3dVector n = ON_CrossProduct(dir, ON_3dVector::ZAxis);  // looking to the left of a -> b
                rq.view.section = ON_Plane(ON_3dPoint(a.x, a.y, box.IsValid() ? box.m_min.z : 0), n);
                caption = "looking " + compass(-n);
            } else if (v.kind == Kind::Elevation) {
                rq.view.kind = DiagramViewKind::Axon;
                rq.view.from = facingFrom(v.facing);
                caption = "the " + compass(rq.view.from) + " side";
            } else {
                rq.view.kind = DiagramViewKind::Axon;
                rq.view.from = v.from;
            }
            rq.steps.push_back(std::move(step));
        }
        if (!pk.optionText.empty()) caption += (caption.empty() ? "" : " · ") + std::string("option ") + pk.optionText;
        // Where figures stand: the lowest of what is drawn.
        ON_BoundingBox all;
        for (const auto& o : rq.steps.front().objects)
            if (o.geometry) o.geometry->GetBoundingBox(all, true);
        if (all.IsValid()) rq.ground = std::min(0.0, all.m_min.z);
        DiagramStep& s0 = rq.steps.front();
        s0.title = title;
        s0.caption = v.caption.empty() ? caption : v.caption;
        s0.number = number > 0 ? number : 1;
        d.sheet = buildDiagram(rq);
        if (v.kind == Kind::Plan && rq.view.kind == DiagramViewKind::Section)  // a plan stands on no ground line
            for (auto& t : d.sheet.tiles)
                t.items.erase(std::remove_if(t.items.begin(), t.items.end(), [](const DiagramItem& it) { return it.role == "ground"; }), t.items.end());
        checkInto(d, d.sheet, rq, v.name);
        for (const auto& n : d.sheet.notes) d.notes.push_back(n);
        return d;
    }
    switch (v.kind) {
    case Kind::Steps: {
        bool found = false;
        const std::string text = documentTextValue(doc, board::kStoryboardKey, &found);
        std::optional<board::Board> b;
        if (found && !text.empty())
            if (auto j = json::parse(text)) b = board::readBoard(*j, nullptr);
        if (!b) {
            d.sheet = emptySheet(st, title, "no storyboard yet");
            d.notes.push_back(v.name + ": the model has no storyboard (diagram op=sequence writes one)");
            return d;
        }
        DiagramStoryboardSteps s = diagramStepsFromStoryboard(doc, *b, v.frames, &st);
        d.notes.insert(d.notes.end(), s.notes.begin(), s.notes.end());
        if (s.steps.empty()) {
            d.sheet = emptySheet(st, title, "no built storyboard frame yet");
            return d;
        }
        rq.steps = std::move(s.steps);
        rq.view.kind = v.look == "plan" ? DiagramViewKind::Plan : DiagramViewKind::Axon;
        rq.view.from = v.from;
        rq.columns = v.columns > 0 ? v.columns : int(std::min<size_t>(rq.steps.size(), 4));
        d.sheet = buildDiagram(rq);
        checkInto(d, d.sheet, rq, v.name);
        return d;
    }
    case Kind::Analysis: {
        std::string why;
        if (src.analysis) d.sheet = src.analysis(v, &why);
        if (d.sheet.tiles.empty()) {
            if (why.empty()) why = src.analysis ? "no analysis in the node graph" : "analysis sheets are drawn in the app";
            d.sheet = emptySheet(st, title, why);
            d.notes.push_back(v.name + ": " + why);
        }
        return d;
    }
    case Kind::Schedule: {
        std::vector<std::string> notes;
        const Picked pk = v.group.empty() ? Picked{} : pick(doc, v, notes, true);
        d.notes.insert(d.notes.end(), notes.begin(), notes.end());
        const arch::schedule::Table t = pk.counts ? arch::schedule::compute(doc, pk.counts) : arch::schedule::compute(doc);
        arch::schedule::CardOptions o;
        o.width = st.tileWidth;
        o.all = v.all;
        o.zh = v.zh;
        o.title = v.title.empty() ? (v.name.empty() ? kindTitle(v.kind) : "SCHEDULE  " + v.name) : v.title;
        d.sheet = arch::schedule::cardSheet(t, st, o);
        if (t.gfa > 0) {
            std::string line = "GFA " + arch::schedule::areaText(t.gfa) + " m2";
            if (t.far) line += " · FAR " + arch::schedule::farText(*t.far);
            if (t.failing) line += " · " + std::to_string(t.failing) + " target(s) missed";
            d.numbers.push_back(line);
        }
        return d;
    }
    case Kind::Structure: {
        const auto qs = structure::layoutQuicks(doc, v.system);
        if (qs.empty()) {
            d.sheet = emptySheet(st, title, "no structure laid out yet (StructureLayout)");
            d.notes.push_back(v.name + ": no structure laid out yet" + (v.system.empty() ? std::string() : " for " + v.system));
            return d;
        }
        structure::QuickCardOptions o;
        o.width = st.tileWidth;
        o.zh = v.zh;
        if (!v.title.empty()) o.title = v.title;
        d.sheet = structure::cardSheet(qs, st, o);
        for (const auto& q : qs) d.numbers.push_back(structure::quickLine(q, v.zh));
        return d;
    }
    case Kind::Options: {
        const options::Set s = options::read(doc);
        std::string group = v.group;
        if (group.empty() && !s.groups.empty()) group = s.groups.front().name;
        if (s.find(group) < 0) {
            d.sheet = emptySheet(st, title, "no design option group yet");
            d.notes.push_back(v.name + ": no design option group" + (v.group.empty() ? std::string() : " " + v.group));
            return d;
        }
        options::SheetOptions so;
        so.style = &st;
        so.view.kind = v.look == "plan" ? DiagramViewKind::Plan : DiagramViewKind::Axon;
        so.view.from = v.from;
        so.columns = v.columns;
        DiagramRequest r = options::comparisonRequest(doc, group, so);
        for (auto& step : r.steps)  // the floors' slabs left out, as in an axon
            step.objects.erase(std::remove_if(step.objects.begin(), step.objects.end(),
                                              [&](const DiagramObject& o) {
                                                  const Object* obj = doc.find(o.id);
                                                  return obj && floorPiece(*obj);
                                              }),
                               step.objects.end());
        d.sheet = buildDiagram(r);
        checkInto(d, d.sheet, r, v.name);
        return d;
    }
    default:
        break;
    }
    d.sheet = emptySheet(st, title, "nothing to draw");
    return d;
}

namespace {

void moveItem(DiagramItem& it, double s, double dx, double dy)
{
    for (auto& ring : it.rings)
        for (auto& p : ring) p = ON_2dPoint(p.x * s + dx, p.y * s + dy);
    it.center = ON_2dPoint(it.center.x * s + dx, it.center.y * s + dy);
    it.radius *= s;
    it.width *= s;
    for (double& x : it.dash) x *= s;
    it.size *= s;
    it.letterSpacing *= s;
}

DiagramItem textItem(const std::string& text, double x, double y, double size, double weight, double spacing, const DiagramColor& c)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Text;
    it.layer = "text";
    it.text = text;
    it.center = ON_2dPoint(x, y);
    it.size = size, it.weight = weight, it.letterSpacing = spacing;
    it.fill = true;
    it.fillColor = c;
    return it;
}

}  // namespace

DiagramSheet compose(const std::vector<DiagramSheet>& cells, const std::vector<std::string>& labels, const std::string& title,
                     const std::string& caption, const DiagramStyle& style, int columns)
{
    DiagramSheet out;
    out.style = &style;
    const double U = style.tileWidth;
    const int cols = std::max(1, columns);
    out.width = cols * U;
    const double m = style.marginSide;
    // The band: title, caption, a thin rule.
    DiagramTile band;
    band.number = "sheet";
    band.title = title, band.caption = caption;
    double y = 0;
    if (!title.empty() || !caption.empty()) {
        const DiagramColor ink = style.color("ink"), ink2 = style.color("ink2");
        band.items.push_back(textItem(title, m, 36, 15, 600, 1.2, ink));
        if (!caption.empty()) band.items.push_back(textItem(caption, m, 56, 10, 400, 0, ink2));
        DiagramItem rule;
        rule.kind = DiagramItem::Kind::Polyline;
        rule.layer = "text";
        rule.rings = {{ON_2dPoint(m, 70), ON_2dPoint(out.width - m, 70)}};
        rule.stroke = true;
        rule.strokeColor = ink;
        rule.width = 0.9;
        band.items.push_back(rule);
        y = 80;
    }
    band.w = out.width, band.h = y;
    int col = 0;
    double rowH = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        const DiagramSheet& c = cells[i];
        if (c.width <= 0 || c.height <= 0 || c.tiles.empty()) continue;
        const int span = std::clamp(int(std::lround(c.width / U)), 1, cols);
        const double s = span * U / c.width;
        const bool labelled = c.tiles.size() > 1 && i < labels.size() && !labels[i].empty();
        const double L = labelled ? 22 : 0;
        if (col + span > cols) {
            y += rowH;
            col = 0;
            rowH = 0;
        }
        const double ox = col * U, oy = y + L;
        for (const DiagramTile& t0 : c.tiles) {
            DiagramTile t = t0;
            for (auto& it : t.items) moveItem(it, s, ox, oy);
            t.x = t.x * s + ox, t.y = t.y * s + oy, t.w *= s, t.h *= s;
            t.drawingBottom = t.drawingBottom * s + oy;
            t.viewTo = ON_2dPoint(t.viewTo.x * s + ox, t.viewTo.y * s + oy);
            t.number = std::to_string(i + 1) + "-" + t0.number;
            t.index = int(out.tiles.size());
            out.tiles.push_back(std::move(t));
        }
        if (labelled) {
            DiagramTile lt;
            lt.number = std::to_string(i + 1) + "-label";
            lt.items.push_back(textItem(labels[i], ox + m, y + 15, 9, 500, 0.6, style.color("ink2")));
            out.tiles.push_back(std::move(lt));
        }
        rowH = std::max(rowH, L + c.height * s);
        col += span;
        for (const auto& n : c.notes) out.notes.push_back(n);
        if (i == 0) out.scale = c.scale * s;
    }
    y += rowH;
    out.height = std::max(y + 12, 100.0);
    out.tiles.insert(out.tiles.begin(), std::move(band));
    for (size_t i = 0; i < out.tiles.size(); ++i) out.tiles[i].index = int(i);
    return out;
}

Drawn drawSheet(const Document& doc, const Set& s, const Sheet& sh, const Sources& src)
{
    Drawn d;
    std::vector<DiagramSheet> cells;
    std::vector<std::string> labels;
    const DiagramStyle* style = nullptr;
    int number = 0;
    for (const std::string& name : sh.views) {
        const int vi = s.findView(name);
        if (vi < 0) {
            d.notes.push_back(sh.name + ": no view " + name + " (left out)");
            continue;
        }
        const View& v = s.views[size_t(vi)];
        Drawn one = draw(doc, v, src, drawsModel(v.kind) ? ++number : 0);
        if (!style) style = &viewStyle(v);
        for (auto& n : one.notes) d.notes.push_back(n);
        for (auto& p : one.problems) d.problems.push_back(p);
        for (auto& n : one.numbers) d.numbers.push_back(v.name + ": " + n);
        cells.push_back(std::move(one.sheet));
        labels.push_back(titleFor(v));
    }
    const DiagramStyle& st = style ? *style : diagramStyle();
    d.sheet = compose(cells, labels, sh.title.empty() ? sh.name : sh.title, sh.caption, st, sh.columns);
    return d;
}

// ---------------------------------------------------------------- the rest

unsigned long long signature(const Document& doc)
{
    unsigned long long h = 1469598103934665603ull;
    auto mix = [&h](unsigned long long v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    auto mixs = [&](const std::string& s) {
        for (unsigned char c : s) mix(c);
        mix(0xff);
    };
    for (const Object& o : doc.objects()) {
        mix(o.id);
        mix((unsigned long long)(uintptr_t)o.geometry.get());
        mix((unsigned long long)(o.layer + 1));
        mix(o.hidden ? 1 : 2);
        mixs(o.name);
        for (const auto& [k, v] : o.userStrings) mixs(k), mixs(v);
    }
    for (const Layer& l : doc.layers()) {
        mixs(l.name);
        mix(l.visible ? 3 : 4);
        mix((unsigned long long)(l.parent + 2));
    }
    for (const char* k : {options::kTextKey, arch::schedule::kKey, board::kStoryboardKey, kKey}) mixs(documentTextValue(doc, k));
    mix(doc.frameCheckpoints().size());
    mix((unsigned long long)doc.units());
    return h;
}

std::vector<std::pair<std::string, double>> floors(const Document& doc)
{
    std::vector<std::pair<std::string, double>> out;
    for (const auto& r : arch::schedule::compute(doc).floors) out.emplace_back(r.label, r.z);
    return out;
}

std::string describe(const View& v)
{
    std::string s = v.name + " (" + kindName(v.kind);
    if (v.kind == Kind::Plan) s += v.level.empty() ? (v.z ? fmt(", z %g", *v.z) : std::string(", from above")) : ", " + v.level;
    if (v.kind == Kind::Plan && (!v.level.empty() || v.z)) s += fmt(", cut %.1f m", v.cut);
    if (v.kind == Kind::Elevation) s += ", " + v.facing;
    if (v.kind == Kind::Section && v.line) s += ", cut line";
    if (!v.group.empty()) s += ", option " + v.group + (v.option.empty() ? std::string() : " " + v.option);
    if (!v.layers.empty()) {
        s += ", layers ";
        for (size_t i = 0; i < v.layers.size(); ++i) s += (i ? "/" : "") + v.layers[i];
    }
    if (!v.style.empty()) s += ", style " + v.style;
    return s + ")";
}

std::string describe(const Sheet& s)
{
    std::string out = s.name + " (sheet: ";
    for (size_t i = 0; i < s.views.size(); ++i) out += (i ? ", " : "") + s.views[i];
    return out + ")";
}

}  // namespace dn::dviews
