// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A: the geometry of the architecture objects, made from their parameters and from what they hang on
// (core/arch/ArchObjectModel.h). Solids are made of planar faces (core/SketchModel.h, core/Sketch1001.h) and written as
// plain polysurfaces; levels, grid lines and rooms are curves.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/arch/ArchObjectModel.h"
#include "core/arch/ArchObjects53.h"
#include "core/arch/Floors.h"

namespace dn::arch::detail {

namespace {

using s1001::addBox;
using s1001::addPrism;

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

ON_3dPoint P3(const ON_2dPoint& p, double z) { return ON_3dPoint(p.x, p.y, z); }
ON_3dVector V3(const ON_2dVector& v, double z = 0) { return ON_3dVector(v.x, v.y, z); }

struct Sig {
    std::string s;
    void n(double v)
    {
        char b[40];
        std::snprintf(b, sizeof b, "%.7g;", std::abs(v) < 1e-9 ? 0.0 : v);
        s += b;
    }
    void t(const std::string& x)
    {
        s += x;
        s += '|';
    }
    void p(const ON_2dPoint& q)
    {
        n(q.x);
        n(q.y);
    }
    void p(const ON_3dPoint& q)
    {
        n(q.x);
        n(q.y);
        n(q.z);
    }
    void loop(const Loop& l)
    {
        n(double(l.size()));
        for (const auto& q : l) p(q);
    }
};

const RoomR* roomOf(const Model& m, size_t item)
{
    for (const RoomR& r : m.rooms)
        if (r.item == item) return &r;
    return nullptr;
}
const StairR* stairOf(const Model& m, size_t item)
{
    for (const StairR& s : m.stairs)
        if (s.item == item) return &s;
    return nullptr;
}
const OpeningR* openingOf(const Model& m, size_t item)
{
    for (const OpeningR& o : m.openings)
        if (o.item == item) return &o;
    return nullptr;
}
const WallR* wallOf(const Model& m, size_t item)
{
    auto it = m.wallOfItem.find(item);
    return it == m.wallOfItem.end() ? nullptr : &m.walls[size_t(it->second)];
}

std::unique_ptr<ON_Brep> brepOf(const SketchModel& sm)
{
    auto b = sm.toBrep(nullptr, true);  // tidy: surfaces no bigger than their faces
    if (b && !b->IsValid()) b->Compact();
    return b;
}

// Faces of a closed solid, each turned to face away from the solid's middle.
void addSolid(SketchModel& out, const std::vector<std::vector<ON_3dPoint>>& faces)
{
    ON_3dPoint mid(0, 0, 0);
    int n = 0;
    for (const auto& f : faces)
        for (const auto& q : f) {
            mid = mid + q;
            ++n;
        }
    if (n) mid = mid / double(n);
    SketchModel t(out.tolerance(), out.angleTolerance());
    for (const auto& f : faces) {
        ON_3dVector nn = s1001::loopNormal(f);
        if (!nn.Unitize()) continue;
        ON_3dPoint c(0, 0, 0);
        for (const auto& q : f) c = c + q;
        c = c / double(f.size());
        if (nn * (c - mid) < 0) nn = -nn;
        t.addFaceRaw(f, {}, nn);
    }
    out.append(t);
}

// ---- slabs and roofs: the outline they have now

struct SlabShape {
    Loop outline;
    std::vector<Loop> holes;
    double top = 0, t = 0;
    std::vector<std::string> skipped;  // holes left out (not inside the outline)
};

Loop grown(const Loop& l, double d)
{
    if (std::abs(d) < 1e-12 || l.size() < 3) return l;
    // Counterclockwise: the left is inside, so out is a negative offset.
    const auto pts = s1001::offsetPolyline(at(l, 0), true, ON_3dVector::ZAxis, -d);
    return plan(pts);
}

SlabShape slabShape(const Model& m, size_t item)
{
    const Data& d = m.items[item].d;
    SlabShape s;
    const std::string level = str(d, "level");
    s.t = std::max(num(d, "thickness", mm(*m.doc, 200)), m.tol * 10);
    s.top = levelElevation(m, level, d.pts.empty() ? 0 : d.pts[0].z + s.t) + num(d, "top_offset", 0);
    const auto loops = loopsOf(d);
    const RoomR* room = nullptr;
    if (lower(str(d, "mode", "outline")) == "room")
        if (auto it = m.byKey.find(str(d, "room")); it != m.byKey.end()) room = roomOf(m, it->second);
    if (room && room->outline.size() >= 3) s.outline = grown(room->outline, num(d, "grow", 0));
    else if (!loops.empty()) s.outline = plan(loops[0]);
    if (signedArea(s.outline) < 0) std::reverse(s.outline.begin(), s.outline.end());
    std::vector<Loop> holes;
    for (size_t k = 1; k < loops.size(); ++k) holes.push_back(plan(loops[k]));
    // Stairs coming up to this level: their footprint is cut out.
    if (!level.empty())
        for (const StairR& st : m.stairs)
            if (st.to == level && st.footprint.size() >= 3 && s.outline.size() >= 3 && insideLoop(s.outline, pointInside(st.footprint)))
                holes.push_back(st.footprint);
    for (auto& h : holes) {
        bool in = h.size() >= 3;
        for (const auto& q : h) in = in && insideLoop(s.outline, q);
        if (in) s.holes.push_back(h);
        else s.skipped.push_back("a hole runs past the slab's edge");
    }
    return s;
}

struct RoofShape {
    Loop outline;  // where it stands (before the overhang)
    double base = 0;
};

RoofShape roofShape(const Model& m, size_t item)
{
    const Data& d = m.items[item].d;
    RoofShape r;
    std::vector<Loop> plans;
    double top = -1e300;
    if (const json::Value* ws = d.params.get("walls"); ws && ws->isArray())
        for (const auto& k : ws->items) {
            if (!k.isString()) continue;
            auto it = m.byKey.find(k.s);
            if (it == m.byKey.end()) continue;
            if (const WallR* w = wallOf(m, it->second)) {
                plans.push_back(w->plan());
                top = std::max(top, w->z1);
            }
        }
    if (!plans.empty()) {
        const auto outs = outerOutlines(plans, m.tol);
        if (!outs.empty()) r.outline = outs[0];
        r.base = top + num(d, "base_offset", 0);
    }
    if (r.outline.size() < 3) {
        // On an outline (or walls no longer there: the outline it last had).
        r.outline = plan(d.pts);
        if (!plans.empty()) r.base = top + num(d, "base_offset", 0);
        else if (levelByKey(m, str(d, "level"))) r.base = levelElevation(m, str(d, "level"), 0) + num(d, "base_height", 0);
        else r.base = d.pts.empty() ? 0 : d.pts[0].z;
    }
    if (signedArea(r.outline) < 0) std::reverse(r.outline.begin(), r.outline.end());
    return r;
}

// A rectangle round an outline lined up with its longest side: corner O, along u (length lu), across v (lv).
void rectFrame(const Loop& L, bool shortRidge, ON_2dPoint& O, ON_2dVector& u, ON_2dVector& v, double& lu, double& lv)
{
    double best = -1;
    u = ON_2dVector(1, 0);
    for (size_t i = 0; i < L.size(); ++i) {
        const ON_2dVector e = L[(i + 1) % L.size()] - L[i];
        if (e.Length() > best) {
            best = e.Length();
            u = e;
        }
    }
    u.Unitize();
    v = ON_2dVector(-u.y, u.x);
    auto measure = [&] {
        double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
        for (const auto& q : L) {
            const double a = ON_2dVector(q) * u, b = ON_2dVector(q) * v;
            u0 = std::min(u0, a), u1 = std::max(u1, a), v0 = std::min(v0, b), v1 = std::max(v1, b);
        }
        O = ON_2dPoint(u0 * u.x + v0 * v.x, u0 * u.y + v0 * v.y);
        lu = u1 - u0;
        lv = v1 - v0;
    };
    measure();
    if ((lu < lv) != shortRidge) {
        u = v;
        v = ON_2dVector(-u.y, u.x);
        measure();
    }
}

double slabAboveThickness(const Model& m, const RoomR& r);

}  // namespace

// Batch 53: a slab's outline and holes as it is made now (a railing on its edge follows it).
bool slabPlan(const Model& m, size_t item, Loop& outline, std::vector<Loop>& holes, double& top)
{
    if (item >= m.items.size() || m.items[item].d.kind != Kind::Slab) return false;
    const SlabShape s = slabShape(m, item);
    outline = s.outline, holes = s.holes, top = s.top;
    return outline.size() >= 3;
}

std::string signature(const Model& m, size_t i)
{
    const Data& d = m.items[i].d;
    Sig s;
    s.t(kindName(d.kind));
    switch (d.kind) {
    case Kind::Level:
        s.n(num(d, "elevation", 0));
        s.n(num(d, "storey_height", 0));
        for (const auto& q : d.pts) s.p(ON_2dPoint(q.x, q.y));
        break;
    case Kind::Grid:
        for (const auto& q : d.pts) s.p(q);
        break;
    case Kind::Wall:
        if (const WallR* w = wallOf(m, i)) {
            s.loop(w->plan());
            s.n(w->z0);
            s.n(w->z1);
            std::vector<const OpeningR*> os;
            for (const OpeningR& o : m.openings)
                if (o.wall >= 0 && m.walls[size_t(o.wall)].item == i) os.push_back(&o);
            std::sort(os.begin(), os.end(), [](auto* a, auto* b) { return a->along < b->along; });
            for (const OpeningR* o : os) {
                s.n(o->along), s.n(o->w), s.n(o->h), s.n(o->sill), s.n(o->fits ? 1 : 0);
            }
        }
        break;
    case Kind::Door:
    case Kind::Window:
        if (const OpeningR* o = openingOf(m, i); o && o->wall >= 0) {
            const WallR& w = m.walls[size_t(o->wall)];
            s.p(w.a), s.p(w.b), s.n(w.offL), s.n(w.offR), s.n(w.z0);
            s.n(o->along), s.n(o->w), s.n(o->h), s.n(o->sill);
            s.t(str(d, "swing", "left"));
            if (const int panes = int(num(d, "panes", 1)); panes > 1) s.n(panes);
            // Card 50A: its type's frame and leaf or pane (changing the type, or editing it, makes it again).
            if (o->typeInSig) s.t(o->type), s.n(o->kit.frameWidth), s.n(o->kit.frameDepth), s.n(o->kit.leaf), s.n(o->kit.glass);
        }
        break;
    case Kind::Room:
        if (const RoomR* r = roomOf(m, i)) {
            s.n(r->z);
            s.n(r->enclosed ? 1 : 0);
            s.loop(r->outline);
            // Card 35B: its clear height (a fact) follows the storey and the slab above.
            const LevelR* L = levelByKey(m, r->level);
            const LevelR* up = levelAbove(m, r->level);
            s.n((up ? up->elev - r->z : (L ? L->storey : 0)) - slabAboveThickness(m, *r));
        }
        break;
    case Kind::Slab: {
        const SlabShape sh = slabShape(m, i);
        s.n(sh.top), s.n(sh.t);
        s.loop(sh.outline);
        for (const auto& h : sh.holes) s.loop(h);
        // Card 51A: a mass floor is made again whenever it was cut again (its low part and areas may change alone).
        if (floors::isMassSlab(d)) s.t(d.facts.str("cut_sig"));
        break;
    }
    case Kind::Stair:
        if (const StairR* st = stairOf(m, i)) {
            s.n(st->z0), s.n(st->z1), s.n(st->risers), s.n(st->going), s.n(st->width);
            s.p(d.pts[0]), s.p(d.pts[1]);
            s.t(str(d, "shape", "straight"));
            s.n(flag(d, "rails", true) && !stairHasRailing(m, i) ? 1 : 0), s.n(num(d, "rail_height", 0)), s.n(num(d, "landing", 0)), s.n(num(d, "gap", 0));
            s.n(num(d, "max_flight", 16));
        }
        break;
    case Kind::Roof: {
        const RoofShape r = roofShape(m, i);
        s.loop(r.outline);
        s.n(r.base);
        s.t(str(d, "type", "gable"));
        for (const char* k : {"pitch", "overhang", "thickness", "parapet_height", "parapet_thickness", "teeth"}) s.n(num(d, k, -1));
        s.t(str(d, "ridge", "long"));
        break;
    }
    case Kind::None: break;
    default: s.t(signature53(m, i)); break;  // batch 53
    }
    return s.s;
}

namespace {

std::unique_ptr<ON_Geometry> buildLevel(const Model& m, const Data& d, json::Value& facts)
{
    const double z = num(d, "elevation", d.pts.empty() ? 0 : d.pts[0].z);
    ON_2dPoint a(0, 0), b(mm(*m.doc, 20000), mm(*m.doc, 15000));
    if (d.pts.size() >= 2 && std::abs(d.pts[0].x - d.pts[1].x) > m.tol && std::abs(d.pts[0].y - d.pts[1].y) > m.tol) {
        a = ON_2dPoint(std::min(d.pts[0].x, d.pts[1].x), std::min(d.pts[0].y, d.pts[1].y));
        b = ON_2dPoint(std::max(d.pts[0].x, d.pts[1].x), std::max(d.pts[0].y, d.pts[1].y));
    }
    ON_Polyline pl;
    pl.Append(ON_3dPoint(a.x, a.y, z));
    pl.Append(ON_3dPoint(b.x, a.y, z));
    pl.Append(ON_3dPoint(b.x, b.y, z));
    pl.Append(ON_3dPoint(a.x, b.y, z));
    pl.Append(ON_3dPoint(a.x, a.y, z));
    facts.set("elevation", json::Value::number(z));
    facts.set("storey_height", json::Value::number(num(d, "storey_height", 0)));
    return std::make_unique<ON_PolylineCurve>(pl);
}

std::unique_ptr<ON_Geometry> buildWall(const Model& m, size_t i, std::string& why, json::Value& facts)
{
    const WallR* w = wallOf(m, i);
    if (!w) {
        why = "the wall has no length";
        return nullptr;
    }
    SketchModel sm(m.tol, ON_PI / 180);
    if (!addPrism(sm, at(w->plan(), w->z0), ON_3dVector(0, 0, w->z1 - w->z0))) {
        why = "the wall could not be made (its corners fold over)";
        return nullptr;
    }
    std::vector<const OpeningR*> os;
    for (const OpeningR& o : m.openings)
        if (o.wall >= 0 && m.walls[size_t(o.wall)].item == i && o.fits) os.push_back(&o);
    std::sort(os.begin(), os.end(), [](auto* a, auto* b) { return a->along < b->along; });
    int cut = 0;
    for (const OpeningR* o : os) {
        const ON_2dPoint c = w->at(o->along) + w->offL * w->n;
        const ON_3dPoint bottom = P3(c, w->z0 + o->sill);
        const int f = sm.faceAt(bottom + ON_3dVector(0, 0, o->h / 2));
        std::string r;
        if (f >= 0 && s1001::cutOpening(sm, f, bottom, o->w, o->h, w->t, &r)) ++cut;
    }
    auto b = brepOf(sm);
    if (!b) {
        why = "the wall could not be made";
        return nullptr;
    }
    facts.set("length", json::Value::number(w->len));
    facts.set("thickness", json::Value::number(w->t));
    facts.set("height", json::Value::number(w->z1 - w->z0));
    facts.set("openings", json::Value::number(cut));
    // Where its line was when made (not moved with it): walls joined to it follow when it alone is moved.
    json::Value ends = json::Value::array();
    for (double v : {w->a.x, w->a.y, w->b.x, w->b.y}) ends.push(json::Value::number(v));
    facts.set("ends", std::move(ends));
    return b;
}

std::unique_ptr<ON_Geometry> buildOpening(const Model& m, size_t i, std::string& why, json::Value& facts)
{
    const OpeningR* o = openingOf(m, i);
    if (!o || o->wall < 0) {
        why = "it is not in a wall";
        return nullptr;
    }
    const WallR& w = m.walls[size_t(o->wall)];
    // Card 50A: the frame, leaf and pane from its component type (arch-door / arch-window: 50, 100, 40 and 10 mm).
    const double fw = std::min(o->kit.frameWidth, o->w / 4), fd = std::max(std::min(w.t, o->kit.frameDepth), m.tol * 20);
    const ON_2dPoint c = w.at(o->along) + ((w.offL - w.offR) / 2) * w.n;
    const double z = w.z0 + o->sill;
    const ON_3dVector N = V3(w.n);
    auto pt = [&](double x, double y, double across) { return P3(c + x * w.d, z + y) + across * N; };
    auto rect = [&](double x0, double y0, double x1, double y1, double across) {
        return std::vector<ON_3dPoint>{pt(x0, y0, across), pt(x1, y0, across), pt(x1, y1, across), pt(x0, y1, across)};
    };
    const double W2 = o->w / 2, H = o->h;
    SketchModel sm(m.tol, ON_PI / 180);
    if (o->door) {
        std::vector<ON_3dPoint> u{pt(-W2, 0, -fd / 2),          pt(-W2 + fw, 0, -fd / 2), pt(-W2 + fw, H - fw, -fd / 2),
                                  pt(W2 - fw, H - fw, -fd / 2), pt(W2 - fw, 0, -fd / 2),  pt(W2, 0, -fd / 2),
                                  pt(W2, H, -fd / 2),           pt(-W2, H, -fd / 2)};
        addPrism(sm, u, fd * N);
        const double lt = std::min(o->kit.leaf, fd);
        addPrism(sm, rect(-W2 + fw, 0, W2 - fw, H - fw, -lt / 2), lt * N);
    } else {
        // Panes side by side, as wide as each other, a bar as wide as the frame's side between two (no narrower than the bar).
        const int panes = std::clamp(int(num(m.items[i].d, "panes", 1)), 1, std::max(1, int(std::floor((o->w - fw) / (2 * fw)))));
        const double pw = (o->w - fw) / panes - fw;
        std::vector<std::vector<ON_3dPoint>> holes;
        for (int k = 0; k < panes; ++k) {
            const double x = -W2 + fw + k * (pw + fw);
            holes.push_back(rect(x, fw, x + pw, H - fw, -fd / 2));
        }
        addPrism(sm, rect(-W2, 0, W2, H, -fd / 2), fd * N, holes);
        const double gt = std::min(o->kit.glass, fd / 2);
        for (int k = 0; k < panes; ++k) {
            const double x = -W2 + fw + k * (pw + fw);
            addPrism(sm, rect(x, fw, x + pw, H - fw, -gt / 2), gt * N);
        }
    }
    auto b = brepOf(sm);
    if (!b) {
        why = "it could not be made";
        return nullptr;
    }
    facts.set("along", json::Value::number(o->along));
    facts.set("width", json::Value::number(o->w));
    facts.set("height", json::Value::number(o->h));
    facts.set("sill", json::Value::number(o->sill));
    return b;
}

double slabAboveThickness(const Model& m, const RoomR& r)
{
    const LevelR* up = levelAbove(m, r.level);
    if (!up || r.outline.size() < 3) return 0;
    const ON_2dPoint c = pointInside(r.outline);
    for (size_t k = 0; k < m.items.size(); ++k)
        if (m.items[k].d.kind == Kind::Slab && str(m.items[k].d, "level") == up->key) {
            const SlabShape sh = slabShape(m, k);
            if (sh.outline.size() >= 3 && insideLoop(sh.outline, c)) return sh.t;
        }
    return 0;
}

std::unique_ptr<ON_Geometry> buildRoom(const Model& m, size_t i, std::string& why, json::Value& facts)
{
    const RoomR* r = roomOf(m, i);
    if (!r || r->outline.size() < 3) {
        why = "the walls do not close round it";
        return nullptr;
    }
    ON_Polyline pl;
    for (const auto& q : r->outline) pl.Append(P3(q, r->z));
    pl.Append(P3(r->outline[0], r->z));
    double perim = 0;
    for (size_t k = 0; k < r->outline.size(); ++k) perim += r->outline[k].DistanceTo(r->outline[(k + 1) % r->outline.size()]);
    const LevelR* L = levelByKey(m, r->level);
    const LevelR* up = levelAbove(m, r->level);
    const double storey = up ? up->elev - r->z : (L ? L->storey : 0);
    facts.set("area", json::Value::number(signedArea(r->outline)));
    facts.set("perimeter", json::Value::number(perim));
    facts.set("clear_height", json::Value::number(storey - slabAboveThickness(m, *r)));
    facts.set("enclosed", json::Value::boolean(r->enclosed));
    return std::make_unique<ON_PolylineCurve>(pl);
}

std::unique_ptr<ON_Geometry> buildSlab(const Model& m, size_t i, std::string& why, json::Value& facts)
{
    const SlabShape s = slabShape(m, i);
    if (s.outline.size() < 3 || std::abs(signedArea(s.outline)) <= m.tol * m.tol) {
        why = "it has no outline";
        return nullptr;
    }
    SketchModel sm(m.tol, ON_PI / 180);
    std::vector<std::vector<ON_3dPoint>> holes;
    for (const auto& h : s.holes) holes.push_back(at(h, s.top - s.t));
    if (!addPrism(sm, at(s.outline, s.top - s.t), ON_3dVector(0, 0, s.t), holes)) {
        why = "it could not be made";
        return nullptr;
    }
    auto b = brepOf(sm);
    if (!b) {
        why = "it could not be made";
        return nullptr;
    }
    double area = signedArea(s.outline);
    for (const auto& h : s.holes) area -= std::abs(signedArea(h));
    facts.set("area", json::Value::number(area));
    // Card 51A: a mass floor's area is what its cut worked out: the counted part (clear height enough), the low part
    // apart, the whole cut and its perimeter.
    if (const Data& d = m.items[i].d; floors::isMassSlab(d)) {
        // Card 77I (batch46 51A, C18 "ladder lines"): a mass floor's outline is its cut through a curved form, a point
        // every few degrees, so its edge was a ladder of facet seams; marked as facets (card 49B), only real folds show.
        b->SetUserString(L"DNURBS.Facets", L"1");
        for (const char* k : {"cut_sig", "cut_at", "cut_area", "low_area", "area", "perimeter"})
            if (const json::Value* v = d.facts.get(k)) facts.set(k, *v);
    }
    facts.set("thickness", json::Value::number(s.t));
    facts.set("top", json::Value::number(s.top));
    facts.set("holes", json::Value::number(double(s.holes.size())));
    // Holes running past its edge (a stair coming up across it) are left out.
    facts.set("holes_left_out", json::Value::number(double(s.skipped.size())));
    return b;
}

// Rails on both sides of a flight: a bar along its nosings at `railH` and a post at each end.
void addRails(SketchModel& sm, const ON_3dPoint& o, const ON_3dVector& r, const ON_3dVector& s, int n, double R, double G, double W,
              double railH, double bar)
{
    const ON_3dVector Z = ON_3dVector::ZAxis;
    for (double y : {bar / 2, W - bar / 2}) {
        const ON_3dPoint a = o + y * s - (bar / 2) * s, b = a + (n - 1) * G * r;
        const ON_3dPoint a0 = a + (R + railH) * Z, b0 = b + (n * R + railH) * Z;
        addPrism(sm, {a0, b0, b0 + bar * Z, a0 + bar * Z}, bar * s);
        addBox(sm, a + R * Z, bar * r, bar * s, railH * Z);
        addBox(sm, b - bar * r + n * R * Z, bar * r, bar * s, railH * Z);
    }
}

std::unique_ptr<ON_Geometry> buildStair(const Model& m, size_t i, std::string& why, json::Value& facts)
{
    const StairR* st = stairOf(m, i);
    const Data& d = m.items[i].d;
    if (!st) {
        why = "its top level is not above its bottom level";
        return nullptr;
    }
    ON_3dVector r = d.pts[1] - d.pts[0];
    r.z = 0;
    if (!r.Unitize()) r = ON_3dVector::XAxis;
    const ON_3dVector s = ON_CrossProduct(r, ON_3dVector::ZAxis), Z = ON_3dVector::ZAxis;
    const ON_3dPoint o(d.pts[0].x, d.pts[0].y, st->z0);
    s1001::StairParams p;
    p.style = s1001::StairParams::Style::Solid;
    p.width = st->width;
    p.riser = st->riser;
    p.tread = st->going;
    p.rails = false;
    const bool rails = flag(d, "rails", true) && !stairHasRailing(m, i);  // batch 53: a railing object on it instead
    const double railH = num(d, "rail_height", mm(*m.doc, 900)), bar = mm(*m.doc, 40);
    const std::string shape = lower(str(d, "shape", "straight"));
    const int maxFlight = std::max(3, int(num(d, "max_flight", 16)));
    SketchModel sm(m.tol, ON_PI / 180);
    int flights = 1;
    double run = st->risers * st->going;
    if (shape == "u") {
        s1001::StairUParams u;
        static_cast<s1001::StairParams&>(u) = p;
        u.risers = (st->risers + 1) / 2;
        u.risers2 = st->risers - u.risers;
        u.gap = num(d, "gap", mm(*m.doc, 100));
        s1001::buildStairU(sm, o, r, u);
        if (rails) {
            addRails(sm, o, r, s, u.risers, st->riser, st->going, st->width, railH, bar);
            const ON_3dPoint o2 = o + (u.risers * st->going) * r + (2 * st->width + u.gap) * s + (u.risers * st->riser) * Z;
            addRails(sm, o2, -r, -s, u.risers2, st->riser, st->going, st->width, railH, bar);
        }
        flights = 2;
        run = u.risers * st->going + st->width;
    } else if (st->risers > maxFlight) {
        const int n1 = (st->risers + 1) / 2, n2 = st->risers - n1;
        const double landing = num(d, "landing", st->width);
        p.risers = n1;
        s1001::buildFlight(sm, o, r, p, 0);
        addBox(sm, o + (n1 * st->going) * r, landing * r, st->width * s, (n1 * st->riser) * Z);
        s1001::StairParams p2 = p;
        p2.risers = n2;
        const ON_3dPoint o2 = o + (n1 * st->going + landing) * r + (n1 * st->riser) * Z;
        s1001::buildFlight(sm, o2, r, p2, n1 * st->riser);
        if (rails) {
            addRails(sm, o, r, s, n1, st->riser, st->going, st->width, railH, bar);
            addRails(sm, o2, r, s, n2, st->riser, st->going, st->width, railH, bar);
        }
        flights = 2;
        run = n1 * st->going + landing + n2 * st->going;
    } else {
        p.risers = st->risers;
        s1001::buildFlight(sm, o, r, p, 0);
        if (rails) addRails(sm, o, r, s, st->risers, st->riser, st->going, st->width, railH, bar);
    }
    auto b = brepOf(sm);
    if (!b) {
        why = "it could not be made";
        return nullptr;
    }
    facts.set("risers", json::Value::number(st->risers));
    facts.set("riser", json::Value::number(st->riser));
    facts.set("going", json::Value::number(st->going));
    facts.set("step_rule", json::Value::number(2 * st->riser + st->going));
    facts.set("run", json::Value::number(run));
    facts.set("width", json::Value::number(st->width));
    facts.set("flights", json::Value::number(flights));
    return b;
}

std::unique_ptr<ON_Geometry> buildRoof(const Model& m, size_t i, std::string& why, json::Value& facts)
{
    const Data& d = m.items[i].d;
    const RoofShape rs = roofShape(m, i);
    if (rs.outline.size() < 3) {
        why = "it has no outline (no walls under it)";
        return nullptr;
    }
    const std::string type = lower(str(d, "type", "gable"));
    const double pitch = std::clamp(num(d, "pitch", 30), 1.0, 75.0), tp = std::tan(pitch * ON_PI / 180);
    const double oh = std::max(0.0, num(d, "overhang", mm(*m.doc, 500)));
    const double zb = rs.base;
    SketchModel sm(m.tol, ON_PI / 180);
    double top = zb, area = 0;
    const ON_3dVector Z = ON_3dVector::ZAxis;
    if (type == "flat") {
        const double t = std::max(num(d, "thickness", mm(*m.doc, 250)), m.tol * 10);
        const Loop g = grown(rs.outline, oh);
        if (!addPrism(sm, at(g, zb), t * Z)) {
            why = "its outline folds over itself";
            return nullptr;
        }
        top = zb + t;
        const double ph = num(d, "parapet_height", mm(*m.doc, 900)), pt = num(d, "parapet_thickness", mm(*m.doc, 200));
        if (ph > m.tol && pt > m.tol) {
            const Loop inner = grown(g, -pt);
            if (inner.size() >= 3 && signedArea(inner) > 0) addPrism(sm, at(g, zb + t), ph * Z, {at(inner, zb + t)});
            top += ph;
        }
        area = signedArea(g);
    } else {
        ON_2dPoint O;
        ON_2dVector u, v;
        double lu = 0, lv = 0;
        rectFrame(rs.outline, lower(str(d, "ridge", "long")) == "short", O, u, v, lu, lv);
        O = O - oh * u - oh * v;
        lu += 2 * oh;
        lv += 2 * oh;
        area = lu * lv;
        auto q = [&](double a, double b, double z) { return P3(O + a * u + b * v, z); };
        const ON_3dVector along = V3(u) * lu;
        if (type == "hip") {
            // The ridge runs along the longer side; a square makes a pyramid.
            ON_2dPoint O2 = O;
            ON_2dVector u2 = u, v2 = v;
            double a = lu, b = lv;
            if (a < b) {
                O2 = O + lu * u;
                u2 = v;
                v2 = -u;
                std::swap(a, b);
            }
            const double h = b / 2 * tp;
            auto Q = [&](double x, double y, double z) { return P3(O2 + x * u2 + y * v2, z); };
            const ON_3dPoint A = Q(0, 0, zb), B = Q(a, 0, zb), C = Q(a, b, zb), D = Q(0, b, zb);
            const ON_3dPoint r1 = Q(b / 2, b / 2, zb + h), r2 = Q(a - b / 2, b / 2, zb + h);
            if (r1.DistanceTo(r2) <= m.tol) addSolid(sm, {{A, B, r1}, {B, C, r1}, {C, D, r1}, {D, A, r1}, {A, B, C, D}});
            else addSolid(sm, {{A, B, r2, r1}, {B, C, r2}, {C, D, r1, r2}, {D, A, r1}, {A, B, C, D}});
            top = zb + h;
        } else if (type == "mono") {
            const double h = lv * tp;
            addPrism(sm, {q(0, 0, zb), q(0, lv, zb), q(0, lv, zb + h)}, along);
            top = zb + h;
        } else if (type == "sawtooth") {
            const int n = std::max(1, int(num(d, "teeth", 3)));
            const double tw = lv / n, ht = tw * tp, tb = std::max(num(d, "thickness", mm(*m.doc, 200)), m.tol * 10);
            std::vector<ON_3dPoint> poly{q(0, 0, zb), q(0, lv, zb), q(0, lv, zb + tb + ht)};
            for (int k = n - 1; k >= 1; --k) {
                poly.push_back(q(0, k * tw, zb + tb));
                poly.push_back(q(0, k * tw, zb + tb + ht));
            }
            poly.push_back(q(0, 0, zb + tb));
            addPrism(sm, poly, along);
            top = zb + tb + ht;
        } else {  // gable
            const double h = lv / 2 * tp;
            addPrism(sm, {q(0, 0, zb), q(0, lv, zb), q(0, lv / 2, zb + h)}, along);
            top = zb + h;
        }
    }
    auto b = brepOf(sm);
    if (!b) {
        why = "it could not be made";
        return nullptr;
    }
    facts.set("base", json::Value::number(zb));
    facts.set("ridge_height", json::Value::number(top));
    facts.set("plan_area", json::Value::number(area));
    return b;
}

}  // namespace

std::unique_ptr<ON_Geometry> buildGeometry(Model& m, size_t i, std::string& why, json::Value& facts)
{
    const Data& d = m.items[i].d;
    switch (d.kind) {
    case Kind::Level: return buildLevel(m, d, facts);
    case Kind::Grid: {
        if (d.pts.size() < 2 || d.pts[0].DistanceTo(d.pts[1]) <= m.tol) {
            why = "it has no length";
            return nullptr;
        }
        facts.set("length", json::Value::number(d.pts[0].DistanceTo(d.pts[1])));
        return std::make_unique<ON_LineCurve>(d.pts[0], d.pts[1]);
    }
    case Kind::Wall: return buildWall(m, i, why, facts);
    case Kind::Door:
    case Kind::Window: return buildOpening(m, i, why, facts);
    case Kind::Room: return buildRoom(m, i, why, facts);
    case Kind::Slab: return buildSlab(m, i, why, facts);
    case Kind::Stair: return buildStair(m, i, why, facts);
    case Kind::Roof: return buildRoof(m, i, why, facts);
    case Kind::None: break;
    default: return build53(m, i, why, facts);  // batch 53
    }
    why = "not an architecture object";
    return nullptr;
}

}  // namespace dn::arch::detail
