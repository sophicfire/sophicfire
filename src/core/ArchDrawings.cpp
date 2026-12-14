// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57, card 57A (docs/commands/batch57_plan.md): plan, section and elevation line drawings made from the model
// (core/ArchDrawings.h). The cut is exact (ClippingSection's section curves); what is seen beyond it is Make2D's, kept to
// the cut's side and hidden by the cut faces; each line takes its weight from what it is and how far it lies.
#include "core/ArchDrawings.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>

#include "core/ArchDrawingsImpl.h"
#include "core/ClippingSection.h"
#include "core/Document.h"
#include "core/Hatch.h"
#include "core/Make2D.h"
#include "core/Meshing.h"
#include "core/Annotation.h"
#include "core/LayerNames.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Schedule.h"
#include "core/nodes/ModelContent.h"

namespace dn::drawings {

namespace detail {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string userText(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

double metre(const Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units()); }

std::string fmt(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

// Points along a curve, close enough at this chord (model units): a polyline's own corners, else even steps.
std::vector<ON_3dPoint> sampleCurve(const ON_Curve& c, double chord)
{
    std::vector<ON_3dPoint> out;
    ON_Polyline pl;
    if (c.IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) out.push_back(pl[i]);
        return out;
    }
    // About the curve's length (a sum of chords of a first sampling).
    double len = 0;
    {
        const ON_Interval d0 = c.Domain();
        ON_3dPoint prev = c.PointAt(d0.Min());
        for (int i = 1; i <= 32; ++i) {
            const ON_3dPoint q = c.PointAt(d0.ParameterAt(i / 32.0));
            len += q.DistanceTo(prev), prev = q;
        }
    }
    const int n = std::clamp(int(std::ceil(len / std::max(chord, 1e-9))), c.IsLinear() ? 1 : 8, 720);
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(d.ParameterAt(double(i) / n)));
    return out;
}

}  // namespace detail

using namespace detail;

// ---------------------------------------------------------------- names and pens

std::string kindName(Kind k)
{
    switch (k) {
    case Kind::Plan: return "plan";
    case Kind::Section: return "section";
    case Kind::Elevation: return "elevation";
    }
    return "plan";
}

std::optional<Kind> kindFromName(const std::string& name)
{
    const std::string n = lower(name);
    if (n == "plan") return Kind::Plan;
    if (n == "section") return Kind::Section;
    if (n == "elevation") return Kind::Elevation;
    return std::nullopt;
}

std::string kindTitle(Kind k)
{
    switch (k) {
    case Kind::Plan: return "PLAN  平面";
    case Kind::Section: return "SECTION  剖面";
    case Kind::Elevation: return "ELEVATION  立面";
    }
    return "PLAN  平面";
}

const PenStyle& penStyle(Pen p)
{
    static const ON_Color ink(0, 0, 0), grey(70, 70, 70);
    static const PenStyle pens[] = {
        {"cut", 0.5, {}, ink},
        {"near", 0.25, {}, ink},
        {"far", 0.13, {}, ink},
        {"hidden", 0.18, {1.2, 0.8}, grey},
        {"overhead", 0.18, {2.0, 1.0}, grey},
        {"ground", 0.7, {}, ink},
        {"outline", 0.35, {}, ink},
        {"glass", 0.18, {}, ink},
        {"thin", 0.13, {}, ink},
        {"grid", 0.13, {6.0, 1.0, 1.0, 1.0}, grey},
        {"mark", 0.5, {}, ink},
    };
    const int i = int(p);
    return pens[i >= 0 && i < int(sizeof pens / sizeof pens[0]) ? i : 1];
}

// ---------------------------------------------------------------- what an object is

std::string whatOf(const Object& o)
{
    if (!o.geometry) return {};
    switch (arch::kindOf(o)) {
    case arch::Kind::Level: return "level";
    case arch::Kind::Grid: return "grid";
    case arch::Kind::Wall: return "wall";
    case arch::Kind::Door: return "door";
    case arch::Kind::Window: return "window";
    case arch::Kind::Room: return "room";
    case arch::Kind::Slab: return "slab";
    case arch::Kind::Stair: return "stair";
    case arch::Kind::Roof: return "roof";
    case arch::Kind::Column: return "column";
    case arch::Kind::Beam: return "beam";
    case arch::Kind::Railing: return "railing";
    case arch::Kind::CurtainWall: return "curtain";
    case arch::Kind::None: break;
    }
    const ON_Geometry* g = o.geometry.get();
    const bool faced = ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Surface::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g);
    if (!faced) return {};
    const std::string part = userText(o, "building.part");
    if (!part.empty()) {
        if (part == "wall" || part == "partition") return "wall";
        if (part == "balcony" || part == "canopy" || part == "slab") return "slab";
        if (part == "glass" || part == "frame" || part == "roof" || part == "core" || part == "stair" || part == "site") return part;
        if (part == "floor" || part == "unit") return {};
        return "other";
    }
    bool solid = false;
    if (const auto* b = ON_Brep::Cast(g)) solid = b->IsSolid();
    else if (const auto* e = ON_Extrusion::Cast(g)) solid = e->IsSolid();
    else if (const auto* m = ON_Mesh::Cast(g)) solid = m->IsClosed();
    else if (ON_SubD::Cast(g)) solid = true;
    return solid ? "mass" : "other";
}

namespace {

bool fillsBlack(const std::string& w)
{
    return w == "wall" || w == "column" || w == "core" || w == "slab" || w == "roof" || w == "beam" || w == "frame";
}
bool thinCut(const std::string& w) { return w == "glass" || w == "curtain" || w == "window" || w == "door"; }

bool onLayers(const Document& doc, const Object& o, const std::vector<std::string>& layers)
{
    if (layers.empty()) return true;
    const std::string full = lower(layerFullName(doc, o.layer));
    for (const std::string& l : layers) {
        const std::string n = lower(l);
        if (full == n || full.rfind(n + "::", 0) == 0) return true;
    }
    return false;
}

struct Item {
    const Object* o = nullptr;
    std::string what;
    ON_BoundingBox box;
};

// The objects a drawing looks at: shown, in the model, with faces (or a door / window, drawn as symbols), on its layers.
std::vector<Item> drawnItems(const Document& doc, const View& v)
{
    std::vector<Item> out;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o) || ON_UuidIsNotNil(o.space) || o.broken) continue;
        if (!userText(o, kPlacedKey).empty() || !userText(o, "DNURBS.ClippingDrawing").empty()) continue;
        const std::string w = whatOf(o);
        if (w.empty() || w == "room" || w == "level" || w == "grid") continue;
        if (!onLayers(doc, o, v.layers)) continue;
        out.push_back({&o, w, o.geometry->BoundingBox()});
    }
    return out;
}

// The geometry Make2D can take (an extrusion as its brep, SubD as its display mesh).
std::shared_ptr<const ON_Geometry> seenForm(const Object& o)
{
    if (const auto* e = ON_Extrusion::Cast(o.geometry.get())) {
        if (std::shared_ptr<ON_Brep> b(e->BrepForm()); b) return b;
        return nullptr;
    }
    if (ON_SubD::Cast(o.geometry.get())) {
        auto m = cachedMesh(o.geometry);
        if (!m) return nullptr;
        auto mesh = std::make_shared<ON_Mesh>();
        for (const ON_3dPoint& p : m->vertices) mesh->SetVertex(mesh->VertexCount(), p);
        for (const auto& f : m->faces) mesh->SetQuad(mesh->FaceCount(), f[0], f[1], f[2], f[3]);
        return mesh;
    }
    return o.geometry;
}

ON_PlaneEquation equation(double x, double y, double z, double d)
{
    ON_PlaneEquation e;
    e.x = x, e.y = y, e.z = z, e.d = d;
    return e;
}

double boxMin(const ON_BoundingBox& b, const ON_3dPoint& o, const ON_3dVector& dir)
{
    ON_3dPoint c[8];
    b.GetCorners(c);
    double m = 1e300;
    for (const auto& p : c) m = std::min(m, (p - o) * dir);
    return m;
}
double boxMax(const ON_BoundingBox& b, const ON_3dPoint& o, const ON_3dVector& dir)
{
    ON_3dPoint c[8];
    b.GetCorners(c);
    double m = -1e300;
    for (const auto& p : c) m = std::max(m, (p - o) * dir);
    return m;
}

// Facing words or degrees (0 = south, anticlockwise) as the direction the eye looks.
std::optional<ON_3dVector> facingForward(const std::string& facing)
{
    const std::string f = lower(facing);
    double deg = 0;
    if (f.empty() || f == "south" || f == "s") deg = 0;
    else if (f == "east" || f == "e") deg = 90;
    else if (f == "north" || f == "n") deg = 180;
    else if (f == "west" || f == "w") deg = 270;
    else {
        char* end = nullptr;
        deg = std::strtod(f.c_str(), &end);
        if (end == f.c_str()) return std::nullopt;
    }
    const double a = deg * ON_PI / 180.0;
    // The side looked at faces (sin a, -cos a); the eye looks the other way.
    return ON_3dVector(-std::sin(a), std::cos(a), 0);
}

}  // namespace

// ---------------------------------------------------------------- the levels

std::vector<Level> levels(const Document& doc)
{
    std::vector<Level> out;
    for (const Object& o : doc.objects()) {
        if (arch::kindOf(o) != arch::Kind::Level) continue;
        const auto d = arch::dataOf(o);
        if (!d) continue;
        out.push_back({o.name.empty() ? std::string("Level") : o.name, d->params.num("elevation", d->pts.empty() ? 0.0 : d->pts[0].z)});
    }
    if (out.empty())
        for (const auto& f : arch::schedule::compute(doc).floors) out.push_back({f.label, f.z});
    std::stable_sort(out.begin(), out.end(), [](const Level& a, const Level& b) { return a.z < b.z; });
    return out;
}

namespace {

// The floor a plan is cut at: its height, name and the next floor up (if any). False with `why`.
bool pickFloor(const Document& doc, const View& v, const std::vector<Item>& items, double& floorZ, std::string& name,
               std::optional<double>& next, std::string& why)
{
    const auto lv = levels(doc);
    auto nextAbove = [&](double z) -> std::optional<double> {
        for (const Level& l : lv)
            if (l.z > z + 1e-6 * std::max(1.0, std::abs(z)) + doc.absoluteTolerance()) return l.z;
        return std::nullopt;
    };
    if (v.z) {
        floorZ = *v.z, name = fmt("z %g", *v.z), next = nextAbove(floorZ);
        return true;
    }
    if (v.level.empty()) {
        if (!lv.empty()) {
            floorZ = lv.front().z, name = lv.front().name, next = nextAbove(floorZ);
            return true;
        }
        double lo = 1e300;
        for (const Item& it : items) lo = std::min(lo, it.box.m_min.z);
        if (lo > 1e299) {
            why = "nothing to draw";
            return false;
        }
        floorZ = lo, name = "ground", next = std::nullopt;
        return true;
    }
    const std::string want = lower(v.level);
    for (const Level& l : lv)
        if (lower(l.name) == want) {
            floorZ = l.z, name = l.name, next = nextAbove(l.z);
            return true;
        }
    // "3F", "3": the third from the bottom.
    std::string digits = want;
    if (!digits.empty() && digits.back() == 'f') digits.pop_back();
    char* end = nullptr;
    const long n = std::strtol(digits.c_str(), &end, 10);
    if (!digits.empty() && end && *end == 0 && n >= 1 && n <= long(lv.size())) {
        const Level& l = lv[size_t(n - 1)];
        floorZ = l.z, name = l.name, next = nextAbove(l.z);
        return true;
    }
    why = "there is no floor " + v.level + " (";
    for (size_t i = 0; i < lv.size(); ++i) why += (i ? ", " : "") + lv[i].name;
    why += lv.empty() ? "no levels: give z, or make levels or floors first)" : ")";
    return false;
}

void addPolyline(Drawing& d, const std::vector<ON_3dPoint>& pts3, Pen pen, bool closedHint)
{
    if (pts3.size() < 2) return;
    Line l;
    l.pen = pen;
    for (const auto& p : pts3) l.pts.push_back(d.toDrawing(p));
    l.closed = closedHint && l.pts.size() > 2;
    if (l.closed && l.pts.front().DistanceTo(l.pts.back()) < 1e-9) l.pts.pop_back();
    d.lines.push_back(std::move(l));
}

// Make2D's lines (already in the frame: (p - origin) . right, . up) added with a pen each.
void addFlat(Drawing& d, const ON_Curve& c, double chord, Pen pen)
{
    const auto pts = sampleCurve(c, chord);
    if (pts.size() < 2) return;
    Line l;
    l.pen = pen;
    for (const auto& p : pts) l.pts.push_back(ON_2dPoint(p.x, p.y));
    d.lines.push_back(std::move(l));
}

double ringArea(const std::vector<ON_2dPoint>& r)
{
    double s = 0;
    for (size_t i = 0; i < r.size(); ++i) s += r[i].x * r[(i + 1) % r.size()].y - r[(i + 1) % r.size()].x * r[i].y;
    return s / 2;
}

// Whether every face is flat (a brep's or an extrusion's; a mesh's always is).
bool allPlanar(const ON_Geometry& g)
{
    if (ON_Mesh::Cast(&g)) return true;
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        if (e->ProfileCount() < 1) return false;
        for (int i = 0; i < e->ProfileCount(); ++i) {
            const ON_Curve* profile = e->Profile(i);
            ON_Polyline pl;
            if (!profile || !(profile->IsPolyline(&pl) >= 2 || profile->IsLinear())) return false;
        }
        return true;
    }
    const auto* b = ON_Brep::Cast(&g);
    if (!b || b->m_F.Count() == 0) return false;
    for (int i = 0; i < b->m_F.Count(); ++i)
        if (!b->m_F[i].IsPlanar()) return false;
    return true;
}

// The cut: every object the plane goes through, its section outlined (and filled by what it is). The cut faces in 3d
// (for Make2D: they hide what lies behind) go to `covers`.
void addCut(const Document& doc, Drawing& d, const std::vector<Item>& items, const ON_Plane& plane, const View& v,
            std::vector<std::vector<std::vector<ON_3dPoint>>>& covers, std::set<const Object*>& cutSet)
{
    const double tol = doc.absoluteTolerance();
    const double chord = 0.15 * d.unitsPerMm;  // 0.15 mm on paper
    for (const Item& it : items) {
        if (it.what == "door" || it.what == "window") continue;  // drawn as their symbols (plan) or seen (others)
        const double lo = boxMin(it.box, plane.origin, plane.zaxis), hi = boxMax(it.box, plane.origin, plane.zaxis);
        if (lo > tol || hi < -tol) continue;
        std::vector<std::unique_ptr<ON_Curve>> cut;
        if (allPlanar(*it.o->geometry)) {
            // Flat faces only (walls, slabs, columns, cores ...): their display mesh is exact, and its cut is kept
            // between drawings (the exact brep cut took a second an object on a 40 m building).
            if (const auto sc = cachedSection(it.o->geometry, plane))
                for (const auto& loop : sc->loops) {
                    if (loop.size() < 2) continue;
                    ON_Polyline pl;
                    for (const auto& p : loop) pl.Append(p);
                    cut.push_back(std::make_unique<ON_PolylineCurve>(pl));
                }
        } else {
            cut = exactSectionCurves(*it.o->geometry, plane, tol);
        }
        if (cut.empty()) continue;
        cutSet.insert(it.o);
        ++d.cutObjects;
        const bool fill = !thinCut(it.what) && it.what != "stair" && it.what != "railing" && it.what != "site" && v.poche != "none";
        const Pen outline = thinCut(it.what) ? Pen::Glass : (it.what == "stair" || it.what == "railing" || it.what == "site") ? Pen::Near : Pen::Cut;
        Fill f;
        f.what = "poche";
        f.color = fillsBlack(it.what) ? (v.poche == "grey" ? ON_Color(140, 140, 140) : ON_Color(0, 0, 0)) : ON_Color(208, 208, 208);
        std::vector<std::vector<ON_3dPoint>> loops;
        for (const auto& c : cut) {
            if (!c) continue;
            const auto pts = sampleCurve(*c, chord);
            const bool closed = c->IsClosed();
            addPolyline(d, pts, outline, closed);
            if (!closed) continue;
            loops.push_back(pts);
            std::vector<ON_2dPoint> ring;
            for (const auto& p : pts) ring.push_back(d.toDrawing(p));
            if (ring.size() > 2 && ring.front().DistanceTo(ring.back()) < 1e-9) ring.pop_back();
            if (ring.size() > 2 && std::abs(ringArea(ring)) > 0) f.rings.push_back(std::move(ring));
        }
        if (!loops.empty() && capsWhenCut(*it.o->geometry)) covers.push_back(std::move(loops));
        if (fill && !f.rings.empty()) d.fills.push_back(std::move(f));
    }
}

// Doors and windows of a plan's floor as their symbols: a door's leaf and swing, a window's three lines.
void addOpeningSymbols(const Document& doc, Drawing& d, const std::vector<Item>& items)
{
    for (const Item& it : items) {
        if (it.what != "door" && it.what != "window") continue;
        const auto od = arch::dataOf(*it.o);
        if (!od || od->pts.empty()) continue;
        const Object* wall = arch::byKey(doc, od->params.str("host"));
        const auto wd = wall ? arch::dataOf(*wall) : std::nullopt;
        if (!wd || wd->pts.size() < 2) continue;
        const double width = od->params.num("width", 0), height = od->params.num("height", 0);
        // The opening's point is at its foot (a window's at its sill: the sill is already in its height).
        const double foot = od->pts[0].z;
        // Only openings the cut passes through.
        if (!(foot < d.cutZ && foot + height > d.cutZ) || width <= 0) continue;
        ON_3dVector dir = wd->pts[1] - wd->pts[0];
        dir.z = 0;
        if (!dir.Unitize()) continue;
        const ON_3dVector n(-dir.y, dir.x, 0);
        const double t = wd->params.num("thickness", 0);
        const ON_3dPoint c(od->pts[0].x, od->pts[0].y, d.cutZ);
        const double h = width / 2;
        if (it.what == "window") {
            for (double s : {-0.5, 0.0, 0.5}) {
                if (s != 0.0 && t <= 0) continue;
                addPolyline(d, {c - dir * h + n * (s * t), c + dir * h + n * (s * t)}, Pen::Glass, false);
            }
            continue;
        }
        const bool right = lower(od->params.str("swing", "left")) == "right";
        const ON_3dPoint hinge = c + dir * (right ? h : -h) + n * (t / 2);
        const ON_3dPoint leafEnd = hinge + n * width;
        addPolyline(d, {hinge, leafEnd}, Pen::Near, false);
        // The swing: a quarter circle from the leaf's end to the other jamb.
        std::vector<ON_3dPoint> arc;
        const ON_3dVector toJamb = right ? -dir : dir;
        for (int i = 0; i <= 24; ++i) {
            const double a = (ON_PI / 2) * i / 24.0;
            arc.push_back(hinge + n * (width * std::cos(a)) + toJamb * (width * std::sin(a)));
        }
        addPolyline(d, arc, Pen::Far, false);
        ++d.cutObjects;
    }
}

}  // namespace

// ---------------------------------------------------------------- the frame

ON_2dPoint Drawing::toDrawing(const ON_3dPoint& p) const
{
    const ON_3dVector q = p - origin;
    return ON_2dPoint(q * right, q * up);
}
double Drawing::paperWidth() const { return box.IsValid() ? (box.m_max.x - box.m_min.x) / unitsPerMm : 0; }
double Drawing::paperHeight() const { return box.IsValid() ? (box.m_max.y - box.m_min.y) / unitsPerMm : 0; }

// ---------------------------------------------------------------- drawing

namespace {

void finishBox(Drawing& d)
{
    d.box = ON_BoundingBox();
    auto grow = [&](const ON_2dPoint& p) { d.box.Set(ON_3dPoint(p.x, p.y, 0), d.box.IsValid() ? TRUE : FALSE); };
    for (const auto& l : d.lines)
        for (const auto& p : l.pts) grow(p);
    for (const auto& f : d.fills)
        for (const auto& r : f.rings)
            for (const auto& p : r) grow(p);
    for (const auto& t : d.labels) {
        const double w = roughTextWidth(t.text) * t.height * d.unitsPerMm * (t.bold ? 1.08 : 1.0);
        const double x0 = t.align == 0 ? t.at.x : t.align == 1 ? t.at.x - w / 2 : t.at.x - w;
        const ON_2dVector a(std::cos(t.angle), std::sin(t.angle)), b(-std::sin(t.angle), std::cos(t.angle));
        const ON_2dPoint o(x0 - t.at.x, 0);
        const std::pair<double, double> corners[4] = {{0.0, -0.3}, {w, -0.3}, {0.0, 1.2}, {w, 1.2}};
        for (const auto& [u, vv] : corners) {
            const double vy = vv * t.height * d.unitsPerMm;
            grow(t.at + a * (o.x + u) + b * vy);
        }
    }
}

}  // namespace


namespace {

// The building's own box (its architecture objects and building parts), else everything's.
ON_BoundingBox buildingBox(const std::vector<Item>& items)
{
    ON_BoundingBox all, bld;
    for (const Item& it : items) {
        all.Union(it.box);
        if (it.what != "mass" && it.what != "other" && it.what != "site") bld.Union(it.box);
    }
    return bld.IsValid() ? bld : all;
}

}  // namespace

std::optional<std::array<ON_3dPoint, 2>> sectionLine(const Document& doc, const View& v)
{
    if (v.line) return v.line;
    const auto items = drawnItems(doc, v);
    const ON_BoundingBox bld = buildingBox(items);
    if (!bld.IsValid()) return std::nullopt;
    const ON_3dPoint c = bld.Center();
    const double pad = 0.08 * std::max(bld.m_max.x - bld.m_min.x, bld.m_max.y - bld.m_min.y);
    const bool alongY = lower(v.axis) == "y";
    // Through the middle, but not along a wall: a cut in a wall's own plane fills the whole wall black. Moved off by
    // half metres (up to a quarter of the building) until no wall running with the cut is within 0.3 m of it.
    auto place = [&]() {
        const int ax = alongY ? 0 : 1;  // the coordinate the cut is at
        const double mid = alongY ? c.x : c.y, span = alongY ? bld.m_max.x - bld.m_min.x : bld.m_max.y - bld.m_min.y;
        const double M = metre(doc), clear = 0.3 * M;
        // One object can hold many walls (a floor's partitions as one brep): its box spans both ways, so its flat faces
        // facing across the cut are looked at too; a face at least a metre long within `clear` of the cut is in the way.
        const int runAx = 1 - ax;
        std::vector<std::pair<double, double>> faces;  // [lo, hi] along ax of faces facing across the cut
        for (const Item& it : items) {
            if (it.what != "wall" && it.what != "core") continue;
            const auto g = seenForm(*it.o);
            const auto* b = ON_Brep::Cast(g.get());
            if (!b) continue;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_BrepFace& f = b->m_F[fi];
                ON_Plane pl;
                if (!f.IsPlanar(&pl, 1e-6 * M + doc.absoluteTolerance())) continue;
                if (std::abs(pl.zaxis[ax]) < 0.99) continue;
                const ON_BoundingBox fb = f.BoundingBox();
                if (fb.m_max[runAx] - fb.m_min[runAx] < M) continue;
                faces.push_back({fb.m_min[ax], fb.m_max[ax]});
            }
        }
        auto free = [&](double at) {
            for (const Item& it : items) {
                if (it.what != "wall" && it.what != "core") continue;
                const double lo = it.box.m_min[ax], hi = it.box.m_max[ax];
                const double run = alongY ? it.box.m_max.y - it.box.m_min.y : it.box.m_max.x - it.box.m_min.x;
                if (hi - lo < run && at > lo - clear && at < hi + clear) return false;
            }
            for (const auto& [lo, hi] : faces)
                if (at > lo - clear && at < hi + clear) return false;
            return true;
        };
        for (double off = 0; off <= 0.25 * span; off += 0.5 * M) {
            if (free(mid + off)) return mid + off;
            if (off > 0 && free(mid - off)) return mid - off;
        }
        return mid;
    };
    if (alongY) {
        const double x = v.at ? *v.at : place();
        return std::array<ON_3dPoint, 2>{ON_3dPoint(x, bld.m_max.y + pad, 0), ON_3dPoint(x, bld.m_min.y - pad, 0)};
    }
    const double y = v.at ? *v.at : place();
    return std::array<ON_3dPoint, 2>{ON_3dPoint(bld.m_min.x - pad, y, 0), ON_3dPoint(bld.m_max.x + pad, y, 0)};
}

Drawing draw(const Document& doc, const View& v, const std::vector<View>* set)
{
    const auto t0 = std::chrono::steady_clock::now();
    Drawing d;
    d.view = v;
    const double M = metre(doc);
    d.unitsPerMm = std::max(1, v.scale) * M / 1000.0;
    const double tol = doc.absoluteTolerance();
    const double chord = 0.15 * d.unitsPerMm;
    const auto items = drawnItems(doc, v);
    if (items.empty()) {
        d.notes.push_back("nothing shown to draw" + std::string(v.layers.empty() ? "" : " on its layers"));
        return d;
    }
    ON_BoundingBox all;
    for (const Item& it : items) all.Union(it.box);
    const auto lv = levels(doc);
    d.groundZ = !lv.empty() ? lv.front().z : all.m_min.z;

    Make2DOptions mo;
    mo.tangents = false;
    mo.hidden = v.hidden;
    mo.kinds = true;
    mo.meshOutlines = true;
    std::vector<std::vector<std::vector<ON_3dPoint>>> covers;
    std::set<const Object*> cutSet;
    // What Make2D looks at, with its item's index.
    std::vector<std::shared_ptr<const ON_Geometry>> seen;
    std::vector<int> seenItem;
    auto look = [&](auto keepIt) {
        for (size_t i = 0; i < items.size(); ++i) {
            if (!keepIt(items[i])) continue;
            if (auto g = seenForm(*items[i].o)) seen.push_back(g), seenItem.push_back(int(i));
        }
    };

    if (v.kind == Kind::Plan) {
        std::optional<double> next;
        std::string why;
        if (!pickFloor(doc, v, items, d.floorZ, d.levelName, next, why)) {
            d.notes.push_back(why);
            return d;
        }
        d.cutZ = d.floorZ + v.cut * M;
        d.origin = ON_3dPoint(0, 0, d.cutZ);
        d.right = ON_3dVector::XAxis, d.up = ON_3dVector::YAxis, d.forward = -ON_3dVector::ZAxis;
        const ON_Plane plane(d.origin, d.right, d.up);
        addCut(doc, d, items, plane, v, covers, cutSet);
        addOpeningSymbols(doc, d, items);
        // Seen below the cut, down to the floor.
        const double low = d.floorZ - 0.05 * M;
        look([&](const Item& it) { return it.what != "door" && it.what != "window" && it.box.m_min.z < d.cutZ - tol && it.box.m_max.z > low; });
        mo.keep = {equation(0, 0, 1, -d.cutZ), equation(0, 0, -1, low)};
        d.numbers.push_back(d.levelName + " (" + fmt("%.3f", d.floorZ / M) + " m)");
    } else if (v.kind == Kind::Section) {
        const auto ab = sectionLine(doc, v);
        if (!ab) {
            d.notes.push_back("nothing to cut");
            return d;
        }
        const ON_3dPoint a = (*ab)[0], b = (*ab)[1];
        ON_3dVector dir = b - a;
        dir.z = 0;
        if (!dir.Unitize()) {
            d.notes.push_back("the cut line has no length");
            return d;
        }
        d.origin = ON_3dPoint(a.x, a.y, 0);
        d.right = dir, d.up = ON_3dVector::ZAxis, d.forward = ON_3dVector(-dir.y, dir.x, 0);
        const ON_Plane plane(d.origin, d.right, d.up);
        addCut(doc, d, items, plane, v, covers, cutSet);
        look([&](const Item& it) { return boxMax(it.box, d.origin, d.forward) > tol && (v.depth <= 0 || boxMin(it.box, d.origin, d.forward) < v.depth); });
        const ON_3dVector f = d.forward;
        mo.keep = {equation(-f.x, -f.y, -f.z, f * ON_3dVector(d.origin))};
        if (v.depth > 0) mo.keep.push_back(equation(f.x, f.y, f.z, -(f * ON_3dVector(d.origin)) - v.depth));
    } else {
        const auto fwd = facingForward(v.facing);
        if (!fwd) {
            d.notes.push_back("facing is south, north, east, west or degrees, not " + v.facing);
            return d;
        }
        d.forward = *fwd, d.up = ON_3dVector::ZAxis, d.right = ON_CrossProduct(d.forward, d.up);
        d.right.Unitize();
        d.origin = ON_3dPoint(0, 0, 0);
        const double front = boxMin(all, d.origin, d.forward);
        look([&](const Item& it) { return v.depth <= 0 || boxMin(it.box, d.origin, d.forward) < front + v.depth; });
        // Nothing below the ground.
        mo.keep = {equation(0, 0, -1, d.groundZ - tol)};
        if (v.depth > 0) mo.keep.push_back(equation(d.forward.x, d.forward.y, d.forward.z, -front - v.depth));
    }

    // What is seen.
    Make2DView view;
    view.name = kindName(v.kind);
    view.perspective = false;
    view.eye = d.origin;
    view.right = d.right, view.up = d.up, view.forward = d.forward;
    mo.covers = covers;
    if (!seen.empty()) {
        Make2DResult r = make2D(seen, view, mo, tol);
        // Near or far: how far the object lies behind the cut (section), behind the building's front (elevation), or
        // whether it stands above the floor (plan).
        double front = 1e300, back = -1e300;
        for (int i : seenItem) {
            front = std::min(front, boxMin(items[size_t(i)].box, d.origin, d.forward));
            back = std::max(back, boxMax(items[size_t(i)].box, d.origin, d.forward));
        }
        const double range = std::max(0.0, back - front);
        for (size_t k = 0; k < r.visible.size(); ++k) {
            if (!r.visible[k]) continue;
            const int src = k < r.visibleSource.size() ? r.visibleSource[k] : -1;
            const Item* it = src >= 0 && src < int(seenItem.size()) ? &items[size_t(seenItem[size_t(src)])] : nullptr;
            Pen pen = Pen::Near;
            if (it) {
                const double dist = boxMin(it->box, d.origin, d.forward);
                if (v.kind == Kind::Plan) pen = it->box.m_max.z <= d.floorZ + 0.1 * M ? Pen::Far : Pen::Near;
                else if (v.kind == Kind::Section) pen = std::max(0.0, dist) <= std::max(3.0 * M, 0.25 * range) ? Pen::Near : Pen::Far;
                else pen = dist - front <= std::max(1.5 * M, 0.15 * range) ? Pen::Near : Pen::Far;
                if (it->what == "glass" || it->what == "window" || it->what == "curtain") pen = Pen::Far;
            }
            if (v.kind == Kind::Elevation && k < r.visibleOuter.size() && r.visibleOuter[k]) pen = Pen::Outline;
            addFlat(d, *r.visible[k], chord, pen);
        }
        for (const auto& c : r.hidden)
            if (c) addFlat(d, *c, chord, Pen::Hidden);
        std::set<int> used;
        for (int s : r.visibleSource) used.insert(s);
        d.seenObjects = int(used.size());
    }
    // A plan's overhead: what lies between the cut and the next floor, seen from below as dashes.
    if (v.kind == Kind::Plan && v.overhead) {
        std::optional<double> next;
        double fz = 0;
        std::string nm, why;
        if (pickFloor(doc, v, items, fz, nm, next, why)) {
            const double top = next ? *next - 0.3 * M : d.cutZ + 3.0 * M;
            std::vector<std::shared_ptr<const ON_Geometry>> up;
            for (const Item& it : items)
                if (it.box.m_max.z > d.cutZ + tol && it.box.m_min.z < top && it.what != "door" && it.what != "window")
                    if (auto g = seenForm(*it.o)) up.push_back(g);
            if (!up.empty() && top > d.cutZ) {
                Make2DOptions ou;
                ou.tangents = false;
                ou.keep = {equation(0, 0, -1, d.cutZ), equation(0, 0, 1, -top)};
                Make2DView below = view;
                below.forward = ON_3dVector::ZAxis;
                below.up = ON_3dVector::YAxis;
                below.right = -ON_3dVector::XAxis;  // seen from below: x runs the other way; mirrored back below
                Make2DResult r = make2D(up, below, ou, tol);
                for (auto& c : r.visible) {
                    if (!c) continue;
                    const auto pts = sampleCurve(*c, chord);
                    Line l;
                    l.pen = Pen::Overhead;
                    for (const auto& p : pts) l.pts.push_back(ON_2dPoint(-p.x, p.y));
                    if (l.pts.size() > 1) d.lines.push_back(std::move(l));
                }
            }
        }
    }
    // The ground under a section or an elevation: a heavy line, and under a section the earth hatched.
    if (v.kind != Kind::Plan) {
        double x0 = 1e300, x1 = -1e300;
        for (const auto& l : d.lines)
            for (const auto& p : l.pts) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
        for (const auto& f : d.fills)
            for (const auto& r : f.rings)
                for (const auto& p : r) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
        if (x1 > x0) {
            const double pad = std::max(8.0 * d.unitsPerMm, 0.06 * (x1 - x0));
            x0 -= pad, x1 += pad;
            const double gz = d.groundZ - d.origin.z;
            d.lines.push_back({{ON_2dPoint(x0, gz), ON_2dPoint(x1, gz)}, false, Pen::Ground});
            if (v.kind == Kind::Section) {
                const double depth = 2.5 * d.unitsPerMm, step = 1.4 * d.unitsPerMm;
                for (double x = x0 + step; x < x1 + depth; x += step) {
                    // A 45 degree hatch line from the ground line down to the band's foot, clipped to the band.
                    double xa = x, xb = x - depth;
                    double ya = gz, yb = gz - depth;
                    if (xa > x1) ya -= xa - x1, xa = x1;
                    if (xb < x0) yb += x0 - xb, xb = x0;
                    if (ya - yb > 1e-9) d.lines.push_back({{ON_2dPoint(xa, ya), ON_2dPoint(xb, yb)}, false, Pen::Thin});
                }
            }
        }
    }
    if (d.lines.empty() && d.fills.empty()) {
        d.notes.push_back(v.kind == Kind::Plan ? "the cut at " + fmt("%.2f", d.cutZ / M) + " m meets nothing and nothing is seen below it" : "nothing is seen");
        finishBox(d);
        return d;
    }
    d.numbers.push_back("cut " + std::to_string(d.cutObjects) + " objects, seen " + std::to_string(d.seenObjects));
    annotate(doc, d, set);
    finishBox(d);
    d.ok = true;
    d.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return d;
}

// ---------------------------------------------------------------- JSON

json::Value viewJson(const View& v)
{
    using json::Value;
    Value o = Value::object();
    o.set("name", Value::string(v.name));
    o.set("kind", Value::string(kindName(v.kind)));
    if (v.kind == Kind::Plan) {
        if (!v.level.empty()) o.set("level", Value::string(v.level));
        if (v.z) o.set("z", Value::number(*v.z));
        o.set("cut", Value::number(v.cut));
        if (v.overhead) o.set("overhead", Value::boolean(true));
    }
    if (v.kind == Kind::Section) {
        if (v.line) {
            Value l = Value::array();
            for (const auto& p : *v.line) l.push(Value::array({Value::number(p.x), Value::number(p.y)}));
            o.set("line", l);
        } else {
            o.set("axis", Value::string(v.axis));
            if (v.at) o.set("at", Value::number(*v.at));
        }
    }
    if (v.kind == Kind::Elevation) o.set("facing", Value::string(v.facing));
    if (v.kind != Kind::Plan && v.depth > 0) o.set("depth", Value::number(v.depth));
    o.set("scale", Value::number(v.scale));
    if (!v.layers.empty()) {
        Value l = Value::array();
        for (const auto& s : v.layers) l.push(Value::string(s));
        o.set("layers", l);
    }
    if (v.hidden) o.set("hidden", Value::boolean(true));
    if (v.poche != "black") o.set("poche", Value::string(v.poche));
    if (!v.title.empty()) o.set("title", Value::string(v.title));
    if (v.number) o.set("number", Value::number(v.number));
    const Annotate def;
    if (!(v.annotate == def)) {
        Value a = Value::object();
        a.set("grids", Value::boolean(v.annotate.grids));
        a.set("dims", Value::boolean(v.annotate.dims));
        a.set("levels", Value::boolean(v.annotate.levels));
        a.set("rooms", Value::boolean(v.annotate.rooms));
        a.set("marks", Value::boolean(v.annotate.marks));
        a.set("north", Value::boolean(v.annotate.north));
        a.set("title", Value::boolean(v.annotate.title));
        o.set("annotate", a);
    }
    return o;
}

namespace {

bool bad(std::string* why, const std::string& w)
{
    if (why) *why = w;
    return false;
}

std::optional<ON_3dPoint> point(const json::Value& v)
{
    if (!v.isArray() || v.items.size() < 2 || !v.items[0].isNumber() || !v.items[1].isNumber()) return std::nullopt;
    return ON_3dPoint(v.items[0].n, v.items[1].n, v.items.size() > 2 && v.items[2].isNumber() ? v.items[2].n : 0.0);
}

}  // namespace

bool parseView(const json::Value& v, View& out, std::string* why)
{
    if (!v.isObject()) return bad(why, "a view is an object {name, kind, ...}");
    View r = out;
    for (const auto& [k, x] : v.fields) {
        if (k == "name") {
            if (!x.isString()) return bad(why, "name is text");
            r.name = x.s;
        } else if (k == "kind") {
            const auto kk = x.isString() ? kindFromName(x.s) : std::nullopt;
            if (!kk) return bad(why, "kind is plan, section or elevation");
            r.kind = *kk;
        } else if (k == "level") {
            if (x.isNumber()) r.level = fmt("%g", x.n);
            else if (x.isString()) r.level = x.s;
            else return bad(why, "level is a floor's name (\"1F\", a level's name) or its number");
        } else if (k == "z") {
            if (x.isNull()) r.z.reset();
            else if (x.isNumber()) r.z = x.n;
            else return bad(why, "z is a number (model units)");
        } else if (k == "cut") {
            if (!x.isNumber() || x.n <= 0) return bad(why, "cut is a height in metres above the floor (> 0)");
            r.cut = x.n;
        } else if (k == "line") {
            if (x.isNull()) {
                r.line.reset();
                continue;
            }
            if (!x.isArray() || x.items.size() != 2) return bad(why, "line is [[x, y], [x, y]] (model units; it looks to the left of the first to the second)");
            const auto a = point(x.items[0]), b = point(x.items[1]);
            if (!a || !b) return bad(why, "line is [[x, y], [x, y]]");
            r.line = std::array<ON_3dPoint, 2>{*a, *b};
        } else if (k == "axis") {
            const std::string s = x.isString() ? lower(x.s) : std::string();
            if (s != "x" && s != "y") return bad(why, "axis is x (along x, looking north) or y (along y, looking east)");
            r.axis = s;
        } else if (k == "at") {
            if (x.isNull()) r.at.reset();
            else if (x.isNumber()) r.at = x.n;
            else return bad(why, "at is a number (model units across the axis)");
        } else if (k == "facing") {
            const std::string s = x.isNumber() ? fmt("%g", x.n) : x.isString() ? x.s : std::string();
            if (s.empty() || !facingForward(s)) return bad(why, "facing is south, north, east, west or degrees (0 = south, anticlockwise)");
            r.facing = lower(s);
        } else if (k == "depth") {
            if (!x.isNumber() || x.n < 0) return bad(why, "depth is a number >= 0 (model units; 0: all)");
            r.depth = x.n;
        } else if (k == "scale") {
            double n = 0;
            if (x.isNumber()) n = x.n;
            else if (x.isString()) {
                std::string s = x.s;
                if (const size_t c = s.find(':'); c != std::string::npos) s = s.substr(c + 1);
                n = std::strtod(s.c_str(), nullptr);
            }
            if (!(n >= 1 && n <= 100000)) return bad(why, "scale is 1:n as n (100) or \"1:100\"");
            r.scale = int(std::lround(n));
        } else if (k == "layers") {
            if (!x.isArray()) return bad(why, "layers is a list of layer names");
            r.layers.clear();
            for (const auto& s : x.items) {
                if (!s.isString()) return bad(why, "layers is a list of layer names");
                r.layers.push_back(s.s);
            }
        } else if (k == "hidden") {
            if (!x.isBool()) return bad(why, "hidden is true or false");
            r.hidden = x.b;
        } else if (k == "overhead") {
            if (!x.isBool()) return bad(why, "overhead is true or false");
            r.overhead = x.b;
        } else if (k == "poche") {
            const std::string s = x.isString() ? lower(x.s) : std::string();
            if (s != "black" && s != "grey" && s != "gray" && s != "none") return bad(why, "poche is black, grey or none");
            r.poche = s == "gray" ? "grey" : s;
        } else if (k == "title") {
            if (!x.isString()) return bad(why, "title is text");
            r.title = x.s;
        } else if (k == "number") {
            if (!x.isNumber()) return bad(why, "number is a number");
            r.number = int(x.n);
        } else if (k == "annotate") {
            if (x.isBool()) {
                const bool on = x.b;
                r.annotate = {on, on, on, on, on, on, on};
                continue;
            }
            if (!x.isObject()) return bad(why, "annotate is true, false or {grids, dims, levels, rooms, marks, north, title}");
            for (const auto& [ak, av] : x.fields) {
                if (!av.isBool()) return bad(why, "annotate." + ak + " is true or false");
                if (ak == "grids") r.annotate.grids = av.b;
                else if (ak == "dims") r.annotate.dims = av.b;
                else if (ak == "levels") r.annotate.levels = av.b;
                else if (ak == "rooms") r.annotate.rooms = av.b;
                else if (ak == "marks") r.annotate.marks = av.b;
                else if (ak == "north") r.annotate.north = av.b;
                else if (ak == "title") r.annotate.title = av.b;
                else return bad(why, "annotate." + ak + ": no such key (grids, dims, levels, rooms, marks, north, title)");
            }
        } else if (k == "about") {
            // a listing's description: ignored
        } else {
            return bad(why, k + ": no such key (name, kind, level, z, cut, line, axis, at, facing, depth, scale, layers, hidden, overhead, poche, title, number, annotate)");
        }
    }
    out = r;
    return true;
}

std::string describe(const View& v)
{
    std::string s = v.name + " (" + kindName(v.kind);
    if (v.kind == Kind::Plan) s += (v.level.empty() ? (v.z ? fmt(", z %g", *v.z) : std::string(", lowest floor")) : ", " + v.level) + fmt(", cut %.1f m", v.cut);
    if (v.kind == Kind::Section) s += v.line ? std::string(", cut line") : ", along " + v.axis + (v.at ? fmt(" at %g", *v.at) : std::string());
    if (v.kind == Kind::Elevation) s += ", " + v.facing;
    s += ", 1:" + std::to_string(v.scale);
    if (!v.layers.empty()) {
        s += ", layers ";
        for (size_t i = 0; i < v.layers.size(); ++i) s += (i ? "/" : "") + v.layers[i];
    }
    return s + ")";
}

// ---------------------------------------------------------------- placing into the model

ON_3dVector defaultPlace(const Document& doc, const Drawing& d)
{
    ON_BoundingBox all;
    for (const Object& o : doc.objects())
        if (o.geometry && doc.isVisible(o) && ON_UuidIsNil(o.space) && userText(o, kPlacedKey).empty()) all.Union(o.geometry->BoundingBox());
    if (!all.IsValid() || !d.box.IsValid()) return ON_3dVector::ZeroVector;
    const double gap = 0.15 * all.Diagonal().Length();
    return ON_3dVector(all.m_max.x + gap - d.box.m_min.x, all.m_min.y - d.box.m_min.y, 0);
}

std::vector<std::uint64_t> place(Document& doc, const Drawing& d, const ON_3dVector& offset)
{
    std::vector<std::uint64_t> made;
    // What was placed of it before.
    std::vector<ObjectId> old;
    for (const Object& o : doc.objects())
        if (ON_UuidIsNil(o.space) && userText(o, kPlacedKey) == d.view.name) old.push_back(o.id);
    for (ObjectId id : old) doc.remove(id);
    const int layer = nodes::model::ensureLayer(doc, "Drawings::" + d.view.name);
    auto P = [&](const ON_2dPoint& p) { return ON_3dPoint(p.x + offset.x, p.y + offset.y, offset.z); };
    auto tag = [&](ObjectId id) {
        if (!id) return;
        doc.setObjectUserStrings(id, {{kPlacedKey, d.view.name}});
        made.push_back(id);
    };
    for (const Fill& f : d.fills) {
        std::vector<std::unique_ptr<ON_Curve>> rings;
        std::vector<const ON_Curve*> list;
        for (const auto& r : f.rings) {
            ON_Polyline pl;
            for (const auto& p : r) pl.Append(P(p));
            if (pl.Count() < 3) continue;
            pl.Append(pl[0]);
            rings.push_back(std::make_unique<ON_PolylineCurve>(pl));
            list.push_back(rings.back().get());
        }
        for (auto& h : makeHatches(list, ON_xy_plane, 0, 0, 1, doc.absoluteTolerance())) {
            const ObjectId id = doc.add(*h, layer);
            if (id) doc.setObjectColor(id, f.color);
            tag(id);
        }
    }
    for (const Line& l : d.lines) {
        ON_Polyline pl;
        for (const auto& p : l.pts) pl.Append(P(p));
        if (l.closed && pl.Count() > 2) pl.Append(pl[0]);
        if (pl.Count() < 2) continue;
        const ON_PolylineCurve c(pl);
        const ObjectId id = doc.add(c, layer);
        if (!id) continue;
        const PenStyle& s = penStyle(l.pen);
        doc.setObjectPrintWidth(id, s.width);
        if (!s.dash.empty() || s.color != ON_Color(0, 0, 0)) doc.setObjectColor(id, ON_Color(128, 128, 128));
        else doc.setObjectColor(id, ON_Color(0, 0, 0));
        tag(id);
    }
    for (const Label& t : d.labels) {
        const double h = t.height * d.unitsPerMm;
        const double w = roughTextWidth(t.text) * h;
        const ON_3dVector a(std::cos(t.angle), std::sin(t.angle), 0), b(-std::sin(t.angle), std::cos(t.angle), 0);
        const ON_3dPoint at = P(t.at) - a * (t.align == 1 ? w / 2 : t.align == 2 ? w : 0.0);
        auto text = makeText(t.text, ON_Plane(at, a, b), h);
        if (!text) continue;
        const ObjectId id = doc.add(*text, layer);
        if (id) doc.setObjectColor(id, ON_Color(0, 0, 0));
        tag(id);
    }
    return made;
}

}  // namespace dn::drawings
