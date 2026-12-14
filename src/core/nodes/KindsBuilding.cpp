// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45C (docs/commands/procedural_architecture.md, 45C): the Building Rules node (arch.building) in the node library's
// Architecture category. It reads masses (closed solids: 45B's Masses, or hand-made) or closed footprint curves (45B's
// Footprints, holes marked hole=1) and gives each building's parts as solids per storey, on their own outputs, layers
// and groups: slabs, walls, glass, frames, balconies, canopies, roof (with parapets), cores and the storey volumes
// (Floors, set aside: programme stacks and floor areas). The geometry is core/arch/BuildingRules.h.
//
// Attributes: every piece carries building, storey, part, function and kind, and a group named after its part; faces
// carry orientation (degrees from north), facing (N, NE ...), facade and bay. The mass's own attributes steer it:
// function, storeys, window, roof (whole), and per face window, window_ratio, balcony (Element Code sets them, e.g. from
// the sun hours on each face).
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <map>
#include <memory>

#include "core/Contour.h"
#include "core/CountLimit.h"
#include "core/Diagram.h"
#include "core/DiagramMaterials.h"
#include "core/Document.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/BuildingForm.h"  // card 59C
#include "core/arch/BuildingRules.h"
#include "core/arch/BuildingShape.h"  // card 65F
#include "core/arch/ComponentBuild.h"
#include "core/arch/MassRoles.h"  // card 74C1
#include "core/arch/RepeatUnit.h"  // card 74C3
#include "core/Terrain.h"          // card 74C3: follow terrain
#include "core/arch/Placement.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/InputSections.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/StyleInput.h"  // card 49A

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace at = dn::nodes::attr;
namespace bld = dn::arch::building;
using bld::Pt;
using bld::Region;
using bld::Ring;

constexpr const char* kCat = "Architecture";

[[maybe_unused]] const char* const kBuildingWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Building Rules"), QT_TRANSLATE_NOOP("DNURBS", "Masses"), QT_TRANSLATE_NOOP("DNURBS", "Function"),
    QT_TRANSLATE_NOOP("DNURBS", "Storeys"), QT_TRANSLATE_NOOP("DNURBS", "Ground Height"), QT_TRANSLATE_NOOP("DNURBS", "Typical Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Top Height"), QT_TRANSLATE_NOOP("DNURBS", "Slab"), QT_TRANSLATE_NOOP("DNURBS", "Core Share"),
    QT_TRANSLATE_NOOP("DNURBS", "Core Spacing"), QT_TRANSLATE_NOOP("DNURBS", "Bay Width"), QT_TRANSLATE_NOOP("DNURBS", "Window Ratio"),
    QT_TRANSLATE_NOOP("DNURBS", "Window"), QT_TRANSLATE_NOOP("DNURBS", "Sill"), QT_TRANSLATE_NOOP("DNURBS", "Wall"),
    QT_TRANSLATE_NOOP("DNURBS", "Balconies"), QT_TRANSLATE_NOOP("DNURBS", "Balcony Depth"), QT_TRANSLATE_NOOP("DNURBS", "Canopy Depth"),
    QT_TRANSLATE_NOOP("DNURBS", "Setback Above"), QT_TRANSLATE_NOOP("DNURBS", "Setback Depth"), QT_TRANSLATE_NOOP("DNURBS", "Setback Sides"),
    QT_TRANSLATE_NOOP("DNURBS", "Roof"), QT_TRANSLATE_NOOP("DNURBS", "Parapet"), QT_TRANSLATE_NOOP("DNURBS", "Pitch"),
    QT_TRANSLATE_NOOP("DNURBS", "Slabs"), QT_TRANSLATE_NOOP("DNURBS", "Walls"), QT_TRANSLATE_NOOP("DNURBS", "Glass"),
    QT_TRANSLATE_NOOP("DNURBS", "Frames"), QT_TRANSLATE_NOOP("DNURBS", "Canopies"), QT_TRANSLATE_NOOP("DNURBS", "Cores"),
    QT_TRANSLATE_NOOP("DNURBS", "Floors"), QT_TRANSLATE_NOOP("DNURBS", "Buildings"), QT_TRANSLATE_NOOP("DNURBS", "Heights"),
    QT_TRANSLATE_NOOP("DNURBS", "Metre"), QT_TRANSLATE_NOOP("DNURBS", "Detail"),
    // 46E
    QT_TRANSLATE_NOOP("DNURBS", "Unit Plans"), QT_TRANSLATE_NOOP("DNURBS", "Flat Area"), QT_TRANSLATE_NOOP("DNURBS", "Corridor"),
    QT_TRANSLATE_NOOP("DNURBS", "Access"), QT_TRANSLATE_NOOP("DNURBS", "Partitions"), QT_TRANSLATE_NOOP("DNURBS", "Stairs"), QT_TRANSLATE_NOOP("DNURBS", "Flats"),
    // 50C
    QT_TRANSLATE_NOOP("DNURBS", "Windows As"), QT_TRANSLATE_NOOP("DNURBS", "Windows"),
    // 59C
    QT_TRANSLATE_NOOP("DNURBS", "Panels"), QT_TRANSLATE_NOOP("DNURBS", "Ramp"), QT_TRANSLATE_NOOP("DNURBS", "Ramp Toward"),
    QT_TRANSLATE_NOOP("DNURBS", "On a free mass"),
};

double metresIn(const EvalContext& ctx)
{
    return ctx.model ? ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.model->units()) : 1.0;
}

double approxLength(const ON_Curve& c)
{
    const ON_Interval d = c.Domain();
    double l = 0;
    ON_3dPoint prev = c.PointAt(d.Min());
    for (int i = 1; i <= 64; ++i) {
        const ON_3dPoint q = c.PointAt(d.ParameterAt(i / 64.0));
        l += q.DistanceTo(prev);
        prev = q;
    }
    return l;
}

// A closed curve's points (polylines as they are, other curves divided finely enough for facades).
bool curvePoints(const ON_Curve& c, std::vector<ON_3dPoint>& out, double unit)
{
    out.clear();
    ON_SimpleArray<ON_3dPoint> poly;
    if (c.IsPolyline(&poly) >= 3) {
        for (int i = 0; i < poly.Count(); ++i) out.push_back(poly[i]);
    } else {
        const double length = approxLength(c);
        const int n = std::clamp(int(std::ceil(length / (3.4 * unit))), 12, 720);
        const ON_Interval d = c.Domain();
        for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(d.ParameterAt(double(i) / n)));
    }
    if (out.size() > 1 && out.front().DistanceTo(out.back()) < 1e-9 * std::max(1.0, out.front().DistanceTo(ON_3dPoint::Origin))) out.pop_back();
    return out.size() >= 3;
}

Ring ringOf(const std::vector<ON_3dPoint>& p)
{
    Ring r;
    for (const auto& q : p) r.push_back(Pt(q.x, q.y));
    return r;
}

// Closed rings into regions: each ring inside an odd number of others is a hole of the smallest one holding it.
std::vector<Region> regionsOf(std::vector<Ring> rings)
{
    std::vector<Region> out;
    std::vector<int> depth(rings.size(), 0), parent(rings.size(), -1);
    for (size_t i = 0; i < rings.size(); ++i)
        for (size_t j = 0; j < rings.size(); ++j) {
            if (i == j || rings[i].empty()) continue;
            if (dn::urban::inRing(rings[j], rings[i][0]) && std::fabs(dn::urban::signedArea(rings[j])) > std::fabs(dn::urban::signedArea(rings[i]))) {
                ++depth[i];
                if (parent[i] < 0 || std::fabs(dn::urban::signedArea(rings[j])) < std::fabs(dn::urban::signedArea(rings[size_t(parent[i])]))) parent[i] = int(j);
            }
        }
    std::map<size_t, size_t> regionOf;
    for (size_t i = 0; i < rings.size(); ++i)
        if (depth[i] % 2 == 0) {
            if (dn::urban::signedArea(rings[i]) < 0) std::reverse(rings[i].begin(), rings[i].end());
            regionOf[i] = out.size();
            out.push_back(Region{rings[i], {}});
        }
    for (size_t i = 0; i < rings.size(); ++i)
        if (depth[i] % 2 == 1 && parent[i] >= 0) {
            const auto it = regionOf.find(size_t(parent[i]));
            if (it == regionOf.end()) continue;
            if (dn::urban::signedArea(rings[i]) > 0) std::reverse(rings[i].begin(), rings[i].end());
            out[it->second].holes.push_back(rings[i]);
        }
    return out;
}

// A loop of a brep face as points.
std::vector<ON_3dPoint> loopPoints(const ON_Brep& b, const ON_BrepLoop& loop, double unit)
{
    std::vector<ON_3dPoint> pts;
    for (int t = 0; t < loop.TrimCount(); ++t) {
        const ON_BrepTrim* trim = loop.Trim(t);
        if (!trim || trim->m_ei < 0) continue;
        const ON_BrepEdge& e = b.m_E[trim->m_ei];
        const ON_Curve* c = e.EdgeCurveOf();
        if (!c) continue;
        const bool rev = trim->m_bRev3d;
        ON_Interval d = e.Domain();
        if (c->IsLinear()) {
            pts.push_back(rev ? e.PointAtEnd() : e.PointAtStart());
            continue;
        }
        const double l = approxLength(e);
        const int n = std::clamp(int(std::ceil(l / (3.4 * unit))), 2, 200);
        for (int i = 0; i < n; ++i) {
            const double s = double(i) / n;
            pts.push_back(e.PointAt(d.ParameterAt(rev ? 1 - s : s)));
        }
    }
    return pts;
}

std::string textAttr(const at::AttrPtr& a, const char* name)
{
    if (!a) return {};
    const at::Column* c = a->find(name);
    if (!c || c->domain != at::Domain::Detail || c->size() != 1) return {};
    if (c->type == at::AType::Text) return c->txt[0];
    return {};
}

double numAttr(const at::AttrPtr& a, const char* name, double fallback)
{
    if (!a) return fallback;
    const at::Column* c = a->find(name);
    if (!c || c->domain != at::Domain::Detail || c->size() != 1) return fallback;
    return c->numberAt(0);
}

// Card 74K: the programme's storey heights (metres) and window ratio said on the mass as a whole (intent op=design tags
// them: ground_height, storey_height, window_ratio); a per-face window_ratio stays a facade hint.
void programmeAttrs(const at::AttrPtr& attrs, bld::Input& in)
{
    in.groundHeight = std::max(0.0, numAttr(attrs, "ground_height", 0));
    in.storeyHeight = std::max(0.0, numAttr(attrs, "storey_height", 0));
    in.windowRatio = std::max(0.0, numAttr(attrs, "window_ratio", 0));
}

// One building's input from a mass (a closed brep).
bool massInput(const ON_Brep& b, const at::AttrPtr& attrs, double unit, double tol, bld::Input& in, bool& isPrism, std::string& why)
{
    // Card 45G: the box of the edges (points along each). A Boolean's faces keep their cutter's untrimmed surfaces, whose
    // box (loose and "tight" alike) reached below the foot: a courtyard cut by a taller box had "no plan at its foot".
    ON_BoundingBox box;
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        const ON_Interval d = e.Domain();
        for (int k = 0; k <= 8; ++k) box.Set(e.PointAt(d.ParameterAt(k / 8.0)), box.IsValid());
    }
    if (!box.IsValid()) box = b.BoundingBox();
    if (!box.IsValid()) return why = "an empty solid", false;
    const double zmin = box.m_min.z, zmax = box.m_max.z, ztol = std::max(tol * 10, 1e-6 * std::max(1.0, box.Diagonal().Length()));
    // A straight extrusion: every face level (at the foot or the top) or upright, judged from its normals at a few
    // points (an extruded side is a sum surface, which does not call itself planar).
    bool prism = true;
    std::vector<int> bottoms;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Interval du = f.Domain(0), dv = f.Domain(1);
        bool level = true, upright = true;
        double zf = 0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                ON_3dPoint p;
                ON_3dVector n;
                if (!f.EvNormal(du.ParameterAt(0.1 + 0.4 * i), dv.ParameterAt(0.1 + 0.4 * j), p, n)) {
                    level = upright = false;
                    continue;
                }
                if (f.m_bRev) n = -n;
                if (i == 0 && j == 0) zf = p.z;
                if (!(std::fabs(n.z) > 0.9999) || std::fabs(p.z - zf) > ztol) level = false;
                if (std::fabs(n.z) > 1e-4) upright = false;
                if (level && i == 0 && j == 0 && n.z < 0) zf = p.z;
            }
        if (level) {
            if (std::fabs(zf - zmin) <= ztol) bottoms.push_back(fi);
            else if (!(std::fabs(zf - zmax) <= ztol)) prism = false;
        } else if (!upright) {
            prism = false;
        }
    }
    std::vector<Ring> rings;
    for (int fi : bottoms)
        for (int li = 0; li < b.m_F[fi].LoopCount(); ++li)
            if (const ON_BrepLoop* l = b.m_F[fi].Loop(li)) {
                auto p = loopPoints(b, *l, unit);
                if (p.size() >= 3) rings.push_back(ringOf(p));
            }
    auto cutAt = [&b, tol, unit](double z, Region& out) {
        ON_Plane pl = ON_Plane::World_xy;
        pl.origin.z = z;
        pl.UpdateEquation();
        PlaneCut cut = cutWithPlane({&b}, pl, tol);
        std::vector<Ring> rs;
        for (const auto& c : cut.curves) {
            if (!c || !c->IsClosed()) continue;
            std::vector<ON_3dPoint> p;
            if (curvePoints(*c, p, unit)) rs.push_back(ringOf(p));
        }
        auto regs = regionsOf(rs);
        if (regs.empty()) return false;
        out = *std::max_element(regs.begin(), regs.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
        return true;
    };
    if (rings.empty()) {
        Region r0;
        if (!cutAt(zmin + std::min(0.5 * unit, (zmax - zmin) * 0.25), r0)) return why = "the solid has no plan at its foot", false;
        in.footprint = r0;
    } else {
        auto regs = regionsOf(rings);
        if (regs.empty()) return why = "the solid's foot has no closed outline", false;
        in.footprint = *std::max_element(regs.begin(), regs.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
    }
    in.z0 = zmin;
    in.height = zmax - zmin;
    isPrism = prism;
    // The mass's attributes: the whole, and per vertical face.
    in.function = textAttr(attrs, "function");
    in.type = textAttr(attrs, "type");
    in.window = textAttr(attrs, "window");
    in.roof = textAttr(attrs, "roof");
    in.storeys = int(std::llround(numAttr(attrs, "storeys", 0)));
    programmeAttrs(attrs, in);  // card 74K
    if (attrs) {
        const at::Column* cw = attrs->find("window");
        const at::Column* cr = attrs->find("window_ratio");
        const at::Column* cb = attrs->find("balcony");
        auto faceCol = [&](const at::Column* c) { return c && c->domain == at::Domain::Face && c->size() == size_t(b.m_F.Count()) ? c : nullptr; };
        cw = faceCol(cw), cr = faceCol(cr), cb = faceCol(cb);
        if (cw || cr || cb)
            for (int fi = 0; fi < b.m_F.Count(); ++fi) {
                const ON_BrepFace& f = b.m_F[fi];
                ON_Plane pl;
                (void)pl;
                ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
                if (f.m_bRev) n = -n;
                if (std::fabs(n.z) > 1e-3) continue;
                bld::FacadeHint h;
                // window: a word, or (Element Code writes numbers) 0 none, 1 punched, 2 french, 3 curtain, 4 ribbon, 5 shopfront;
                // negative: the rule.
                if (cw && cw->type == at::AType::Text) h.window = cw->txt[size_t(fi)];
                else if (cw) {
                    static const char* const types[] = {"none", "punched", "french", "curtain", "ribbon", "shopfront"};
                    const long long k = std::llround(cw->numberAt(size_t(fi)));
                    if (k >= 0 && k <= 5) h.window = types[k];
                }
                if (cr) h.windowRatio = cr->numberAt(size_t(fi)) > 0 ? cr->numberAt(size_t(fi)) : -1;
                if (cb) h.balcony = cb->numberAt(size_t(fi)) != 0 ? 1 : 0;
                // The face's foot as a plan line (its lowest edge's ends).
                const ON_BrepLoop* ol = f.OuterLoop();
                if (!ol) continue;
                const auto pts = loopPoints(b, *ol, unit);
                ON_3dVector along = ON_CrossProduct(ON_3dVector::ZAxis, n);  // material on the left going along
                along.Unitize();
                double lo = 1e300, hi = -1e300;
                ON_3dPoint o = pts.empty() ? ON_3dPoint::Origin : pts[0];
                for (const auto& p : pts) {
                    const double s = (p - o) * along;
                    lo = std::min(lo, s), hi = std::max(hi, s);
                }
                if (!(hi > lo)) continue;
                const ON_3dPoint a = o + along * lo, c = o + along * hi;
                in.hints.push_back({Pt(a.x, a.y), Pt(c.x, c.y), h});
            }
    }
    return true;
}

ON_Color colourOf(bld::Part p, const std::string& kind)
{
    switch (p) {
    case bld::Part::Slab: return ON_Color(214, 211, 205);
    case bld::Part::Wall: return kind == "spandrel" ? ON_Color(196, 199, 202) : ON_Color(236, 232, 224);  // card 59F: a curtain wall's spandrels
    case bld::Part::Glass: return ON_Color(96, 112, 124, 70);  // ON_Color's alpha is transparency
    case bld::Part::Frame: return kind == "mullion" || kind == "fin" || kind == "skin" ? ON_Color(176, 180, 184) : ON_Color(58, 60, 63);
    case bld::Part::Balcony: return ON_Color(242, 240, 236);
    case bld::Part::Canopy: return ON_Color(70, 72, 74);
    case bld::Part::Roof: return kind == "parapet" ? ON_Color(226, 222, 214) : ON_Color(150, 146, 140);
    case bld::Part::Core: return ON_Color(184, 180, 172);
    case bld::Part::Floor: return ON_Color(200, 200, 200, 160);
    case bld::Part::Partition: return ON_Color(228, 224, 216);
    case bld::Part::Stair: return ON_Color(170, 166, 158);
    case bld::Part::Unit: return ON_Color(214, 196, 160, 150);
    case bld::Part::Site: return bld::siteColour(kind);  // card 74C4
    }
    return ON_Color(200, 200, 200);
}

// Card 73D: the style of the building being baked: its role's (heavy, light) when it has one, else the node's.
thread_local const dn::json::Value* tJobStyle = nullptr;
const dn::json::Value* jobStyle() { return tJobStyle ? tJobStyle : styleNow(); }

// Card 49A: a style's material colour for the piece (its kind first: base, column, trim ...), else the usual one.
// Card 65D: `name` gets the material's name from the same layer the colour came from (empty: the style names none), for
// the diagrams' hatching and the viewport's textures (user text "Material").
ON_Color styledColour(bld::Part p, const std::string& kind, std::string* name = nullptr)
{
    // Card 73A: a piece carrying its own colour in its kind ("awning#c0392b": an awning's fabric) is that colour.
    if (const size_t h = kind.rfind('#'); h != std::string::npos && kind.size() == h + 7) {
        unsigned rgb = 0;
        if (std::sscanf(kind.c_str() + h + 1, "%6x", &rgb) == 1) {
            if (name) *name = kind.rfind("awning", 0) == 0 ? "awning fabric" : "paint";
            return ON_Color(int((rgb >> 16) & 255), int((rgb >> 8) & 255), int(rgb & 255));
        }
    }
    const ON_Color plain = colourOf(p, kind);
    const auto* style = jobStyle();
    if (!style) {
        if (name && p == bld::Part::Site) *name = bld::siteMaterial(kind);  // card 74C4: the drawings hatch water, paving, stone
        return plain;
    }
    // Card 73B: a facade's walls in their own material (materials.wall_by_side), else the walls'.
    if (p == bld::Part::Wall && kind.size() == 6 && kind.rfind("wall-", 0) == 0) {
        unsigned char rgb[3];
        double t = -1;
        std::string nm;
        if (dn::arch::style::sideMaterial(*style, kind.substr(5), rgb, &t, &nm)) {
            if (name) *name = nm;
            const int alpha = t >= 0 ? int(std::lround(std::clamp(t, 0.0, 1.0) * 255)) : plain.Alpha();
            return ON_Color(rgb[0], rgb[1], rgb[2], alpha);
        }
    }
    std::string key;
    switch (p) {
    case bld::Part::Wall:
        if (kind == "spandrel") return plain;  // card 59F: a curtain wall's spandrels are not the style's walls
        key = kind == "base" ? "base" : kind == "column" ? "column" : kind == "string" || kind == "beam" || kind == "trim" ? "trim"
            : kind == "bracket" || kind == "stone" || kind == "timber" || kind == "brick" ? kind  // card 49B's components
            : kind == "lattice" ? "lattice"
            : kind == "cap" ? "roof"  // card 74G: the gable walls' tile copings
                                                                                           : "wall";
        break;
    case bld::Part::Glass: key = "glass"; break;
    case bld::Part::Frame: key = kind == "metal" ? "metal" : "frame"; break;
    case bld::Part::Balcony: key = kind == "plant" ? "plant" : "balcony"; break;
    case bld::Part::Canopy: key = "canopy"; break;
    case bld::Part::Roof: key = kind == "cornice" ? "trim" : kind == "parapet" ? "wall" : kind == "dome" ? "dome" : "roof"; break;
    case bld::Part::Core: key = "core"; break;
    case bld::Part::Slab: key = kind == "plinth" || kind == "terrace" ? "plinth" : "slab"; break;
    case bld::Part::Site: key = bld::siteMaterial(kind); break;  // card 74C4: water, paving, stone, metal
    default: return plain;
    }
    unsigned char rgb[3];
    double t = -1;
    std::string used = key;
    auto colourFrom = [&](const char* k) {
        if (!dn::arch::style::materialColour(*style, k, rgb, &t)) return false;
        used = k;
        return true;
    };
    bool got = colourFrom(key.c_str());
    if (!got && key == "trim") got = colourFrom("wall");
    if (!got && key == "plinth") got = colourFrom("base");
    // Card 49B: the components' materials fall back on the nearest layer the style writes.
    if (!got && key == "bracket") got = colourFrom("trim");
    if (!got && key == "stone") got = colourFrom("plinth") || colourFrom("base");
    if (!got && (key == "timber" || key == "metal")) got = colourFrom("frame");
    if (!got && key == "brick") got = colourFrom("wall");
    if (!got && key == "dome") got = colourFrom("roof");  // card 74G: a dome in its own material, else the roof's
    if (!got && key == "lattice") got = colourFrom("timber") || colourFrom("wall");  // card 73A: a stick lattice in the style's timber, else its walls
    if (name) {
        *name = dn::arch::style::materialName(*style, used);
        if (name->empty() && p == bld::Part::Glass) *name = "glass";  // card 65D: glass reads as glass, named or not
        if (name->empty() && p == bld::Part::Site) *name = key;      // card 74C4: water, paving, stone, metal
    }
    if (!got && key == "plant") return ON_Color(84, 128, 66);
    if (!got) return plain;
    const int alpha = t >= 0 ? int(std::lround(std::clamp(t, 0.0, 1.0) * 255)) : plain.Alpha();
    return ON_Color(rgb[0], rgb[1], rgb[2], alpha);
}

const char* layerOf(bld::Part p)
{
    switch (p) {
    case bld::Part::Slab: return "Building::Slabs";
    case bld::Part::Wall: return "Building::Walls";
    case bld::Part::Glass: return "Building::Glass";
    case bld::Part::Frame: return "Building::Frames";
    case bld::Part::Balcony: return "Building::Balconies";
    case bld::Part::Canopy: return "Building::Canopies";
    case bld::Part::Roof: return "Building::Roof";
    case bld::Part::Core: return "Building::Cores";
    case bld::Part::Floor: return "Building::Floors";
    case bld::Part::Partition: return "Building::Partitions";
    case bld::Part::Stair: return "Building::Stairs";
    case bld::Part::Unit: return "Building::Units";
    case bld::Part::Site: return "Building::Site";  // card 74C4
    }
    return "Building";
}

// Card 74C3: a repeated unit's piece: its number of how many, the arrangement and the set (the mass's key).
struct UnitTag {
    int no = 0, of = 0;  // no 0: the set's walkway
    std::string arrange, set;
};

// Card 74C1: `massRole` existing, new or joint (old and new parts; "" none), `joint` the joint's size in metres (0: none).
// Card 74C3: `unitTag` a repeated unit's (null: none).
Value pieceValue(bld::Piece& p, long long building, int storeys, const std::string& massRole = {}, double joint = 0, const UnitTag* unitTag = nullptr)
{
    ON_Brep* b = p.brep.release();
    dn::nodes::model::Attrs ma;
    ma.layer = layerOf(p.part);
    // A name to find it by: "Building 3 / 2F / wall" (RF: on the roof).
    ma.name = "Building " + std::to_string(building + 1) + " / " + (p.storey >= storeys ? std::string("RF") : std::to_string(p.storey + 1) + "F") + " / " + bld::partName(p.part) +
              (p.part == bld::Part::Unit ? " " + p.unit : std::string());
    const char* role = p.part == bld::Part::Floor || p.part == bld::Part::Unit ? (p.function == "office" ? "program:off" : p.function == "retail" ? "program:com" : p.function == "public" ? "program:pub" : "program:res") : nullptr;
    std::vector<std::pair<std::string, std::string>> text;
    if (role) text.push_back({"Diagram.Role", role});
    // Card 65D: the material's name (the diagrams hatch it, the viewport textures it, an AI picture reads it) and the
    // style it came from (its materials.prompt for AI Render).
    std::string material;
    const ON_Color colour = styledColour(p.part, p.kind, &material);
    if (!material.empty()) {
        text.push_back({dn::kDiagramMaterialKey, material});
        const dn::DiagramMaterialMatch mm = dn::diagramMaterialOf(dn::diagramStyle(), material);
        int variant = 0;
        if (const int code = dn::diagram_detail::patternCode(mm, &variant))
            text.push_back({"Material.Pattern", mm.pattern->id + (mm.variant.empty() ? std::string() : "/" + mm.variant)});
    }
    if (const auto* style = jobStyle(); style && !style->str("id").empty()) text.push_back({"Arch.Style", style->str("id")});
    if (!massRole.empty()) text.push_back({"Arch.Role", massRole});  // card 74C1: read_building's old and new
    if (unitTag) {  // card 74C3: read_building's units
        text.push_back({"Arch.Unit", std::to_string(unitTag->no) + "/" + std::to_string(unitTag->of)});
        text.push_back({"Arch.Arrange", unitTag->arrange});
        text.push_back({"Arch.UnitSet", unitTag->set});
        if (unitTag->no == 0) ma.name = "Building " + std::to_string(building + 1) + " / walkway / " + bld::partName(p.part);
    }
    if (!text.empty()) ma.userText = text;
    dn::nodes::model::putAttrs(*b, ma);
    dn::nodes::display::setColour(*b, colour);
    const size_t nf = size_t(b->m_F.Count());
    auto attrs = std::make_shared<at::Attributes>();
    auto detail = [&](const char* name, at::AType t, const Value& v) { attrs->columns.push_back(at::makeColumn(name, at::Domain::Detail, t, 1, &v)); };
    detail("building", at::AType::Integer, Value::integer(building));
    detail("storey", at::AType::Integer, Value::integer(p.storey));
    detail("part", at::AType::Text, Value::text(bld::partName(p.part)));
    detail("function", at::AType::Text, Value::text(p.function));
    detail("kind", at::AType::Text, Value::text(p.kind));
    if (p.part == bld::Part::Floor || p.part == bld::Part::Slab || p.part == bld::Part::Unit) detail("area", at::AType::Number, Value::number(p.area));
    if (p.part == bld::Part::Unit) detail("unit", at::AType::Text, Value::text(p.unit));
    if (!p.record.empty()) detail("component", at::AType::Text, Value::text(p.record));  // card 59F: the curtain wall's record
    if (!massRole.empty()) detail("role", at::AType::Text, Value::text(massRole));  // card 74C1
    if (joint > 0) detail("joint", at::AType::Number, Value::number(joint));
    if (unitTag) detail("unit_no", at::AType::Integer, Value::integer(unitTag->no));  // card 74C3
    {
        const Value one = Value::integer(1);
        attrs->columns.push_back(at::makeColumn(bld::partName(p.part), at::Domain::Detail, at::AType::Flag, 1, &one));
    }
    auto orient = at::makeColumn("orientation", at::Domain::Face, at::AType::Number, nf);
    auto facing = at::makeColumn("facing", at::Domain::Face, at::AType::Text, nf);
    auto bay = at::makeColumn("bay", at::Domain::Face, at::AType::Integer, nf);
    auto facade = at::makeColumn("facade", at::Domain::Face, at::AType::Integer, nf);
    for (size_t i = 0; i < nf; ++i) {
        const bld::FaceInfo fi = i < p.faces.size() ? p.faces[i] : bld::FaceInfo{};
        orient->num[i] = fi.orientation;
        facing->txt[i] = fi.orientation >= 0 ? bld::compass(fi.orientation) : "";
        bay->ints[i] = fi.bay;
        facade->ints[i] = fi.facade;
    }
    attrs->columns.push_back(orient), attrs->columns.push_back(facing), attrs->columns.push_back(bay), attrs->columns.push_back(facade);
    return Value::geometry(at::withAttributes(at::GeomPtr(b), attrs));
}

// Hints from the buildings round each one: an edge another building stands against (a party wall: no windows, no
// balconies), and which edges face the street: away from the middle of the masses of the same block (45B's block
// attribute; all together without one), courtyard edges never.
void contextHints(std::vector<std::pair<bld::Input, at::AttrPtr>>& inputs, double unit)
{
    struct E {
        Pt a, b;
        size_t who;
        bool hole;
    };
    std::vector<E> edges;
    std::vector<ON_BoundingBox> boxes(inputs.size());
    std::map<long long, std::pair<ON_2dVector, double>> middles;  // block: area-weighted centre, area
    std::vector<long long> blockOf(inputs.size());
    for (size_t i = 0; i < inputs.size(); ++i) {
        const Region& g = inputs[i].first.footprint;
        auto add = [&](const Ring& r, bool hole) {
            for (size_t k = 0; k < r.size(); ++k) {
                edges.push_back({r[k], r[(k + 1) % r.size()], i, hole});
                boxes[i].Set(ON_3dPoint(r[k].x, r[k].y, 0), true);
            }
        };
        add(g.outer, false);
        for (const Ring& h : g.holes) add(h, true);
        blockOf[i] = (long long)std::llround(numAttr(inputs[i].second, "block", -1));
        const double ar = std::fabs(dn::urban::signedArea(g.outer));
        const Pt c = dn::urban::centroid(g.outer);
        auto& m = middles[blockOf[i]];
        m.first = m.first + ON_2dVector(c.x, c.y) * ar;
        m.second += ar;
    }
    const double tol = 0.08 * unit;
    for (size_t i = 0; i < inputs.size(); ++i) {
        ON_BoundingBox bi = boxes[i];
        bi.m_min -= ON_3dVector(tol, tol, 1), bi.m_max += ON_3dVector(tol, tol, 1);
        std::vector<size_t> near;
        for (size_t j = 0; j < inputs.size(); ++j)
            if (j != i && bi.Intersection(boxes[j])) near.push_back(j);
        const auto& mid = middles[blockOf[i]];
        const ON_2dVector centre = mid.second > 0 ? mid.first / mid.second : ON_2dVector(0, 0);
        for (const E& e : edges) {
            if (e.who != i) continue;
            const ON_2dVector d = e.b - e.a;
            const double L = std::sqrt(d.x * d.x + d.y * d.y);
            if (!(L > tol)) continue;
            const ON_2dVector u = d / L, n(u.y, -u.x);
            // How much of it another building's edge covers (the same line, facing the other way).
            double covered = 0;
            for (const E& f : edges) {
                if (f.who == i || std::find(near.begin(), near.end(), f.who) == near.end()) continue;
                const ON_2dVector df = f.b - f.a;
                const double lf = std::sqrt(df.x * df.x + df.y * df.y);
                if (!(lf > tol) || (df / lf) * u > -0.999) continue;
                if (std::fabs((f.a - e.a) * n) > tol || std::fabs((f.b - e.a) * n) > tol) continue;
                double s0 = (f.a - e.a) * u, s1 = (f.b - e.a) * u;
                if (s0 > s1) std::swap(s0, s1);
                covered += std::max(0.0, std::min(s1, L) - std::max(s0, 0.0));
            }
            bld::FacadeHint h;
            h.party = covered > 0.5 * L;
            const Pt m = (e.a + e.b) * 0.5;
            h.front = e.hole || h.party ? 0 : ((ON_2dVector(m.x, m.y) - centre) * n > 0 ? 1 : 0);
            if (h.party) h.window = "none", h.balcony = 0;
            // On the mass's own hint for that line, or a new one.
            bool merged = false;
            for (auto& eh : inputs[i].first.hints) {
                const ON_2dVector de = eh.b - eh.a;
                const double le = std::sqrt(de.x * de.x + de.y * de.y);
                if (!(le > 0) || (de / le) * u < 0.999 || std::fabs((eh.a - e.a) * n) > tol) continue;
                eh.hint.front = h.front;
                eh.hint.party = h.party;
                if (h.party) eh.hint.window = "none", eh.hint.balcony = 0;
                merged = true;
            }
            if (!merged) inputs[i].first.hints.push_back({e.a, e.b, h});
        }
    }
}

// The text inputs with a fixed set of values (Port::choices), each "value — what it does" (the editor shows the part
// after the dash translated). The words the rules read (core/arch/BuildingRules.h); anything else may still be typed
// (a per-side Window "S=french N=punched", a bearing for Ramp Toward, a 3:2 root).
void buildingChoices(NodeKind& k)
{
    using List = std::vector<std::pair<std::string, std::string>>;
    const auto set = [&k](const char* input, List list) {
        const int i = k.inputIndex(input);
        if (i < 0) return;
        for (auto& [value, label] : list) label = value + " \xe2\x80\x94 " + label;  // "value — what"
        k.inputs[size_t(i)].choices = [list] { return list; };
    };
    set("Function", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "by the mass's function attribute, else homes")}, {"residential", QT_TRANSLATE_NOOP("DNURBS", "homes")}, {"office", QT_TRANSLATE_NOOP("DNURBS", "offices")},
                     {"retail", QT_TRANSLATE_NOOP("DNURBS", "shops")}, {"mixed", QT_TRANSLATE_NOOP("DNURBS", "shops below, homes above")}, {"mixed-office", QT_TRANSLATE_NOOP("DNURBS", "shops below, offices above")},
                     {"public", QT_TRANSLATE_NOOP("DNURBS", "museum, library, theatre")}});
    set("Window", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "by function and orientation")}, {"punched", QT_TRANSLATE_NOOP("DNURBS", "punched windows")}, {"french", QT_TRANSLATE_NOOP("DNURBS", "French windows with balconies")},
                   {"curtain", QT_TRANSLATE_NOOP("DNURBS", "curtain wall")}, {"ribbon", QT_TRANSLATE_NOOP("DNURBS", "ribbon windows")}, {"shopfront", QT_TRANSLATE_NOOP("DNURBS", "shopfronts")}, {"none", QT_TRANSLATE_NOOP("DNURBS", "no windows")},
                   {"open", QT_TRANSLATE_NOOP("DNURBS", "open: no walls, columns at the bays")}});  // card 74C4
    set("Balconies", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "homes, on the sunny side, every other bay")}, {"all", QT_TRANSLATE_NOOP("DNURBS", "every bay")}, {"alternate", QT_TRANSLATE_NOOP("DNURBS", "every other bay")},
                      {"staggered", QT_TRANSLATE_NOOP("DNURBS", "staggered storey by storey")}, {"none", QT_TRANSLATE_NOOP("DNURBS", "no balconies")}});
    set("Setback Sides", {{"all", QT_TRANSLATE_NOOP("DNURBS", "every side")}, {"front", QT_TRANSLATE_NOOP("DNURBS", "the mass's facing side")}, {"S", QT_TRANSLATE_NOOP("DNURBS", "south")}, {"N", QT_TRANSLATE_NOOP("DNURBS", "north")}, {"E", QT_TRANSLATE_NOOP("DNURBS", "east")}, {"W", QT_TRANSLATE_NOOP("DNURBS", "west")}});
    set("Roof", {{"flat", QT_TRANSLATE_NOOP("DNURBS", "flat with a parapet")}, {"hip", QT_TRANSLATE_NOOP("DNURBS", "hip roof")}, {"gable", QT_TRANSLATE_NOOP("DNURBS", "gable roof")}, {"shed", QT_TRANSLATE_NOOP("DNURBS", "shed roof")},
                 {"hip-and-gable", QT_TRANSLATE_NOOP("DNURBS", "hip-and-gable roof")}, {"half-hip", QT_TRANSLATE_NOOP("DNURBS", "half-hip roof")}, {"flat-top", QT_TRANSLATE_NOOP("DNURBS", "hip with a flat top")},
                 {"mansard", QT_TRANSLATE_NOOP("DNURBS", "mansard roof")}});
    set("Detail", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "by size")}, {"full", QT_TRANSLATE_NOOP("DNURBS", "full detail")}, {"simple", QT_TRANSLATE_NOOP("DNURBS", "simple")}});
    set("Unit Plans", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "homes, in full detail")}, {"on", QT_TRANSLATE_NOOP("DNURBS", "always")}, {"off", QT_TRANSLATE_NOOP("DNURBS", "never")}});
    set("Access", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "by the plan")}, {"point", QT_TRANSLATE_NOOP("DNURBS", "a lobby round the core")}, {"double", QT_TRANSLATE_NOOP("DNURBS", "a corridor in the middle")},
                   {"single", QT_TRANSLATE_NOOP("DNURBS", "a corridor along the north")}});
    set("Windows As", {{"parts", QT_TRANSLATE_NOOP("DNURBS", "frames and glass")}, {"components", QT_TRANSLATE_NOOP("DNURBS", "each window a component")}});
    set("Walls", {{"true", QT_TRANSLATE_NOOP("DNURBS", "the mass's own surface, sloped and curved as it is")}, {"upright", QT_TRANSLATE_NOOP("DNURBS", "each storey an upright prism")}});
    set("Panels", {{"flat", QT_TRANSLATE_NOOP("DNURBS", "flat on the chord of a curved wall")}, {"follow", QT_TRANSLATE_NOOP("DNURBS", "curved with the wall")}});
    set("Ramp Toward", {{"N", QT_TRANSLATE_NOOP("DNURBS", "north")}, {"NE", QT_TRANSLATE_NOOP("DNURBS", "north-east")}, {"E", QT_TRANSLATE_NOOP("DNURBS", "east")}, {"SE", QT_TRANSLATE_NOOP("DNURBS", "south-east")}, {"S", QT_TRANSLATE_NOOP("DNURBS", "south")},
                        {"SW", QT_TRANSLATE_NOOP("DNURBS", "south-west")}, {"W", QT_TRANSLATE_NOOP("DNURBS", "west")}, {"NW", QT_TRANSLATE_NOOP("DNURBS", "north-west")}});
    set("Facade", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "curtain wall when tall, large, offices, public or curved")}, {"curtainwall", QT_TRANSLATE_NOOP("DNURBS", "curtain wall on every facade")},
                   {"windows", QT_TRANSLATE_NOOP("DNURBS", "windows")}});
    set("Curtain System", {{"unitized", QT_TRANSLATE_NOOP("DNURBS", "slim even frames")}, {"stick", QT_TRANSLATE_NOOP("DNURBS", "strong mullions")}});
    set("Curtain Grid", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "along curvature where that gives flatter panels")}, {"storey", QT_TRANSLATE_NOOP("DNURBS", "upright lines")},
                         {"curvature", QT_TRANSLATE_NOOP("DNURBS", "along the curvature lines")}});
    set("Division", {{"module", QT_TRANSLATE_NOOP("DNURBS", "a mullion every module")}, {"dynamic", QT_TRANSLATE_NOOP("DNURBS", "the lines of a dynamic symmetry armature")}});
    set("Dynamic Root", {{"auto", QT_TRANSLATE_NOOP("DNURBS", "the facade's own proportion")}, {"phi", QT_TRANSLATE_NOOP("DNURBS", "golden rectangle")}, {"rootphi", QT_TRANSLATE_NOOP("DNURBS", "root-phi rectangle")},
                         {"root2", QT_TRANSLATE_NOOP("DNURBS", "root-2 rectangle")}, {"root3", QT_TRANSLATE_NOOP("DNURBS", "root-3 rectangle")}, {"root4", QT_TRANSLATE_NOOP("DNURBS", "root-4 rectangle")},
                         {"root5", QT_TRANSLATE_NOOP("DNURBS", "root-5 rectangle")}, {"root6", QT_TRANSLATE_NOOP("DNURBS", "root-6 rectangle")}, {"root7", QT_TRANSLATE_NOOP("DNURBS", "root-7 rectangle")},
                         {"root8", QT_TRANSLATE_NOOP("DNURBS", "root-8 rectangle")}, {"root9", QT_TRANSLATE_NOOP("DNURBS", "root-9 rectangle")}, {"3:2", QT_TRANSLATE_NOOP("DNURBS", "3:2 rectangle")},
                         {"5:4", QT_TRANSLATE_NOOP("DNURBS", "5:4 rectangle")}, {"4:3", QT_TRANSLATE_NOOP("DNURBS", "4:3 rectangle")}, {"square", QT_TRANSLATE_NOOP("DNURBS", "square")}});
    set("Armature", {{"basic", QT_TRANSLATE_NOOP("DNURBS", "basic diagonals")}, {"mad", QT_TRANSLATE_NOOP("DNURBS", "diagonals of the halves")}, {"stacked", QT_TRANSLATE_NOOP("DNURBS", "mirrored above and below")},
                     {"rebated", QT_TRANSLATE_NOOP("DNURBS", "rebated squares")}, {"overlapping", QT_TRANSLATE_NOOP("DNURBS", "overlapping")}, {"overlapping_mad", QT_TRANSLATE_NOOP("DNURBS", "overlapping with halves")},
                     {"theme", QT_TRANSLATE_NOOP("DNURBS", "a theme repeated")}, {"reciprocals", QT_TRANSLATE_NOOP("DNURBS", "reciprocal diagonals")}, {"whirling", QT_TRANSLATE_NOOP("DNURBS", "whirling squares")},
                     {"side_by_side", QT_TRANSLATE_NOOP("DNURBS", "side by side")}});
}

NodeKind buildingKind()
{
    NodeKind k = kind("arch.building", "Building Rules", kCat);
    // Inputs in their panel groups: the masses; programme and storeys; core; facade; balconies and canopies; setback;
    // roof. Lengths in metres (converted to the model's unit); 0 = by the function.
    k.inputs = {whole("Masses", Type::Geometry),
                in("Function", Type::Text, text("auto")),
                in("Storeys", Type::Integer, integer(0)),
                in("Ground Height", Type::Number, num(0)),
                in("Typical Height", Type::Number, num(0)),
                in("Top Height", Type::Number, num(0)),
                in("Slab", Type::Number, num(0.3)),
                in("Core Share", Type::Number, num(0)),
                in("Core Spacing", Type::Number, num(36)),
                in("Bay Width", Type::Number, num(0)),
                in("Window Ratio", Type::Number, num(0)),
                in("Window", Type::Text, text("auto")),
                in("Sill", Type::Number, num(0.9)),
                in("Wall", Type::Number, num(0.3)),
                in("Balconies", Type::Text, text("auto")),
                in("Balcony Depth", Type::Number, num(1.5)),
                in("Canopy Depth", Type::Number, num(2.0)),
                in("Setback Above", Type::Integer, integer(0)),
                in("Setback Depth", Type::Number, num(3)),
                in("Setback Sides", Type::Text, text("all")),
                in("Roof", Type::Text, text("flat")),
                in("Parapet", Type::Number, num(1.1)),
                in("Pitch", Type::Number, num(30)),
                in("Metre", Type::Number, num(0)),
                in("Detail", Type::Text, text("auto")),
                // 46E: homes split into units
                in("Unit Plans", Type::Text, text("auto")),
                in("Flat Area", Type::Number, num(0)),
                in("Corridor", Type::Number, num(1.6)),
                in("Access", Type::Text, text("auto"))};
    // The right panel shows the inputs under these titles (as 44F groups a saved node's parameters).
    setInputSections(k.key, {{"Masses", QT_TRANSLATE_NOOP("DNURBS", "Masses")},
                             {"Function", QT_TRANSLATE_NOOP("DNURBS", "Programme and storeys")},
                             {"Core Share", QT_TRANSLATE_NOOP("DNURBS", "Core")},
                             {"Bay Width", QT_TRANSLATE_NOOP("DNURBS", "Facade")},
                             {"Balconies", QT_TRANSLATE_NOOP("DNURBS", "Balconies and canopies")},
                             {"Setback Above", QT_TRANSLATE_NOOP("DNURBS", "Setback")},
                             {"Roof", QT_TRANSLATE_NOOP("DNURBS", "Roof")},
                             {"Metre", QT_TRANSLATE_NOOP("DNURBS", "Units and detail")},
                             {"Unit Plans", QT_TRANSLATE_NOOP("DNURBS", "Homes: unit plans and access")}});
    Port floors = out("Floors", Type::Geometry);
    floors.aside = true;
    k.outputs = {out("Slabs", Type::Geometry),     out("Walls", Type::Geometry),    out("Glass", Type::Geometry),    out("Frames", Type::Geometry),
                 out("Balconies", Type::Geometry), out("Canopies", Type::Geometry), out("Roof", Type::Geometry),     out("Cores", Type::Geometry),
                 floors,                           out("Buildings", Type::Integer), out("GFA", Type::Number),        out("Heights", Type::Number),
                 out("Storeys", Type::Integer),    out("Typical Height", Type::Number), out("Metre", Type::Number)};
    // 46E (after the old ones: saved graphs keep their wires): inner walls, stairs, and the units (set aside, like Floors).
    k.outputs.push_back(out("Partitions", Type::Geometry));
    k.outputs.push_back(out("Stairs", Type::Geometry));
    {
        Port units = out("Flats", Type::Geometry);
        units.aside = true;
        k.outputs.push_back(units);
    }
    for (size_t i = 11; i <= 12; ++i) k.outputs[i].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        // One metre in the model: the model's units, or what Metre says (1 when the plan's numbers are metres in any model,
        // as in 45B's examples).
        // Card 46A: the lengths arrive in metres (Lengths.h, LengthMode::Metres) and a metre is the model's; a node saved
        // before 46A keeps its own Metre (model units in one metre, 0: the model's) and metres typed.
        const double unit = !lengths().legacy ? lengths().model : number(a.in[23]) > 0 ? number(a.in[23]) : metresIn(a.ctx), tol = tolerance(a.ctx);
        bld::Rules R;
        R.unit = unit;
        R.function = words(a.in[1]);
        R.storeys = int(std::clamp<long long>(integerOf(a.in[2]), 0, 300));
        R.groundHeight = number(a.in[3]), R.typicalHeight = number(a.in[4]), R.topHeight = number(a.in[5]), R.slab = number(a.in[6]);
        R.coreShare = number(a.in[7]), R.coreSpacing = number(a.in[8]);
        R.bayWidth = number(a.in[9]), R.windowRatio = number(a.in[10]), R.window = words(a.in[11]), R.sill = number(a.in[12]), R.wall = number(a.in[13]);
        R.balconies = words(a.in[14]), R.balconyDepth = number(a.in[15]), R.canopyDepth = number(a.in[16]);
        R.setbackAbove = int(std::clamp<long long>(integerOf(a.in[17]), -300, 300)), R.setbackDepth = number(a.in[18]), R.setbackSides = words(a.in[19]);
        R.roof = words(a.in[20]), R.parapet = number(a.in[21]), R.pitch = number(a.in[22]);
        R.units = words(a.in[25]), R.unitArea = number(a.in[26]), R.corridor = number(a.in[27]), R.access = words(a.in[28]);
        if (!std::isfinite(R.unitArea) || R.unitArea < 0 || (R.unitArea > 0 && (R.unitArea < 25 || R.unitArea > 400)))
            return error = tr("Flat Area is the area aimed for per home in square metres, 25 to 400 (0: 85)."), false;
        if (!std::isfinite(R.corridor) || R.corridor < 0.9 || R.corridor > 4) return error = tr("Corridor is its width in metres, 0.9 to 4 (1.5 to 1.8 is usual)."), false;
        for (const double v : {R.groundHeight, R.typicalHeight, R.topHeight, R.slab, R.coreShare, R.bayWidth, R.windowRatio, R.sill, R.wall, R.balconyDepth,
                               R.canopyDepth, R.setbackDepth, R.parapet, R.pitch, R.coreSpacing})
            if (!std::isfinite(v) || v < 0) return error = tr("Lengths, heights and ratios must be 0 or more (0: by the function)."), false;
        if (R.slab > 2 || R.wall > 2 || R.sill > 3) return error = tr("Slab and Wall are at most 2 m, Sill at most 3 m."), false;
        if (R.windowRatio > 0.95) return error = tr("Window Ratio is a share of the wall: at most 0.95."), false;
        for (const double h : {R.groundHeight, R.typicalHeight, R.topHeight})
            if (h > 0 && (h < 2.2 || h > 30)) return error = tr("Storey heights are between 2.2 m and 30 m (0: by the function)."), false;
        // Card 49A: a style on the Style input gives the defaults; what is set on the node keeps its value.
        const bld::Rules R0 = R;  // card 74C1: the rules before the style (an existing building takes its own)
        if (const auto* style = styleNow()) dn::arch::style::toRules(*style, R, styleSetByHand);
        // Card 50C: window types from the document's own (and the library's), by id or 49B alias: the Window input takes
        // their names; Windows As components gives each window as a component placed on its mass when baked.
        {
            const Document* doc = a.ctx.model;
            R.types = [doc](const std::string& name) -> dn::component::TypePtr {
                if (dn::component::TypePtr t = dn::component::find(doc, name)) return t;
                const std::string id = dn::component::typeIdFor(doc, name);
                return id.empty() ? nullptr : dn::component::find(doc, id);
            };
            const std::string as = a.in.size() > 30 ? words(a.in[30]) : std::string("parts");
            if (as != "parts" && as != "components" && !as.empty()) return error = tr("Windows As is parts or components."), false;
            R.windowComponents = as == "components";
        }
        // Card 59C (after Windows As: old graphs keep their wires): on a mass that is no upright prism the walls are its
        // own surface (true) or upright storeys (upright, as before 59C); windows on curved walls flat or following it;
        // ramped slabs.
        {
            auto low = [](std::string t) {
                std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                return t;
            };
            const std::string w = a.in.size() > 31 ? low(words(a.in[31])) : std::string("true");
            if (w != "true" && w != "upright" && !w.empty()) return error = tr("Walls is true (the mass's own surface, sloped and curved as it is) or upright (each storey an upright prism)."), false;
            R.walls = w.empty() ? "true" : w;
            const std::string pn = a.in.size() > 32 ? low(words(a.in[32])) : std::string("flat");
            if (pn != "flat" && pn != "follow" && !pn.empty()) return error = tr("Panels is flat (windows flat on the chord of a curved wall) or follow (curved with it)."), false;
            R.panels = pn.empty() ? "flat" : pn;
            R.ramp = a.in.size() > 33 ? number(a.in[33]) : 0;
            if (!std::isfinite(R.ramp) || R.ramp < 0 || R.ramp > 0.25) return error = tr("Ramp is the slabs' rise over run, 0 (level) to 0.25 (1:4); 1:20 is 0.05."), false;
            R.rampToward = a.in.size() > 34 ? words(a.in[34]) : std::string("N");
        }
        // Card 59F (after Ramp Toward: old graphs keep their wires): the facade (auto: a curtain wall on tall, large,
        // public and curved buildings), its module and fins (model units), system, double skin, grid and planarize.
        {
            auto low = [](std::string t) {
                std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                return t;
            };
            const double toMetres = lengths().legacy ? 1.0 : lengths().typed / std::max(lengths().model, 1e-12);
            R.facade = a.in.size() > 35 ? low(words(a.in[35])) : std::string("auto");
            if (R.facade.empty()) R.facade = "auto";
            const double mod = a.in.size() > 36 ? number(a.in[36]) : -1;
            R.curtain.module = mod > 0 ? mod * toMetres : 1.5;
            R.curtain.system = a.in.size() > 37 ? low(words(a.in[37])) : std::string("unitized");
            const double fins = a.in.size() > 38 ? number(a.in[38]) : 0;
            R.curtain.fins = fins > 0 ? fins * toMetres : 0;
            R.curtain.doubleSkin = a.in.size() > 39 && yes(a.in[39]);
            R.curtain.grid = a.in.size() > 40 ? low(words(a.in[40])) : std::string("auto");
            R.curtain.planarize = a.in.size() > 41 && yes(a.in[41]);
            // Card 48D: the mullions by a dynamic symmetry armature (after Planarize).
            R.curtain.division = a.in.size() > 42 ? low(words(a.in[42])) : std::string("module");
            if (R.curtain.division.empty()) R.curtain.division = "module";
            R.curtain.root = a.in.size() > 43 ? words(a.in[43]) : std::string("auto");
            R.curtain.armature = a.in.size() > 44 ? low(words(a.in[44])) : std::string("basic");
            R.curtain.pick = a.in.size() > 45 ? words(a.in[45]) : std::string();
            const double wide = a.in.size() > 46 ? number(a.in[46]) : 0;  // after Dynamic Pick
            R.curtain.mullion = wide > 0 ? wide * toMetres : 0;
            if (!std::isfinite(R.curtain.mullion) || R.curtain.mullion > 0.6 || R.curtain.mullion > 0.5 * R.curtain.module)
                return error = tr("Mullion Width is how wide the mullions are: 0 (the system's own) to 0.6 m, and under half the module."), false;
            if (!std::isfinite(R.curtain.module) || R.curtain.module < 0.6 || R.curtain.module > 6)
                return error = tr("Curtain Module is the mullions' spacing along the surface: 0.6 to 6 m (-1: 1.5 m)."), false;
            if (!std::isfinite(R.curtain.fins) || R.curtain.fins > 2) return error = tr("Fins is how far the fins stand out: 0 (none) to 2 m."), false;
        }

        // The buildings: each solid one; closed curves grouped by their footprint attribute (holes marked hole=1, or inside).
        std::vector<std::pair<bld::Input, at::AttrPtr>> inputs;
        std::vector<std::string> hostKeys;  // card 50C: each building's mass as a model object (its lasting id), "" none
        std::vector<const ON_Geometry*> massGeoms;  // card 50C: each building's mass (null: footprint curves)
        std::vector<const Object*> massObjects;     // card 74C3: each building's mass as a model object (null: none)
        const Data items = withoutEmpty(a, 0, "Masses");
        {
            // Card 58G: a mass kilometres across or high (millimetre numbers in a metre model) is refused before the
            // storeys, flats and windows are laid out over it.
            ON_BoundingBox bb;
            for (const Value& v : items)
                if (const ON_Geometry* g = geometryOf(v)) g->GetBoundingBox(bb, true);
            if (bb.IsValid() && unit > 0)
                if (std::string w = tooBigForBuildings(std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y) / unit, (bb.m_max.z - bb.m_min.z) / unit, "The masses are");
                    !w.empty())
                    return error = w, false;
        }
        std::map<long long, std::vector<size_t>> curveGroups;
        std::vector<size_t> looseCurves;
        for (size_t i = 0; i < items.size(); ++i) {
            const ON_Geometry* g = geometryOf(items[i]);
            const at::AttrPtr attrs = at::attributesOf(items[i]);
            std::shared_ptr<const ON_Brep> keep;
            if (const ON_Curve* c = ON_Curve::Cast(g)) {
                if (!c->IsClosed()) {
                    a.warnings.push_back(tr("Masses item %1 is an open curve; it is left out.", (long long)i));
                    continue;
                }
                const double fp = numAttr(attrs, "footprint", -1);
                if (fp >= 0) curveGroups[(long long)std::llround(fp)].push_back(i);
                else looseCurves.push_back(i);
                continue;
            }
            const ON_Brep* b = brepOf(Data{items[i]}, keep);
            if (!b && g && (ON_SubD::Cast(g) || ON_Mesh::Cast(g))) {
                // Card 59C: a SubD or a mesh mass: cut as 51A cuts it (the SubD kept as it is, the cut on its surface).
                std::shared_ptr<const ON_Geometry> hold(g->Duplicate());
                const ON_BoundingBox bb = dn::arch::building::form::cutBox(*g);
                bld::Input in;
                std::vector<Region> foot;
                if (hold && bb.IsValid()) foot = dn::arch::building::form::sections({hold.get()}, bb.m_min.z + std::min(0.5 * unit, 0.25 * (bb.m_max.z - bb.m_min.z)), tol);
                if (foot.empty()) {
                    a.warnings.push_back(tr("Masses item %1: the mass has no plan at its foot (a SubD or mesh that is not closed?); it is left out.", (long long)i));
                    continue;
                }
                in.footprint = *std::max_element(foot.begin(), foot.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
                in.z0 = bb.m_min.z, in.height = bb.m_max.z - bb.m_min.z;
                in.function = textAttr(attrs, "function"), in.type = textAttr(attrs, "type"), in.window = textAttr(attrs, "window"), in.roof = textAttr(attrs, "roof");
                in.storeys = int(std::llround(numAttr(attrs, "storeys", 0)));
                programmeAttrs(attrs, in);  // card 74K
                in.masses = {hold};
                const double t = tol;
                in.planAt = [hold, t](double z, Region& out) {
                    auto rs = dn::arch::building::form::sections({hold.get()}, z, t);
                    if (rs.empty()) return false;
                    out = *std::max_element(rs.begin(), rs.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
                    return true;
                };
                in.id = int(numAttr(attrs, "footprint", double(inputs.size())));
                inputs.push_back({std::move(in), attrs});
                const Object* src = a.ctx.model ? dn::nodes::model::sourceObject(*a.ctx.model, *g) : nullptr;
                hostKeys.push_back(src ? dn::arch::key(src->uuid) : std::string());
                massGeoms.push_back(g);
                massObjects.push_back(src);
                continue;
            }
            if (!b) {
                a.warnings.push_back(tr("Masses item %1 is neither a closed solid nor a closed curve; it is left out.", (long long)i));
                continue;
            }
            if (!b->IsSolid()) a.warnings.push_back(tr("Masses item %1 is not a closed solid; its foot is used as the plan.", (long long)i));
            bld::Input in;
            std::string why;
            bool isPrism = true;
            if (!massInput(*b, attrs, unit, tol, in, isPrism, why)) {
                a.warnings.push_back(tr("Masses item %1: %2; it is left out.", (long long)i, why));
                continue;
            }
            in.id = int(numAttr(attrs, "footprint", double(inputs.size())));
            if (!isPrism) {
                // The cut needs the brep for as long as the run: keep a copy alive in the lambda.
                auto hold = std::make_shared<ON_Brep>(*b);
                in.masses = {hold};  // card 59C: its walls are its own surface (Walls true)
                const double t = tol;
                in.planAt = [hold, t, unit](double z, Region& out) {
                    ON_Plane pl = ON_Plane::World_xy;
                    pl.origin.z = z;
                    pl.UpdateEquation();
                    PlaneCut cut = cutWithPlane({hold.get()}, pl, t);
                    std::vector<Ring> rs;
                    for (const auto& c : cut.curves) {
                        if (!c || !c->IsClosed()) continue;
                        std::vector<ON_3dPoint> p;
                        if (curvePoints(*c, p, unit)) rs.push_back(ringOf(p));
                    }
                    auto regs = regionsOf(rs);
                    if (regs.empty()) return false;
                    out = *std::max_element(regs.begin(), regs.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
                    return true;
                };
            }
            inputs.push_back({std::move(in), attrs});
            const Object* src = a.ctx.model && g ? dn::nodes::model::sourceObject(*a.ctx.model, *g) : nullptr;
            if (!src && a.ctx.model && g)  // Pick from Model hands the object's own geometry over
                for (const Object& o : a.ctx.model->objects())
                    if (o.geometry.get() == g) src = &o;
            hostKeys.push_back(src ? dn::arch::key(src->uuid) : std::string());
            massGeoms.push_back(g);
            massObjects.push_back(src);
        }
        auto fromCurves = [&](const std::vector<size_t>& idx) {
            std::vector<Ring> rings;
            double z = 0;
            at::AttrPtr attrs;
            for (size_t i : idx) {
                const ON_Curve* c = ON_Curve::Cast(geometryOf(items[i]));
                std::vector<ON_3dPoint> p;
                if (!c || !curvePoints(*c, p, unit)) continue;
                if (rings.empty()) z = p[0].z;
                if (!attrs || numAttr(at::attributesOf(items[i]), "hole", 0) == 0) attrs = attrs ? attrs : at::attributesOf(items[i]);
                rings.push_back(ringOf(p));
            }
            for (Region& g : regionsOf(rings)) {
                bld::Input in;
                in.footprint = g;
                in.z0 = z;
                in.height = numAttr(attrs, "height", 0);
                in.storeys = int(std::llround(numAttr(attrs, "storeys", 0)));
                in.function = textAttr(attrs, "function");
                in.type = textAttr(attrs, "type");
                in.window = textAttr(attrs, "window");
                in.roof = textAttr(attrs, "roof");
                programmeAttrs(attrs, in);  // card 74K
                in.id = int(numAttr(attrs, "footprint", double(inputs.size())));
                inputs.push_back({std::move(in), attrs});
                hostKeys.push_back(std::string());  // a footprint is no host
                massGeoms.push_back(nullptr);
                massObjects.push_back(nullptr);
            }
        };
        for (const auto& [id, idx] : curveGroups) fromCurves(idx);
        if (!looseCurves.empty()) fromCurves(looseCurves);
        if (inputs.empty()) return error = tr("Give Masses: closed solids (45B's Masses, or your own) or closed footprint curves."), false;
        if (inputs.size() > 2000) return error = tr("At most 2000 buildings at once (%1 given).", (long long)inputs.size()), false;
        // Card 74C3: repeat_unit (core/arch/RepeatUnit.h): a mass the style's repeat layer or its own tag repeats is
        // made into its units, each a building of its own (never grouped), placed before the context hints so rooms in
        // a row see each other.
        namespace rp = dn::arch::repeat;
        struct RepeatSet {
            rp::Spec spec;
            std::vector<size_t> units;  // indices into inputs
            std::vector<std::pair<int, int>> links;
            std::string arrange, key;
        };
        std::vector<RepeatSet> repeatSets;
        std::vector<int> repeatOf(inputs.size(), -1), unitNo(inputs.size(), 0);
        std::vector<double> unitScale(inputs.size(), 1.0);  // each unit's height against the unit's (vary_height)
        std::vector<std::string> repeatNotes;
        const size_t givenMasses = inputs.size();
        {
            const auto* st0 = styleNow();
            for (size_t i = 0; i < givenMasses; ++i) {
                const Object* src = i < massObjects.size() ? massObjects[i] : nullptr;
                static const std::vector<std::string> noTags;
                static const std::vector<std::pair<std::string, std::string>> noText;
                rp::Spec spec = rp::specFor(st0, textAttr(inputs[i].second, "repeat"), src ? src->tags : noTags, src ? src->userStrings : noText, repeatNotes);
                if (!spec.on) continue;
                if (!inputs[i].first.masses.empty() || inputs[i].first.planAt) {
                    repeatNotes.push_back("repeat: mass " + std::to_string(i + 1) + " is not an upright prism; repeat_unit takes upright masses (left as one)");
                    continue;
                }
                dn::Terrain keepT;
                const dn::Terrain* terrain = nullptr;
                if (spec.follow == "terrain" && a.ctx.model) {
                    const ON_2dPoint c = dn::urban::centroid(inputs[i].first.footprint.outer);
                    terrain = rp::terrainUnder(*a.ctx.model, c.x, c.y, keepT);
                }
                // how far one unit made in the style stands out past its mass (eaves, verandas, a wall run on)
                {
                    bld::Rules R1 = R;
                    R1.detail = "simple", R1.elementsFull = false;
                    const bld::Building one = bld::build(inputs[i].first, R1, tol);
                    const dn::urban::Obb ob = dn::urban::orientedBox(inputs[i].first.footprint.outer);
                    double reach = 0;
                    for (const bld::Piece& p : one.pieces)
                        if (p.brep)
                            for (int vi = 0; vi < p.brep->m_V.Count(); ++vi) {
                                const ON_3dPoint& q = p.brep->m_V[vi].point;
                                const double dx = q.x - ob.c.x, dy = q.y - ob.c.y;
                                const double a0 = std::fabs(dx * ob.u.x + dy * ob.u.y) - ob.hu, b0 = std::fabs(-dx * ob.u.y + dy * ob.u.x) - ob.hv;
                                reach = std::max(reach, std::max(a0, b0));
                            }
                    spec.reach = std::min(3.0, reach / unit);
                }
                const rp::Arrangement arr = rp::arrange(spec, inputs[i].first, unit, terrain);
                for (const std::string& n : arr.notes) repeatNotes.push_back("repeat: " + n);
                if (!arr.ok) {
                    repeatNotes.push_back(arr.why + " (mass " + std::to_string(i + 1) + " left as one)");
                    continue;
                }
                if (inputs.size() + arr.units.size() > 2000) return error = tr("At most 2000 buildings at once (repeat_unit asks for more)."), false;
                RepeatSet rs;
                rs.spec = spec;
                rs.arrange = spec.arrange;
                rs.links = arr.links;
                rs.key = i < hostKeys.size() && !hostKeys[i].empty() ? hostKeys[i] : "mass " + std::to_string(i + 1);
                const bld::Input original = inputs[i].first;
                const at::AttrPtr attrs = inputs[i].second;
                for (size_t k = 0; k < arr.units.size(); ++k) {
                    bld::Input in = rp::placed(original, arr.units[k]);
                    size_t at = i;
                    if (k == 0) {
                        inputs[i].first = std::move(in);
                    } else {
                        in.id = int(1000000 + inputs.size());
                        at = inputs.size();
                        inputs.push_back({std::move(in), attrs});
                        hostKeys.push_back(i < hostKeys.size() ? hostKeys[i] : std::string());
                        massGeoms.push_back(i < massGeoms.size() ? massGeoms[i] : nullptr);
                        massObjects.push_back(src);
                        repeatOf.push_back(-1), unitNo.push_back(0), unitScale.push_back(1.0);
                    }
                    repeatOf[at] = int(repeatSets.size());
                    unitNo[at] = int(k) + 1;
                    unitScale[at] = arr.units[k].heightScale;
                    rs.units.push_back(at);
                }
                repeatNotes.push_back("repeat_unit (" + std::string(spec.from.empty() ? "" : spec.from.front()) + "): " + arr.summary +
                                      (spec.link == "walkway" ? "; a covered walk between them" : ""));
                repeatSets.push_back(std::move(rs));
            }
        }
        size_t repeatedUnits = 0;
        for (const RepeatSet& rs : repeatSets) repeatedUnits += rs.units.size();
        contextHints(inputs, unit);
        // Detail: frames and mullions for a few buildings, glass only for a district (auto: up to six buildings in full).
        {
            const std::string d = words(a.in[24]);
            if (d != "auto" && d != "full" && d != "simple" && !d.empty()) return error = tr("Detail is auto, full or simple."), false;
            // card 74C3: a mass's repeated units count as the one mass up to sixteen of them
            const size_t sized = repeatedUnits > 0 && repeatedUnits <= 16 ? givenMasses : inputs.size();
            R.detail = d == "full" || ((d == "auto" || d.empty()) && sized <= 6) ? "full" : "simple";
            // Card 49B: the style's components (columns, bracket sets, tile rolls) in full only for a building or two unless
            // Detail says full: a street of them stays light.
            R.elementsFull = d == "full" || sized <= 2;
        }

        long long count = 0;
        double gfa = 0, typical = 0;
        std::vector<std::string> notes;
        bool noHost = false;  // card 50C
        // Card 65F: masses that are one building (core/arch/BuildingShape.h): the same group attribute (ArchStyle's
        // regrouped halls, or set by hand), else by the style's Group: the same 45B lot, or all of them. Each other mass
        // a building of its own, in the order given (as before).
        std::vector<std::vector<size_t>> jobs;
        {
            std::string by = R.group.by;
            std::transform(by.begin(), by.end(), by.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            std::map<std::string, size_t> where;
            for (size_t i = 0; i < inputs.size(); ++i) {
                std::string key;
                const double grp = numAttr(inputs[i].second, "group", -1), lot = numAttr(inputs[i].second, "lot", -1);
                if (grp >= 0) key = "g" + std::to_string(std::llround(grp));
                else if (by == "lot" && lot >= 0) key = "l" + std::to_string(std::llround(lot));
                else if (by == "all") key = "all";
                // Card 73D: masses of a role the style treats apart are a group of their own; card 74C1: an existing
                // mass and the new ones always.
                if (!key.empty())
                    if (const std::string role = textAttr(inputs[i].second, "role"); !role.empty())
                        if (const auto* st0 = styleNow(); (st0 && st0->get("roles")) || role == "existing" || role == "new") key += "|" + role;
                if (key.empty() || inputs[i].first.masses.size() > 0 || repeatOf[i] >= 0) {  // a free-form mass, a repeated unit: a building of its own
                    jobs.push_back({i});
                    continue;
                }
                if (auto it = where.find(key); it != where.end()) jobs[it->second].push_back(i);
                else where[key] = jobs.size(), jobs.push_back({i});
            }
        }
        // Card 74C1: an existing mass and the new parts (core/arch/MassRoles.h): the existing built first in its own
        // manner, the new ones moved by the joint, the joint's pieces made.
        namespace rl = dn::arch::roles;
        std::vector<rl::MassView> views;
        for (const auto& [in, at0] : inputs) {
            rl::MassView v;
            v.role = textAttr(at0, "role");
            v.relation = textAttr(at0, "relation");
            v.footprint = in.footprint;
            v.z0 = in.z0, v.height = in.height;
            views.push_back(std::move(v));
        }
        const rl::Plan oldNew = rl::plan(styleNow(), views, unit, tol);
        std::vector<rl::Built> builtOld;
        std::vector<rl::MassView> newViews;
        if (oldNew.on) {
            std::stable_sort(jobs.begin(), jobs.end(), [&](const std::vector<size_t>& x, const std::vector<size_t>& y) {
                return (oldNew.roleOf[x.front()] == "existing") > (oldNew.roleOf[y.front()] == "existing");
            });
            int olds = 0;
            for (size_t i = 0; i < inputs.size(); ++i)
                if (oldNew.roleOf[i] == "existing") ++olds;
                else newViews.push_back(views[i]);
            std::string line = "old and new: " + std::to_string(olds) + " existing, " + std::to_string(newViews.size()) + " new; ";
            line += oldNew.relation.empty() ? std::string("no relation (the existing built alone in its manner)")
                                            : "relation " + oldNew.relation + " (" + oldNew.relationFrom + "), joint " + oldNew.joint.type + " " +
                                                  std::to_string(oldNew.joint.size).substr(0, 4) + " m";
            notes.push_back(line);
            for (const std::string& n : oldNew.notes) notes.push_back("old and new: " + n);
        }
        std::vector<dn::json::Value> roleStyles;  // card 73D: the styles of the roles met (kept while baking)
        roleStyles.reserve(jobs.size());
        struct JobStyleReset {
            ~JobStyleReset() { tJobStyle = nullptr; }
        } jobStyleReset;
        for (size_t ji = 0; ji < jobs.size(); ++ji) {
            const size_t bi = jobs[ji].front();
            bld::Building B;
            // Card 73D: the masses of a role the style treats apart (roles.heavy, roles.light) built with it laid over.
            bld::Rules RJ = R;
            tJobStyle = nullptr;
            const std::string oldNewRole = oldNew.on ? oldNew.roleOf[bi] : std::string();  // card 74C1
            std::vector<bld::Input> jobIn;
            for (size_t k : jobs[ji]) jobIn.push_back(inputs[k].first);
            if (oldNewRole == "existing") {
                // its own manner on the rules before the style (what the node's inputs set kept)
                RJ = R0;
                RJ.types = R.types, RJ.windowComponents = R.windowComponents, RJ.walls = R.walls, RJ.panels = R.panels, RJ.ramp = R.ramp,
                RJ.rampToward = R.rampToward, RJ.facade = R.facade, RJ.curtain = R.curtain, RJ.detail = R.detail, RJ.elementsFull = R.elementsFull;
                dn::arch::style::toRules(oldNew.existing, RJ, styleSetByHand);
                tJobStyle = &oldNew.existing;
                for (bld::Input& in : jobIn) rl::prepareExisting(oldNew, in);
            } else if (oldNewRole == "new") {
                // a new mass that is also heavy or light (73D) takes that role over the new parts' style
                dn::json::Value merged;
                if (dn::arch::style::withRole(oldNew.fresh, textAttr(inputs[bi].second, "role"), merged)) {
                    roleStyles.push_back(std::move(merged));
                    tJobStyle = &roleStyles.back();
                } else {
                    tJobStyle = &oldNew.fresh;
                }
                dn::arch::style::toRules(*tJobStyle, RJ, styleSetByHand);
                for (bld::Input& in : jobIn) rl::adjustNew(oldNew, in, builtOld, notes);
            } else if (const auto* st0 = styleNow()) {
                dn::json::Value merged;
                if (dn::arch::style::withRole(*st0, textAttr(inputs[bi].second, "role"), merged)) {
                    roleStyles.push_back(std::move(merged));
                    dn::arch::style::toRules(roleStyles.back(), RJ, styleSetByHand);
                    tJobStyle = &roleStyles.back();
                }
            }
            if (oldNewRole == "new" && oldNew.relation == "inside") {
                // an insertion: the new mass as one plain solid in the new colour, no building
                B.ok = true;
                for (size_t k : jobs[ji]) {
                    bld::Piece ins = rl::insertion(oldNew, views[k]);
                    if (ins.brep) B.pieces.push_back(std::move(ins));
                }
            } else if (jobs[ji].size() == 1) {
                B = bld::build(jobIn.front(), RJ, tol);
            } else {
                std::vector<std::string> roles;
                for (size_t k : jobs[ji]) roles.push_back(textAttr(inputs[k].second, "role"));
                B = bld::shape::buildGroup(jobIn, roles, RJ, tol);
            }
            if (B.ok && oldNewRole == "existing") {
                rl::finishExisting(oldNew, jobIn.front(), B, newViews);
                for (const bld::Input& in : jobIn) builtOld.push_back(rl::builtOf(in, B));
            } else if (B.ok && oldNewRole == "new" && oldNew.relation != "inside") {
                for (const bld::Input& in : jobIn) rl::finishNew(oldNew, in, B, builtOld);
            }
            if (!B.ok) {
                const std::string w = B.why;
                if (w.rfind("Function must", 0) == 0 || w.rfind("Window must", 0) == 0 || w.rfind("Roof must", 0) == 0 || w.rfind("Balconies must", 0) == 0 ||
                    w.rfind("Unit Plans must", 0) == 0 || w.rfind("Access must", 0) == 0 || w.rfind("Facade must", 0) == 0 || w.rfind("the curtain wall's", 0) == 0 ||  // card 59F, 48D
                    w.rfind("Entry must", 0) == 0 || w.rfind("Ground must", 0) == 0 || w.rfind("Top must", 0) == 0 || w.rfind("Section must", 0) == 0 ||
                    w.rfind("the roof Edge must", 0) == 0 || w.rfind("Group must", 0) == 0 || w.rfind("the group's", 0) == 0 || w.rfind("the moves'", 0) == 0)  // card 65F
                    return error = w + ".", false;
                a.warnings.push_back(tr("Building %1: %2.", (long long)ji, w));
                continue;
            }
            for (const std::string& w : B.warnings) notes.push_back(w);
            const long long id = (long long)ji;
            // card 74C3: a repeated unit's pieces say which unit of which set
            UnitTag tag;
            const UnitTag* unitTag = nullptr;
            if (repeatOf[bi] >= 0) {
                const RepeatSet& rs = repeatSets[size_t(repeatOf[bi])];
                tag.no = unitNo[bi], tag.of = int(rs.units.size()), tag.arrange = rs.arrange, tag.set = rs.key;
                unitTag = &tag;
                // vary_height: the unit made taller or lower about its foot (its storeys kept)
                if (std::fabs(unitScale[bi] - 1) > 1e-6) {
                    ON_Xform up = ON_Xform::ScaleTransformation(ON_Plane(ON_3dPoint(0, 0, inputs[bi].first.z0), ON_3dVector::ZAxis), 1, 1, unitScale[bi]);
                    for (bld::Piece& p : B.pieces)
                        if (p.brep) p.brep->Transform(up);
                }
            }
            for (bld::Piece& p : B.pieces) {
                if (!p.brep) continue;
                if (p.component) {  // card 50C: a window as a component, on Windows
                    const bld::Piece::Component& c = *p.component;
                    const std::string host = bi < hostKeys.size() ? hostKeys[bi] : std::string();
                    const ON_Geometry* massGeom = bi < massGeoms.size() ? massGeoms[bi] : nullptr;
                    if (!host.empty() || massGeom) {  // its host's id, or (computed away from the model) its geometry
                        dn::json::Value sizes = dn::json::Value::object();
                        sizes.set("width", dn::json::Value::number(c.w));
                        sizes.set("height", dn::json::Value::number(c.h));
                        dn::place::markPending(*p.brep, host, c.type, sizes, c.frame, c.w, c.h, c.wall, host.empty() ? massGeom : nullptr);
                    } else {
                        noHost = true;
                    }
                    a.out[18].push_back(pieceValue(p, id, int(B.storeys.size()), oldNewRole, 0, unitTag));
                    continue;
                }
                const size_t port = p.part == bld::Part::Slab      ? 0
                                    : p.part == bld::Part::Wall    ? 1
                                    : p.part == bld::Part::Glass   ? 2
                                    : p.part == bld::Part::Frame   ? 3
                                    : p.part == bld::Part::Balcony ? 4
                                    : p.part == bld::Part::Canopy  ? 5
                                    : p.part == bld::Part::Roof    ? 6
                                    : p.part == bld::Part::Core    ? 7
                                    : p.part == bld::Part::Partition ? 15
                                    : p.part == bld::Part::Stair   ? 16
                                    : p.part == bld::Part::Unit    ? 17
                                    : p.part == bld::Part::Site    ? 19  // card 74C4
                                                                   : 8;
                // card 74C1: the joint's pieces (and a wrap's glazed skin) carry the joint's size
                const bool jointPiece = !oldNewRole.empty() && rl::isJointKind(p.kind);
                const double jointSize = jointPiece || (oldNewRole == "new" && oldNew.relation == "wrap" && p.part == bld::Part::Glass) ? oldNew.joint.size : 0.0;
                a.out[port].push_back(pieceValue(p, id, int(B.storeys.size()), jointPiece ? std::string("joint") : oldNewRole, jointSize, unitTag));
            }
            ++count;
            gfa += B.gfa;
            a.out[11].push_back(Value::number(B.height));
            a.out[12].push_back(Value::integer((long long)B.storeys.size()));
            if (typical == 0 && B.storeys.size() > 1) typical = B.storeys[1].height;
            else if (typical == 0 && !B.storeys.empty()) typical = B.storeys[0].height;
        }
        // Card 74C3: each repeated set's covered walk (with the set's first unit's building), and what was repeated.
        for (const RepeatSet& rs : repeatSets) {
            if (rs.spec.link != "walkway" || rs.units.size() < 2) continue;
            std::vector<bld::Input> placedIn;
            for (size_t i : rs.units) placedIn.push_back(inputs[i].first);
            std::vector<bld::Piece> walk = rp::walkway(rs.spec, placedIn, rs.links, unit);
            long long id = 0;
            for (size_t ji = 0; ji < jobs.size(); ++ji)
                if (jobs[ji].front() == rs.units.front()) id = (long long)ji;
            UnitTag tag;
            tag.no = 0, tag.of = int(rs.units.size()), tag.arrange = rs.arrange, tag.set = rs.key;
            for (bld::Piece& p : walk) {
                const size_t port = p.part == bld::Part::Slab ? 0 : p.part == bld::Part::Roof ? 6 : 1;
                a.out[port].push_back(pieceValue(p, id, 1, {}, 0, &tag));
            }
            if (walk.empty()) repeatNotes.push_back("repeat: no covered walk could join the units (each would cross another unit)");
        }
        for (const std::string& n : repeatNotes) a.warnings.push_back(n);
        std::sort(notes.begin(), notes.end());
        notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
        for (const std::string& n : notes) a.warnings.push_back(n);
        if (noHost)
            a.warnings.push_back(tr("Windows As components: some masses are footprints (curves), so their windows are baked as plain geometry; "
                                    "give solid masses to have the windows placed on them."));
        a.out[9].push_back(Value::integer(count));
        a.out[10].push_back(Value::number(gfa));
        a.out[13].push_back(Value::number(typical));
        // Metre: a typed length's unit in model units (the view handles scale Bay Width and Setback Depth by it).
        a.out[14].push_back(Value::number(lengths().legacy ? unit : lengths().typed));
        return true;
    };
    addKindDescription(k.key,
                       QT_TRANSLATE_NOOP("DNURBS", "Masses (closed solids, or footprint curves with a height) made into buildings by rule: storeys (ground, typical, top heights), slabs, cores along the plan's middle line, facades in bays with windows by function and orientation (punched, French with balconies, curtain wall, ribbon, shopfront), canopies, a setback, parapets and a flat or 45A roof. Each part on its own output, layer and group, per storey, carrying building, storey, part, function, and per face orientation, facing, facade and bay. Homes are split into flats (Unit Plans auto: in full detail): inner walls with doors on a corridor (double-loaded in deep slabs, single-loaded along the north of shallow ones) or a lobby round a tower's core, stairs in the cores; each flat a volume on Flats with its number (unit 501: storey 5, unit 1), area and storey. Lengths in the model's units (Metre=1: typed in metres); 0 means by the function, -1 the default"));
    // Card 46A: lengths in the model's units, defaults in metres (Lengths.h).
    withLengths(k, {LengthMode::Metres,
                    {{"Ground Height", -1, 1, 2.2, 30, "a storey"},
                     {"Typical Height", -1, 1, 2.2, 30, "a storey"},
                     {"Top Height", -1, 1, 2.2, 30, "a storey"},
                     {"Slab", 0.3, 1, 0, 2, "a slab"},
                     {"Core Spacing", 36, 1, 3, 0, "cores"},
                     {"Bay Width", -1, 1, 0.6, 60, "a bay"},
                     {"Sill", 0.9, 1, 0, 3, "a sill"},
                     {"Wall", 0.3, 1, 0, 2, "a wall"},
                     {"Balcony Depth", 1.5, 1, 0, 10, "a balcony"},
                     {"Canopy Depth", 2.0, 1, 0, 20, "a canopy"},
                     {"Setback Depth", 3, 1, 0, 100, "a setback"},
                     {"Parapet", 1.1, 1, 0, 10, "a parapet"},
                     {"Flat Area", -1, 2},
                     {"Corridor", 1.6, 1, 0.9, 4, "a corridor"}}});
    withStyleInput(k);  // card 49A: Style (after Metre and the 46E inputs: old graphs keep their wires)
    // Card 50C (after Style: old graphs keep their wires): parts (as before: windows in Frames and Glass) or components
    // (each window on Windows, baked as a component placed on its mass: ArchSet Type= changes it afterwards).
    k.inputs.push_back(in("Windows As", Type::Text, text("parts")));
    {
        InputSections secs = inputSections(k.key);
        secs.push_back({"Windows As", QT_TRANSLATE_NOOP("DNURBS", "Windows as components")});
        setInputSections(k.key, secs);
    }
    k.outputs.push_back(out("Windows", Type::Geometry));
    k.outputs.push_back(out("Site", Type::Geometry));  // card 74C4: pools, paths, name walls, posts, sunken rings (after Windows: old graphs keep their wires)
    // Card 59C (after Windows As: old graphs keep their wires).
    k.inputs.push_back(in("Walls", Type::Text, text("true")));
    k.inputs.push_back(in("Panels", Type::Text, text("flat")));
    k.inputs.push_back(in("Ramp", Type::Number, num(0)));
    k.inputs.push_back(in("Ramp Toward", Type::Text, text("N")));
    {
        InputSections secs = inputSections(k.key);
        secs.push_back({"Walls", QT_TRANSLATE_NOOP("DNURBS", "On a free mass")});
        setInputSections(k.key, secs);
    }
    // Card 59F (after Ramp Toward: old graphs keep their wires): the curtain wall.
    k.inputs.push_back(in("Facade", Type::Text, text("auto")));
    k.inputs.push_back(in("Curtain Module", Type::Number, num(-1)));
    k.inputs.push_back(in("Curtain System", Type::Text, text("unitized")));
    k.inputs.push_back(in("Fins", Type::Number, num(0)));
    k.inputs.push_back(in("Double Skin", Type::Boolean, boolean(false)));
    k.inputs.push_back(in("Curtain Grid", Type::Text, text("auto")));
    k.inputs.push_back(in("Planarize", Type::Boolean, boolean(false)));
    k.inputs.push_back(in("Division", Type::Text, text("module")));  // card 48D
    k.inputs.push_back(in("Dynamic Root", Type::Text, text("auto")));
    k.inputs.push_back(in("Armature", Type::Text, text("basic")));
    k.inputs.push_back(in("Dynamic Pick", Type::Text, text("")));
    k.inputs.push_back(in("Mullion Width", Type::Number, num(0)));  // after Dynamic Pick: old graphs keep their wires
    {
        InputSections secs = inputSections(k.key);
        secs.push_back({"Facade", QT_TRANSLATE_NOOP("DNURBS", "Curtain wall")});
        setInputSections(k.key, secs);
    }
    buildingChoices(k);  // the user, 2026-11-29: fixed values picked from a list, not typed
    return k;
}

[[maybe_unused]] const bool kBuildingAdded = addKindSource([] { return std::vector<NodeKind>{buildingKind()}; });

}  // namespace

}  // namespace dn::nodes::kindlib
