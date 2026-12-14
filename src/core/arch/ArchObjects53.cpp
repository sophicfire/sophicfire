// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 53 (docs/commands/batch53_plan.md): the architecture objects of the second step in card 35A's model
// (core/arch/ArchObjects53.h). This file: what every new kind shares, and 53A's columns and beams.
#include "core/arch/ArchObjects53.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Tr.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/ColumnKinds.h"
#include "core/arch/ArchObjects53Impl.h"

namespace dn::arch::detail {

namespace bld = dn::arch::building;

namespace k53 {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string number(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

bool fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
    return false;
}

void Sig::n(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.7g;", std::abs(v) < 1e-9 ? 0.0 : v);
    s += b;
}

std::string nextName(const Document& doc, Kind k, const std::string& prefix)
{
    std::set<std::string> have;
    for (const Object& o : doc.objects())
        if (kindOf(o) == k) have.insert(o.name);
    for (int n = 1;; ++n) {
        const std::string s = prefix + " " + std::to_string(n);
        if (!have.count(s)) return s;
    }
}

Info ref(const Model& m, size_t item)
{
    Info r = Info::mapOf();
    r.set("id", Info::of(double(m.items[item].id)));
    r.set("name", Info::of(label(m, item)));
    return r;
}

Info roomInfo(const Model& m, int item) { return item < 0 ? Info::of("outside") : Info::of(label(m, size_t(item))); }

const LevelR* levelBelow(const Model& m, const std::string& key)
{
    const LevelR* L = levelByKey(m, key);
    if (!L) return nullptr;
    const LevelR* best = nullptr;
    for (const LevelR& o : m.levels)
        if (o.elev < L->elev - m.tol) best = &o;
    return best;
}

std::string levelName(const Model& m, const std::string& key)
{
    const LevelR* L = levelByKey(m, key);
    return L ? L->name : std::string();
}

}  // namespace k53

using namespace k53;

namespace {

// ---------------------------------------------------------------------------------------------------- keys, defaults

const Keys& columnKeys()
{
    static const Keys k{
        {"level", "the level it stands on (name or id)"},
        {"height", "number (a fixed height), or \"storey\": up to the next level (or to_level)"},
        {"height_mode", "\"storey\" or \"fixed\""},
        {"to_level", "the level it reaches (empty: the next one up)"},
        {"base_offset", "number: its foot above its level"},
        {"section", "\"rect\", \"round\" or \"i\" (an I section)"},
        {"width", "number: across (a round column's diameter, an I section's flange)"},
        {"depth", "number: the other way (an I section's depth)"},
        {"rotation", "degrees: its section turned about its axis"},
        {"form", "\"straight\", \"flared\" (a head opening to the slab), \"umbrella\" or \"branching\""},
        {"head", "number: a flared, umbrella or branching head's width (0: by its form)"},
        {"grid_at", "[grid, grid]: it stands where two grid lines cross and follows them"},
        {"material", "\"concrete\", \"steel\" or \"timber\" (a word: its colour and the beams' rule of thumb)"}};
    return k;
}

const Keys& beamKeys()
{
    static const Keys k{
        {"level", "the level whose floor it carries (its top at that level)"},
        {"top_offset", "number: its top above that level"},
        {"section", "\"rect\" or \"i\""},
        {"width", "number"},
        {"depth", "number"},
        {"start_column", "the column its start is joined to (id; empty: a free end)"},
        {"end_column", "the column its end is joined to (id; empty: a free end)"},
        {"material", "\"concrete\", \"steel\" or \"timber\""}};
    return k;
}

}  // namespace

const Keys& keys53(Kind k)
{
    static const Keys none{};
    switch (k) {
    case Kind::Column: return columnKeys();
    case Kind::Beam: return beamKeys();
    default: return keysMore53(k);
    }
    return none;
}

void defaults53(const Document& doc, Kind k, json::Value& p)
{
    auto N = [&](const char* key, double v) { p.set(key, json::Value::number(v)); };
    auto S = [&](const char* key, const char* v) { p.set(key, json::Value::string(v)); };
    switch (k) {
    case Kind::Column:
        S("height_mode", "storey");
        N("height", mm(doc, 3000));
        N("base_offset", 0);
        S("section", "rect");
        N("width", mm(doc, 400));
        N("depth", mm(doc, 400));
        N("rotation", 0);
        S("form", "straight");
        N("head", 0);
        S("material", "concrete");
        break;
    case Kind::Beam:
        N("top_offset", 0);
        S("section", "rect");
        N("width", mm(doc, 300));
        N("depth", mm(doc, 600));
        S("material", "concrete");
        break;
    default: defaultsMore53(doc, k, p); break;
    }
}

namespace {

// A list of references (ids, lasting ids or, for grid lines, names) as lasting ids of objects of kind `want`.
bool refsOf(const Document& doc, const json::Value& v, Kind want, json::Value& out, std::string& why)
{
    out = json::Value::array();
    if (!v.isArray()) {
        why = tr("Give a list.");
        return false;
    }
    for (const auto& r : v.items) {
        std::string k = objectKeyOf(doc, r);
        if (k.empty() && r.isString())
            for (const Object& o : doc.objects())
                if (kindOf(o) == want && lower(o.name) == lower(r.s)) k = key(o.uuid);
        const Object* o = byKey(doc, k);
        if (!o || kindOf(*o) != want) {
            why = tr("There is no %1 %2.", kindName(want), r.isString() ? r.s : number(r.n));
            return false;
        }
        out.push(json::Value::string(k));
    }
    return true;
}

// One reference (an id or lasting id; "" or 0 to let go) as a lasting id of an object of kind `want`.
bool refOf(const Document& doc, const json::Value& v, Kind want, std::string& out, std::string& why)
{
    if ((v.isString() && v.s.empty()) || (v.isNumber() && v.n == 0) || v.isNull()) {
        out.clear();
        return true;
    }
    out = objectKeyOf(doc, v);
    const Object* o = byKey(doc, out);
    if (!o || kindOf(*o) != want) {
        why = tr("%1 is not a %2.", v.isString() ? v.s : number(v.n), kindName(want));
        return false;
    }
    return true;
}

bool sectionOk(Kind k, const std::string& s) { return s == "rect" || s == "i" || (k == Kind::Column && s == "round"); }

// The height given as "storey" or a number (a column).
bool heightOf(const json::Value& h, Data& d, const Document& doc, std::string& why)
{
    if (h.isString()) {
        if (lower(h.s) == "storey") {
            d.params.set("height_mode", json::Value::string("storey"));
            return true;
        }
        char* end = nullptr;
        const double v = std::strtod(h.s.c_str(), &end);
        if (!(end && *end == 0 && v > 0)) {
            why = tr("A column's height is a number or Storey.");
            return false;
        }
        d.params.set("height", json::Value::number(v));
    } else if (h.isNumber() && h.n > 0) {
        d.params.set("height", json::Value::number(h.n));
    } else {
        why = tr("A column's height is a number or Storey.");
        return false;
    }
    d.params.set("height_mode", json::Value::string("fixed"));
    (void)doc;
    return true;
}

}  // namespace

bool prepare53(Document& doc, Kind k, const json::Value& given, Data& d, std::string& name, std::string* why)
{
    std::string w;
    if (k == Kind::Column) {
        if (const json::Value* s = given.get("section"); s && !(s->isString() && sectionOk(k, lower(s->s))))
            return fail(why, tr("A column's section is rect, round or i."));
        d.params.set("section", json::Value::string(lower(str(d, "section", "rect"))));
        if (const json::Value* f = given.get("form")) {
            columns::Kind ck;
            if (!f->isString() || !columns::readKind(f->s, ck) || ck == columns::Kind::Arched)
                return fail(why, tr("A column's form is straight, flared, umbrella or branching."));
            d.params.set("form", json::Value::string(columns::kindName(ck)));
        }
        if (const json::Value* h = given.get("height")) {
            if (!heightOf(*h, d, doc, w)) return fail(why, w);
            if (const json::Value* hm = given.get("height_mode"); hm && hm->isString()) d.params.set("height_mode", *hm);
        }
        std::string gridNames;
        if (const json::Value* g = given.get("grid_at")) {
            json::Value keys;
            if (!refsOf(doc, *g, Kind::Grid, keys, w) || keys.items.size() != 2) return fail(why, w.empty() ? tr("grid_at is two grid lines.") : w);
            d.params.set("grid_at", keys);
            Model m = readModel(doc, false);
            const auto c = gridCross(m, &keys);
            if (!c) return fail(why, tr("Those two grid lines do not cross."));
            const double z = d.pts.empty() ? 0 : d.pts[0].z;
            d.pts = {ON_3dPoint(c->x, c->y, z)};
            for (const auto& x : keys.items)
                if (const Object* o = byKey(doc, x.s)) gridNames += (gridNames.empty() ? "" : "-") + o->name;
        }
        if (d.pts.empty()) return fail(why, tr("A column needs a point (or grid_at: two grid lines)."));
        const std::string L = levelKeyFor(doc, given.get("level"), d.pts[0].z, why);
        if (L.empty() && given.get("level")) return false;
        d.params.set("level", json::Value::string(L));
        if (const json::Value* t = given.get("to_level"); t && t->isString() && !t->s.empty()) {
            Model m = readModel(doc, false);
            resolveLevels(m);
            const LevelR* T = findLevel(m, t->s);
            const LevelR* B = levelByKey(m, L);
            if (!T) return fail(why, tr("There is no level %1 (ArchLevel adds one).", t->s));
            if (B && T->elev <= B->elev) return fail(why, tr("A column's top level must be above its own level."));
            d.params.set("to_level", json::Value::string(T->key));
        }
        if (name.empty() && !gridNames.empty()) {
            // On another storey the same crossing has a column already: its level goes in the name.
            name = "Column " + gridNames;
            bool taken = false;
            for (const Object& o : doc.objects())
                if (kindOf(o) == Kind::Column && o.name == name) taken = true;
            if (taken)
                if (const Object* lv = byKey(doc, L)) name += " " + lv->name;
        }
        if (name.empty()) name = nextName(doc, Kind::Column, "Column");
        return true;
    }
    if (k == Kind::Beam) {
        if (const json::Value* s = given.get("section"); s && !(s->isString() && sectionOk(k, lower(s->s))))
            return fail(why, tr("A beam's section is rect or i."));
        d.params.set("section", json::Value::string(lower(str(d, "section", "rect"))));
        std::string ends[2];
        const char* keysE[2] = {"start_column", "end_column"};
        for (int e = 0; e < 2; ++e)
            if (const json::Value* c = given.get(keysE[e])) {
                if (!refOf(doc, *c, Kind::Column, ends[e], w)) return fail(why, w);
                d.params.set(keysE[e], json::Value::string(ends[e]));
            }
        if (!ends[0].empty() && ends[0] == ends[1]) return fail(why, tr("A beam's two ends are on one column."));
        Model m = readModel(doc, false);
        resolve(m);
        const ColumnR* cols[2] = {nullptr, nullptr};
        for (int e = 0; e < 2; ++e)
            for (const ColumnR& c : m.columns)
                if (!ends[e].empty() && m.items[c.item].key == ends[e]) cols[e] = &c;
        // Its ends: the points given, else its columns' middles.
        if (d.pts.size() < 2) {
            if (!cols[0] || !cols[1]) return fail(why, tr("A beam needs a start and an end (or start_column and end_column)."));
            d.pts = {ON_3dPoint(cols[0]->at.x, cols[0]->at.y, cols[0]->z0), ON_3dPoint(cols[1]->at.x, cols[1]->at.y, cols[1]->z0)};
        }
        for (int e = 0; e < 2; ++e)
            if (cols[e]) d.pts[size_t(e)] = ON_3dPoint(cols[e]->at.x, cols[e]->at.y, d.pts[size_t(e)].z);
        if (ON_2dPoint(d.pts[0].x, d.pts[0].y).DistanceTo(ON_2dPoint(d.pts[1].x, d.pts[1].y)) <= doc.absoluteTolerance())
            return fail(why, tr("The beam has no length."));
        // Its level: given; else the level its columns reach (the floor they carry); else the one at its height.
        std::string L;
        if (given.get("level")) {
            L = levelKeyFor(doc, given.get("level"), d.pts[0].z, why);
            if (L.empty()) return false;
        } else {
            for (const ColumnR* c : cols)
                if (c && L.empty()) {
                    if (!c->top.empty()) L = c->top;
                    else if (const LevelR* up = levelAtHeight(m, c->z1)) L = up->key;
                }
            if (L.empty()) L = levelKeyFor(doc, nullptr, d.pts[0].z, why);
        }
        d.params.set("level", json::Value::string(L));
        if (name.empty()) name = nextName(doc, Kind::Beam, "Beam");
        return true;
    }
    return prepareMore53(doc, k, given, d, name, why);
}

int patch53(Document& doc, Data& d, const std::string& k, const json::Value& v, json::Value& val, std::string& why)
{
    if (d.kind == Kind::Column || d.kind == Kind::Beam) {
        if (k == "section") {
            if (!v.isString() || !sectionOk(d.kind, lower(v.s))) return why = d.kind == Kind::Column ? tr("A column's section is rect, round or i.") : tr("A beam's section is rect or i."), -1;
            val = json::Value::string(lower(v.s));
            return 1;
        }
        if ((k == "width" || k == "depth") && (!v.isNumber() || v.n <= 0)) return why = tr("%1 must be more than 0.", k), -1;
    }
    if (d.kind == Kind::Column) {
        if (k == "form") {
            columns::Kind ck;
            if (!v.isString() || !columns::readKind(v.s, ck) || ck == columns::Kind::Arched)
                return why = tr("A column's form is straight, flared, umbrella or branching."), -1;
            val = json::Value::string(columns::kindName(ck));
            return 1;
        }
        if (k == "height") {
            if (!heightOf(v, d, doc, why)) return -1;
            val = *d.params.get("height");
            return 1;
        }
        if (k == "grid_at") {
            if (v.isArray() && v.items.empty()) return val = json::Value::array(), 1;  // let go of the grid
            if (!refsOf(doc, v, Kind::Grid, val, why) || val.items.size() != 2) return why = why.empty() ? tr("grid_at is two grid lines.") : why, -1;
            return 1;
        }
    }
    if (d.kind == Kind::Beam && (k == "start_column" || k == "end_column")) {
        std::string key;
        if (!refOf(doc, v, Kind::Column, key, why)) return -1;
        val = json::Value::string(key);
        return 1;
    }
    return patchMore53(doc, d, k, v, val, why);
}

// ---------------------------------------------------------------------------------------------------- resolving

void resolveColumns(Model& m)
{
    m.columns.clear();
    for (size_t i = 0; i < m.items.size(); ++i) {
        const Data& d = m.items[i].d;
        if (d.kind != Kind::Column || d.pts.empty()) continue;
        ColumnR c;
        c.item = i;
        c.level = str(d, "level");
        c.at = ON_2dPoint(d.pts[0].x, d.pts[0].y);
        if (const auto g = gridCross(m, d.params.get("grid_at"))) c.at = *g, c.onGrid = true;
        c.z0 = levelElevation(m, c.level, d.pts[0].z) + num(d, "base_offset", 0);
        if (lower(str(d, "height_mode", "storey")) == "storey") {
            const LevelR* top = levelByKey(m, str(d, "to_level"));
            if (!top) top = levelAbove(m, c.level);
            if (top) c.top = top->key, c.z1 = top->elev;
            else if (const LevelR* L = levelByKey(m, c.level)) c.z1 = L->elev + L->storey;
            else c.z1 = c.z0 + num(d, "height", mm(*m.doc, 3000));
        } else {
            c.z1 = c.z0 + num(d, "height", mm(*m.doc, 3000));
        }
        m.columns.push_back(c);
    }
}

void resolveBeams(Model& m)
{
    m.beams.clear();
    for (size_t i = 0; i < m.items.size(); ++i) {
        Data& d = m.items[i].d;
        if (d.kind != Kind::Beam || d.pts.size() < 2) continue;
        BeamR b;
        b.item = i;
        b.level = str(d, "level");
        b.a = ON_2dPoint(d.pts[0].x, d.pts[0].y), b.b = ON_2dPoint(d.pts[1].x, d.pts[1].y);
        b.top = levelElevation(m, b.level, d.pts[0].z) + num(d, "top_offset", 0);
        const char* keysE[2] = {"start_column", "end_column"};
        for (int e = 0; e < 2; ++e) {
            const std::string want = str(d, keysE[e]);
            if (want.empty()) continue;
            int found = -1;
            for (size_t c = 0; c < m.columns.size(); ++c)
                if (m.items[m.columns[c].item].key == want) found = int(c);
            bool& lost = e == 0 ? b.lostA : b.lostB;
            if (found < 0) {
                lost = true;  // its column went: that end stays where it was, let go
                d.params.set(keysE[e], json::Value::string(""));
                continue;
            }
            // Moved on its own (its column not moved with it): it lets go of the column.
            if (m.items[i].before.moved && !m.items[m.columns[size_t(found)].item].before.moved) {
                d.params.set(keysE[e], json::Value::string(""));
                continue;
            }
            (e == 0 ? b.colA : b.colB) = found;
            (e == 0 ? b.a : b.b) = m.columns[size_t(found)].at;
        }
        m.beams.push_back(b);
    }
}

namespace {

ON_2dVector dirOf(double degrees) { return ON_2dVector(std::cos(degrees * ON_PI / 180), std::sin(degrees * ON_PI / 180)); }

// How far a column reaches from its middle along a plan direction u (unit).
double reachAlong(const Model& m, const ColumnR& c, const ON_2dVector& u)
{
    const Data& d = m.items[c.item].d;
    const double w = num(d, "width", mm(*m.doc, 400)), dp = num(d, "depth", mm(*m.doc, 400));
    if (lower(str(d, "section", "rect")) == "round") return w / 2;
    const ON_2dVector cu = dirOf(num(d, "rotation", 0)), cv(-cu.y, cu.x);
    return std::abs(u * cu) * w / 2 + std::abs(u * cv) * dp / 2;
}

const ColumnR* columnOf(const Model& m, size_t item)
{
    for (const ColumnR& c : m.columns)
        if (c.item == item) return &c;
    return nullptr;
}
const BeamR* beamOf(const Model& m, size_t item)
{
    for (const BeamR& b : m.beams)
        if (b.item == item) return &b;
    return nullptr;
}

// The common span over depth of a simply supported beam by material (rules of thumb, not a calculation).
void spanRule(const std::string& material, double& lo, double& hi)
{
    const std::string mt = lower(material);
    if (mt == "steel") lo = 15, hi = 25;
    else if (mt == "timber" || mt == "wood") lo = 12, hi = 20;
    else lo = 10, hi = 20;
}

// An I section in plane `pl` (x across: flange width w, y up: depth h, centred on the plane's origin), pushed along dir.
void addI(ON_Brep& b, const ON_Plane& pl, double w, double h, const ON_3dVector& dir)
{
    const double tf = std::max(0.08 * h, 0.02 * w), tw = std::max(0.05 * h, 0.04 * w);
    using P = ON_2dPoint;
    const double x = w / 2, y = h / 2;
    const std::vector<P> I = {P(-x, -y), P(x, -y), P(x, -y + tf), P(tw / 2, -y + tf), P(tw / 2, y - tf), P(x, y - tf),
                              P(x, y), P(-x, y), P(-x, y - tf), P(-tw / 2, y - tf), P(-tw / 2, -y + tf), P(-x, -y + tf)};
    bld::appendPrism(b, pl, I, {}, dir);
}

std::unique_ptr<ON_Geometry> buildColumn(Model& m, size_t i, std::string& why, json::Value& facts)
{
    const ColumnR* c = columnOf(m, i);
    const Data& d = m.items[i].d;
    if (!c || !(c->z1 - c->z0 > m.tol)) {
        why = "its top is not above its foot";
        return nullptr;
    }
    const double w = std::max(num(d, "width", mm(*m.doc, 400)), m.tol * 10), dp = std::max(num(d, "depth", mm(*m.doc, 400)), m.tol * 10);
    const double h = c->z1 - c->z0;
    const std::string section = lower(str(d, "section", "rect"));
    const ON_2dVector cu = dirOf(num(d, "rotation", 0)), cv(-cu.y, cu.x);
    const ON_3dVector U(cu.x, cu.y, 0), V(cv.x, cv.y, 0), Z = ON_3dVector::ZAxis;
    const ON_3dPoint foot(c->at.x, c->at.y, c->z0);
    auto b = std::make_unique<ON_Brep>();
    columns::Kind form = columns::Kind::Straight;
    columns::readKind(str(d, "form", "straight"), form);
    double area = 0;
    if (form != columns::Kind::Straight) {
        // 74C7's column kinds: the shaft (its section's width as its diameter) and its head.
        columns::Spec s;
        s.kind = form;
        s.shaft = w;
        s.square = section != "round";
        const double head = num(d, "head", 0) > m.tol ? num(d, "head", 0) : (form == columns::Kind::Umbrella ? 6 : form == columns::Kind::Branching ? 5 : 3) * w;
        s.spanU = s.spanV = head;
        s.depth = std::min(0.45 * h, std::max(form == columns::Kind::Flared ? 0.25 * h : 0.35 * h, 2 * w));
        s.plate = std::min(mm(*m.doc, 200), 0.1 * h);
        ON_Brep heads;
        if (!columns::column(s, c->at, c->z0, c->z1, cu, *b, heads, why)) return nullptr;
        b->Append(heads);
        area = s.square ? w * w : ON_PI * w * w / 4;
        facts.set("head", json::Value::number(head));
    } else if (section == "round") {
        ON_Circle circ(ON_Plane(foot, ON_3dVector::ZAxis), w / 2);
        std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(circ, h), true, true));
        if (!cyl) {
            why = "it could not be made";
            return nullptr;
        }
        b = std::move(cyl);
        area = ON_PI * w * w / 4;
    } else if (section == "i") {
        addI(*b, ON_Plane(foot, U, V), w, dp, h * Z);
        const double tf = std::max(0.08 * dp, 0.02 * w), tw = std::max(0.05 * dp, 0.04 * w);
        area = 2 * w * tf + (dp - 2 * tf) * tw;
    } else {
        bld::appendBox(*b, foot - (w / 2) * U - (dp / 2) * V, w * U, dp * V, h * Z);
        area = w * dp;
    }
    if (!b->IsValid()) b->Compact();
    facts.set("height", json::Value::number(h));
    facts.set("base", json::Value::number(c->z0));
    facts.set("top", json::Value::number(c->z1));
    facts.set("section_area", json::Value::number(area));
    facts.set("on_grid", json::Value::boolean(c->onGrid));
    return b;
}

std::unique_ptr<ON_Geometry> buildBeam(Model& m, size_t i, std::string& why, json::Value& facts)
{
    const BeamR* bm = beamOf(m, i);
    const Data& d = m.items[i].d;
    if (!bm) {
        why = "it has no ends";
        return nullptr;
    }
    ON_2dVector u = bm->b - bm->a;
    const double span = u.Length();
    if (!(span > m.tol)) {
        why = "its ends are on one point";
        return nullptr;
    }
    u = u / span;
    const ON_2dVector n(-u.y, u.x);
    // Between its columns' faces (a free end runs to its point).
    const double r0 = bm->colA >= 0 ? reachAlong(m, m.columns[size_t(bm->colA)], u) : 0;
    const double r1 = bm->colB >= 0 ? reachAlong(m, m.columns[size_t(bm->colB)], u) : 0;
    const double clear = span - r0 - r1;
    if (!(clear > m.tol)) {
        why = "its columns touch each other";
        return nullptr;
    }
    const double w = std::max(num(d, "width", mm(*m.doc, 300)), m.tol * 10), dp = std::max(num(d, "depth", mm(*m.doc, 600)), m.tol * 10);
    const ON_2dPoint a = bm->a + r0 * u;
    const ON_3dVector U(u.x, u.y, 0), N(n.x, n.y, 0), Z = ON_3dVector::ZAxis;
    auto b = std::make_unique<ON_Brep>();
    if (lower(str(d, "section", "rect")) == "i") {
        addI(*b, ON_Plane(ON_3dPoint(a.x, a.y, bm->top - dp / 2), N, Z), w, dp, clear * U);
    } else {
        bld::appendBox(*b, ON_3dPoint(a.x, a.y, bm->top - dp) - (w / 2) * N, clear * U, w * N, dp * Z);
    }
    facts.set("span", json::Value::number(span));
    facts.set("clear_span", json::Value::number(clear));
    facts.set("top", json::Value::number(bm->top));
    facts.set("depth", json::Value::number(dp));
    const double sd = span / dp;
    facts.set("span_depth", json::Value::number(std::round(sd * 10) / 10));
    double lo = 0, hi = 0;
    const std::string mat = str(d, "material", "concrete");
    spanRule(mat, lo, hi);
    char note[200] = {};
    if (sd > hi) std::snprintf(note, sizeof note, "span/depth %.1f is past the common %.0f-%.0f for %s: a deeper beam or a column in between (a rule of thumb)", sd, lo, hi, mat.c_str());
    else if (sd < lo * 0.6) std::snprintf(note, sizeof note, "span/depth %.1f: deeper than it needs to be for %s (common %.0f-%.0f, a rule of thumb)", sd, mat.c_str(), lo, hi);
    if (note[0]) facts.set("note", json::Value::string(note));
    return b;
}

}  // namespace

std::string signature53(const Model& m, size_t i)
{
    const Data& d = m.items[i].d;
    Sig s;
    switch (d.kind) {
    case Kind::Column:
        if (const ColumnR* c = columnOf(m, i)) {
            s.p(c->at), s.n(c->z0), s.n(c->z1);
            for (const char* k : {"width", "depth", "rotation", "head"}) s.n(num(d, k, 0));
            s.t(str(d, "section")), s.t(str(d, "form")), s.t(str(d, "material"));
        }
        break;
    case Kind::Beam:
        if (const BeamR* b = beamOf(m, i)) {
            s.p(b->a), s.p(b->b), s.n(b->top);
            for (const char* k : {"width", "depth"}) s.n(num(d, k, 0));
            s.t(str(d, "section")), s.t(str(d, "material"));
            // Where its ends stop: its columns' sizes and turns.
            for (int c : {b->colA, b->colB}) s.n(c >= 0 ? reachAlong(m, m.columns[size_t(c)], ON_2dVector(b->b - b->a) / std::max(1e-12, (b->b - b->a).Length())) : -1);
        }
        break;
    default: return signatureMore53(m, i);
    }
    return s.s;
}

std::unique_ptr<ON_Geometry> build53(Model& m, size_t i, std::string& why, json::Value& facts)
{
    switch (m.items[i].d.kind) {
    case Kind::Column: return buildColumn(m, i, why, facts);
    case Kind::Beam: return buildBeam(m, i, why, facts);
    default: return buildMore53(m, i, why, facts);
    }
}

void details53(const Document& doc, const Model& m, size_t i, Info& r)
{
    const Data& d = m.items[i].d;
    if (d.kind == Kind::Column) {
        const ColumnR* c = columnOf(m, i);
        if (!c) return;
        r.set("foot", Info::of(ON_3dPoint(c->at.x, c->at.y, c->z0)));
        r.set("top", Info::of(c->z1));
        r.set("level", Info::of(levelName(m, c->level)));
        r.set("top_level", c->top.empty() ? Info() : Info::of(levelName(m, c->top)));
        std::vector<Info> beams;
        for (const BeamR& b : m.beams)
            for (int e : {b.colA, b.colB})
                if (e >= 0 && m.columns[size_t(e)].item == i) beams.push_back(ref(m, b.item));
        r.set("beams", Info::listOf(std::move(beams)));
        r.set("room", roomInfo(m, roomAt(m, c->level, c->at)));
        std::vector<Info> grid;
        if (const json::Value* g = d.params.get("grid_at"); g && g->isArray())
            for (const auto& x : g->items)
                if (const Object* o = x.isString() ? byKey(doc, x.s) : nullptr) grid.push_back(Info::of(o->name));
        r.set("grid", Info::listOf(std::move(grid)));
        return;
    }
    if (d.kind == Kind::Beam) {
        const BeamR* b = beamOf(m, i);
        if (!b) return;
        r.set("start", Info::of(ON_3dPoint(b->a.x, b->a.y, b->top)));
        r.set("end", Info::of(ON_3dPoint(b->b.x, b->b.y, b->top)));
        r.set("level", Info::of(levelName(m, b->level)));
        auto end = [&](int c) { return c >= 0 ? ref(m, m.columns[size_t(c)].item) : Info::of("free"); };
        Info ends = Info::mapOf();
        ends.set("start", end(b->colA));
        ends.set("end", end(b->colB));
        r.set("columns", ends);
        const ON_2dPoint mid = 0.5 * (b->a + b->b);
        r.set("room_above", roomInfo(m, roomAt(m, b->level, mid)));
        const LevelR* below = levelBelow(m, b->level);
        r.set("room_below", below ? roomInfo(m, roomAt(m, below->key, mid)) : Info());
        return;
    }
    detailsMore53(doc, m, i, r);
}

void points53(const Model& m, size_t i, Data& nd)
{
    switch (m.items[i].d.kind) {
    case Kind::Column:
        if (const ColumnR* c = columnOf(m, i)) nd.pts = {ON_3dPoint(c->at.x, c->at.y, levelElevation(m, c->level, c->z0))};
        break;
    case Kind::Beam:
        if (const BeamR* b = beamOf(m, i)) {
            const double z = levelElevation(m, b->level, nd.pts.empty() ? 0 : nd.pts[0].z);
            nd.pts = {ON_3dPoint(b->a.x, b->a.y, z), ON_3dPoint(b->b.x, b->b.y, z)};
        }
        break;
    default: pointsMore53(m, i, nd); break;
    }
}

void notes53(const Model& m, std::vector<std::string>& notes)
{
    for (const BeamR& b : m.beams) {
        const Item& it = m.items[b.item];
        const char* keysE[2] = {"start_column", "end_column"};
        for (int e = 0; e < 2; ++e) {
            const std::string was = str(it.before, keysE[e]);
            if (was.empty() || !str(it.d, keysE[e]).empty()) continue;
            if (e == 0 ? b.lostA : b.lostB) notes.push_back(tr("%1's column went: that end stays where it was.", label(m, b.item)));
            else notes.push_back(tr("%1 was moved on its own: it is no longer joined to its column.", label(m, b.item)));
        }
    }
    notesMore53(m, notes);
}

}  // namespace dn::arch::detail
