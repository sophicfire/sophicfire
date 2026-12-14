// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 53C (docs/commands/batch53_plan.md): curtain walls as architecture objects. A curtain wall runs along its own
// base line (a polyline in plan, open or closed) from its level up to a top level (or a height), over as many storeys as
// lie between: each segment is one straight band of card 59F's curtain wall (core/arch/CurtainWall.h), mullions a module
// apart, a transom at each floor it passes and an opaque spandrel over it, the vision glass between.
#include <algorithm>
#include <cmath>
#include <set>

#include "core/StructureQuick.h"
#include "core/Tr.h"
#include "core/arch/ArchObjects53Impl.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/CurtainWall.h"

namespace dn::arch::detail {

using namespace k53;
namespace bld = dn::arch::building;
namespace cw = dn::arch::building::curtain;

namespace {

bool closedOf(const Data& d) { return flag(d, "closed", false) && d.pts.size() >= 3; }

// Its base line in plan, outward on the right of each segment (closed: turned so the outside is outward; "flip": the
// other way).
std::vector<ON_2dPoint> baseLine(const Data& d, bool& closed)
{
    std::vector<ON_2dPoint> p;
    for (const auto& q : d.pts) p.emplace_back(q.x, q.y);
    closed = closedOf(d);
    if (closed) {
        double area = 0;
        for (size_t i = 0; i < p.size(); ++i) area += p[i].x * p[(i + 1) % p.size()].y - p[(i + 1) % p.size()].x * p[i].y;
        if (area < 0) std::reverse(p.begin(), p.end());  // counterclockwise: the outside is on the right
    }
    if (flag(d, "flip", false)) std::reverse(p.begin(), p.end());
    return p;
}

struct Span {
    double z0 = 0, z1 = 0;
    std::string level, top;
    std::vector<double> floors;  // the levels it passes, between its foot and its top
};

Span spanOf(const Model& m, const Data& d)
{
    Span s;
    s.level = str(d, "level");
    s.z0 = levelElevation(m, s.level, d.pts.empty() ? 0 : d.pts[0].z) + num(d, "base_offset", 0);
    const LevelR* T = levelByKey(m, str(d, "to_level"));
    const double h = num(d, "height", 0);
    if (T && T->elev > s.z0 + m.tol) s.z1 = T->elev, s.top = T->key;
    else if (h > m.tol) s.z1 = s.z0 + h;
    else if (const LevelR* up = levelAbove(m, s.level)) s.z1 = up->elev, s.top = up->key;
    else if (const LevelR* L = levelByKey(m, s.level)) s.z1 = s.z0 + L->storey;
    else s.z1 = s.z0 + mm(*m.doc, 3500);
    for (const LevelR& L : m.levels)
        if (L.elev > s.z0 + mm(*m.doc, 500) && L.elev < s.z1 - mm(*m.doc, 500)) s.floors.push_back(L.elev);
    return s;
}

// The frame's sizes: 0 (the system's own) to 600 mm, and a mullion under half its module. "": they will do.
std::string frameWrong(const Document& doc, const Data& d)
{
    for (const char* k : {"mullion", "mullion_depth", "transom"}) {
        const double v = num(d, k, 0);
        if (!(v >= 0) || v > mm(doc, 600) * 1.0001) return tr("%1 is 0 (the system's own) to 600 mm.", std::string(k));
    }
    if (num(d, "mullion", 0) > 0.5 * num(d, "module", mm(doc, 1500))) return tr("The mullions must be narrower than half the module.");
    return {};
}

}  // namespace

const Keys& keysCurtain()
{
    static const Keys k{
        {"level", "the level its foot is on (name or id)"},
        {"to_level", "the level its top reaches (empty: the next level, or height)"},
        {"height", "number: a fixed height when it has no top level (0: up to the next level)"},
        {"base_offset", "number: its foot above its level"},
        {"module", "number: mullions about this far apart"},
        {"spandrel", "number: the opaque band's height over each floor it passes (0: glass to the floor)"},
        {"mullion", "number: how wide the mullions are (0: the system's own, 55 mm unitized, 65 mm stick)"},
        {"mullion_depth", "number: how far the mullions stand out from the glass (0: the system's own, 50 mm unitized, 90 mm stick)"},
        {"transom", "number: how high the transoms are (0: 55 mm)"},
        {"system", "\"unitized\" (slim even frames) or \"stick\" (strong mullions, flush transoms)"},
        {"fins", "number: vertical fins standing this far out from the mullions (0: none)"},
        {"closed", "true: its base line goes round (the last point back to the first)"},
        {"flip", "true: the outside on the other side of its base line"}};
    return k;
}

void defaultsCurtain(const Document& doc, json::Value& p)
{
    p.set("to_level", json::Value::string(""));
    p.set("height", json::Value::number(0));
    p.set("base_offset", json::Value::number(0));
    p.set("module", json::Value::number(mm(doc, 1500)));
    p.set("spandrel", json::Value::number(mm(doc, 900)));
    p.set("system", json::Value::string("unitized"));
    p.set("mullion", json::Value::number(0));
    p.set("mullion_depth", json::Value::number(0));
    p.set("transom", json::Value::number(0));
    p.set("fins", json::Value::number(0));
    p.set("closed", json::Value::boolean(false));
    p.set("flip", json::Value::boolean(false));
}

bool prepareCurtain(Document& doc, const json::Value& given, Data& d, std::string& name, std::string* why)
{
    if (d.pts.size() < 2) return fail(why, tr("A curtain wall needs a base line (two points or more)."));
    const std::string sys = lower(str(d, "system", "unitized"));
    if (sys != "unitized" && sys != "stick") return fail(why, tr("A curtain wall's system is unitized or stick."));
    d.params.set("system", json::Value::string(sys));
    if (num(d, "module", 1) <= 0) return fail(why, tr("%1 must be more than 0.", std::string("module")));
    if (const std::string w = frameWrong(doc, d); !w.empty()) return fail(why, w);
    const std::string L = levelKeyFor(doc, given.get("level"), d.pts[0].z, why);
    if (L.empty() && given.get("level")) return false;
    d.params.set("level", json::Value::string(L));
    Model m = readModel(doc, false);
    resolveLevels(m);
    if (const LevelR* lv = levelByKey(m, L))
        for (auto& p : d.pts) p.z = lv->elev;
    if (const json::Value* t = given.get("to_level"); t && t->isString() && !t->s.empty()) {
        const LevelR* T = findLevel(m, t->s);
        const LevelR* B = levelByKey(m, L);
        if (!T) return fail(why, tr("There is no level %1 (ArchLevel adds one).", t->s));
        if (B && T->elev <= B->elev) return fail(why, tr("A curtain wall's top level must be above its own level."));
        d.params.set("to_level", json::Value::string(T->key));
    }
    if (name.empty()) name = nextName(doc, Kind::CurtainWall, "Curtain Wall");
    return true;
}

int patchCurtain(Document& doc, Data& d, const std::string& k, const json::Value& v, json::Value& val, std::string& why)
{
    if (k == "system") {
        if (!v.isString() || (lower(v.s) != "unitized" && lower(v.s) != "stick")) return why = tr("A curtain wall's system is unitized or stick."), -1;
        val = json::Value::string(lower(v.s));
        return 1;
    }
    if (k == "module" && (!v.isNumber() || v.n <= 0)) return why = tr("%1 must be more than 0.", k), -1;
    if ((k == "spandrel" || k == "fins" || k == "height") && (!v.isNumber() || v.n < 0)) return why = tr("%1 must be more than 0.", k), -1;
    if (k == "mullion" || k == "mullion_depth" || k == "transom" || k == "module") {
        if (!v.isNumber()) return why = tr("%1 is 0 (the system's own) to 600 mm.", k), -1;
        Data t = d;
        t.params.set(k, v);
        if (why = frameWrong(doc, t); !why.empty()) return -1;
    }
    if (k == "to_level" && v.isString() && !v.s.empty()) {
        Model m = readModel(doc, false);
        resolveLevels(m);
        const LevelR* T = findLevel(m, v.s);
        if (!T) return why = tr("There is no level %1 (ArchLevel adds one).", v.s), -1;
        val = json::Value::string(T->key);
        (void)d;
        return 1;
    }
    return 0;
}

std::string signatureCurtain(const Model& m, size_t i)
{
    const Data& d = m.items[i].d;
    Sig s;
    for (const auto& q : d.pts) s.p(ON_2dPoint(q.x, q.y));
    const Span sp = spanOf(m, d);
    s.n(sp.z0), s.n(sp.z1);
    for (double f : sp.floors) s.n(f);
    for (const char* k : {"module", "spandrel", "fins", "mullion", "mullion_depth", "transom"}) s.n(num(d, k, 0));
    s.t(str(d, "system")), s.n(flag(d, "closed", false)), s.n(flag(d, "flip", false));
    return s.s;
}

std::unique_ptr<ON_Geometry> buildCurtain(Model& m, size_t i, std::string& why, json::Value& facts)
{
    const Data& d = m.items[i].d;
    bool closed = false;
    const std::vector<ON_2dPoint> base = baseLine(d, closed);
    const Span sp = spanOf(m, d);
    if (base.size() < 2 || !(sp.z1 - sp.z0 > m.tol)) {
        why = "it has no base line or no height";
        return nullptr;
    }
    const Document& doc = *m.doc;
    cw::Params P;
    P.m = mm(doc, 1000);
    P.module = std::max(num(d, "module", mm(doc, 1500)), mm(doc, 300)) / P.m;
    P.stick = lower(str(d, "system", "unitized")) == "stick";
    P.fins = num(d, "fins", 0) / P.m;
    P.mullion = num(d, "mullion", 0) / P.m, P.mullionDepth = num(d, "mullion_depth", 0) / P.m, P.transom = num(d, "transom", 0) / P.m;
    const structure::Flatness F = structure::flatness();
    const double spandrel = num(d, "spandrel", mm(doc, 900));
    // The rows: its foot, each floor it passes (with the spandrel over it), its top.
    std::vector<double> rows{sp.z0};
    std::vector<char> span;
    for (double f : sp.floors) {
        span.push_back(0);
        rows.push_back(f);
        if (spandrel > m.tol && f + spandrel < sp.z1 - mm(doc, 300)) {
            span.push_back(1);
            rows.push_back(f + spandrel);
        }
    }
    span.push_back(0);
    rows.push_back(sp.z1);
    auto b = std::make_unique<ON_Brep>();
    int vision = 0, spandrels = 0, bays = 0, flat = 0, panels = 0;
    double glassArea = 0, spandrelArea = 0, length = 0;
    const size_t n = base.size(), segs = closed ? n : n - 1;
    for (size_t k = 0; k < segs; ++k) {
        const ON_2dPoint A = base[k], B = base[(k + 1) % n];
        ON_2dVector u = B - A;
        const double L = u.Length();
        if (!(L > m.tol)) continue;
        u = u / L;
        length += L;
        const ON_3dVector N(u.y, -u.x, 0);  // outward: on the right
        cw::Band band;
        band.at = [A, u](double s, double z) { return ON_3dPoint(A.x + s * u.x, A.y + s * u.y, z); };
        band.normal = [N](double, double) { return N; };
        band.L = L, band.straight = true, band.closed = false, band.head = true;
        band.last = !closed && k + 1 == segs;  // an open wall ends with a mullion
        band.rows = rows, band.spandrel = span;
        band.u0 = cw::divide(L, P.module * P.m, false);
        band.u1 = band.u0;
        band.strong.assign(band.u0.size(), 0);
        cw::Out o;
        cw::build(band, P, F, o);
        for (const cw::Quads* q : {&o.glass[0], &o.glass[1], &o.glass[2], &o.spandrel, &o.frame, &o.fins})
            for (const auto& f : q->quads) bld::appendQuad(*b, q->pts[size_t(f[0])], q->pts[size_t(f[1])], q->pts[size_t(f[2])], q->pts[size_t(f[3])]);
        vision += o.vision, spandrels += o.spandrels, bays += o.columns;
        flat += o.kinds[0], panels += o.kinds[0] + o.kinds[1] + o.kinds[2];
        glassArea += o.glassArea, spandrelArea += o.spandrelArea;
    }
    if (b->m_F.Count() == 0) {
        why = "it could not be made";
        return nullptr;
    }
    facts.set("length", json::Value::number(length));
    facts.set("height", json::Value::number(sp.z1 - sp.z0));
    facts.set("base", json::Value::number(sp.z0));
    facts.set("top", json::Value::number(sp.z1));
    facts.set("storeys", json::Value::number(double(sp.floors.size() + 1)));
    facts.set("bays", json::Value::number(bays));
    facts.set("panels", json::Value::number(panels));
    facts.set("vision", json::Value::number(vision));
    facts.set("spandrels", json::Value::number(spandrels));
    facts.set("flat_panels", json::Value::number(flat));
    facts.set("glass_area", json::Value::number(glassArea));
    facts.set("spandrel_area", json::Value::number(spandrelArea));
    const double wall = length * (sp.z1 - sp.z0);
    if (wall > 0) facts.set("glass_share", json::Value::number(std::round(1000 * glassArea / wall) / 1000));
    return b;
}

void detailsCurtain(const Document&, const Model& m, size_t i, Info& r)
{
    const Data& d = m.items[i].d;
    const Span sp = spanOf(m, d);
    r.set("level", Info::of(levelName(m, sp.level)));
    r.set("top_level", sp.top.empty() ? Info() : Info::of(levelName(m, sp.top)));
    r.set("base", Info::of(sp.z0));
    r.set("top", Info::of(sp.z1));
    // The rooms behind it on its level (a little in from each segment's middle).
    bool closed = false;
    const std::vector<ON_2dPoint> base = baseLine(d, closed);
    std::vector<Info> rooms;
    std::set<int> seen;
    const size_t n = base.size(), segs = closed ? n : (n ? n - 1 : 0);
    for (size_t k = 0; k < segs; ++k) {
        ON_2dVector u = base[(k + 1) % n] - base[k];
        if (!u.Unitize()) continue;
        const ON_2dPoint in = 0.5 * (base[k] + base[(k + 1) % n]) + mm(*m.doc, 400) * ON_2dVector(-u.y, u.x);
        const int room = roomAt(m, sp.level, in);
        if (room >= 0 && seen.insert(room).second) rooms.push_back(ref(m, size_t(room)));
    }
    r.set("rooms_behind", Info::listOf(std::move(rooms)));
    r.set("facades", Info::of(double(segs)));
}

}  // namespace dn::arch::detail
