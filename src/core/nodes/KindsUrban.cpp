// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45B (docs/commands/procedural_architecture.md, 45B): street blocks, road surfaces, lot subdivision and building
// footprints by rule, in the node library's Architecture category (group Urban). The geometry is core/UrbanPlan.h;
// these nodes read curves, give closed polylines, meshes and solids carrying attributes (43A) that the next node and
// card 45C read: blocks carry `block`, `area` and a point attribute `front` (the edge from that point faces a road);
// lots `lot`, `block`, `area`, `frontage`, `depth`, `orientation`, `facing`, `corner`, `interior` and `front`;
// footprints `footprint`, `lot`, `block`, `type`, `storeys`, `height`, `area`, `gfa`, `coverage`, `far`.
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/Meshing.h"
#include "core/SolidOrientation.h"
#include "core/Tr.h"
#include "core/UrbanPlan.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::urban;
namespace at = dn::nodes::attr;

constexpr const char* kCat = "Architecture";
constexpr const char* kGroup = "Urban";

[[maybe_unused]] const char* const kUrbanWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Architecture"), QT_TRANSLATE_NOOP("DNURBS", "Urban"),
    QT_TRANSLATE_NOOP("DNURBS", "Street Blocks"), QT_TRANSLATE_NOOP("DNURBS", "Road Surfaces"),
    QT_TRANSLATE_NOOP("DNURBS", "Subdivide Lots"), QT_TRANSLATE_NOOP("DNURBS", "Lot Footprints"),
    QT_TRANSLATE_NOOP("DNURBS", "Roads"), QT_TRANSLATE_NOOP("DNURBS", "Widths"), QT_TRANSLATE_NOOP("DNURBS", "Site"),
    QT_TRANSLATE_NOOP("DNURBS", "Min Area"), QT_TRANSLATE_NOOP("DNURBS", "Blocks"), QT_TRANSLATE_NOOP("DNURBS", "Centre Lines"),
    QT_TRANSLATE_NOOP("DNURBS", "Areas"), QT_TRANSLATE_NOOP("DNURBS", "Pavement"), QT_TRANSLATE_NOOP("DNURBS", "Kerb Radius"),
    QT_TRANSLATE_NOOP("DNURBS", "Carriageway"), QT_TRANSLATE_NOOP("DNURBS", "Pavements"), QT_TRANSLATE_NOOP("DNURBS", "Kerbs"),
    QT_TRANSLATE_NOOP("DNURBS", "Method"), QT_TRANSLATE_NOOP("DNURBS", "Frontage"), QT_TRANSLATE_NOOP("DNURBS", "Min Frontage"),
    QT_TRANSLATE_NOOP("DNURBS", "Depth"), QT_TRANSLATE_NOOP("DNURBS", "Target Area"), QT_TRANSLATE_NOOP("DNURBS", "Seed"),
    QT_TRANSLATE_NOOP("DNURBS", "Lots"), QT_TRANSLATE_NOOP("DNURBS", "Mean Area"), QT_TRANSLATE_NOOP("DNURBS", "Corner Lots"),
    QT_TRANSLATE_NOOP("DNURBS", "Type"), QT_TRANSLATE_NOOP("DNURBS", "Front"), QT_TRANSLATE_NOOP("DNURBS", "Side"),
    QT_TRANSLATE_NOOP("DNURBS", "Rear"), QT_TRANSLATE_NOOP("DNURBS", "Coverage"), QT_TRANSLATE_NOOP("DNURBS", "FAR"),
    QT_TRANSLATE_NOOP("DNURBS", "Min Storeys"), QT_TRANSLATE_NOOP("DNURBS", "Max Storeys"), QT_TRANSLATE_NOOP("DNURBS", "Storey Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Tower"), QT_TRANSLATE_NOOP("DNURBS", "Footprints"), QT_TRANSLATE_NOOP("DNURBS", "Masses"),
    QT_TRANSLATE_NOOP("DNURBS", "Buildable"), QT_TRANSLATE_NOOP("DNURBS", "GFA"), QT_TRANSLATE_NOOP("DNURBS", "Count"),
};

// ---- curves in and out

// Douglas-Peucker on an open run of points.
void decimate(const std::vector<ON_3dPoint>& p, size_t a, size_t b, double tol, std::vector<unsigned char>& keep)
{
    if (b <= a + 1) return;
    const ON_3dVector d = p[b] - p[a];
    const double l = d.Length();
    double worst = -1;
    size_t wi = a;
    for (size_t i = a + 1; i < b; ++i) {
        const ON_3dVector e = p[i] - p[a];
        const double off = l > 0 ? ON_CrossProduct(d, e).Length() / l : e.Length();
        if (off > worst) worst = off, wi = i;
    }
    if (worst > tol) {
        keep[wi] = 1;
        decimate(p, a, wi, tol, keep);
        decimate(p, wi, b, tol, keep);
    }
}

// A curve's points in the plane (polylines exactly, other curves sampled within 2 cm), whether it is closed, and its z.
bool pointsOf(const ON_Curve& c, std::vector<Pt>& out, bool& closed, double& z)
{
    out.clear();
    ON_SimpleArray<ON_3dPoint> poly;
    std::vector<ON_3dPoint> pts;
    if (c.IsPolyline(&poly) >= 2) {
        for (int i = 0; i < poly.Count(); ++i) pts.push_back(poly[i]);
    } else {
        const ON_Interval dom0 = c.Domain();
        double length = 0;
        ON_3dPoint prev = c.PointAt(dom0.Min());
        for (int i = 1; i <= 256; ++i) {
            const ON_3dPoint q = c.PointAt(dom0.ParameterAt(i / 256.0));
            length += q.DistanceTo(prev);
            prev = q;
        }
        if (!(length > 0) || !std::isfinite(length)) return false;
        const int n = std::clamp(int(std::ceil(length / 0.25)), 32, 20000);
        const ON_Interval dom = c.Domain();
        std::vector<ON_3dPoint> dense;
        for (int i = 0; i <= n; ++i) dense.push_back(c.PointAt(dom.ParameterAt(double(i) / n)));
        std::vector<unsigned char> keep(dense.size(), 0);
        keep.front() = keep.back() = 1;
        decimate(dense, 0, dense.size() - 1, 0.02, keep);
        for (size_t i = 0; i < dense.size(); ++i)
            if (keep[i]) pts.push_back(dense[i]);
    }
    if (pts.size() < 2) return false;
    closed = c.IsClosed() || pts.front().DistanceTo(pts.back()) < 1e-9;
    if (closed && pts.size() > 2 && pts.front().DistanceTo(pts.back()) < 1e-9) pts.pop_back();
    z = pts.front().z;
    for (const ON_3dPoint& q : pts) out.push_back(Pt(q.x, q.y));
    return true;
}

std::shared_ptr<at::Attributes> detail(std::shared_ptr<const at::Attributes> base, const char* name, const Value& v, at::AType type)
{
    auto col = at::makeColumn(name, at::Domain::Detail, type, 1, &v);
    return (base ? base : std::make_shared<at::Attributes>())->with(col);
}

struct Attr {
    const char* name;
    Value v;
    at::AType type;
};

Value withAttrs(Value g, const std::vector<Attr>& attrs, const std::vector<unsigned char>* front = nullptr)
{
    std::shared_ptr<const at::Attributes> a = at::attributesOf(g);
    for (const Attr& x : attrs) a = detail(a, x.name, x.v, x.type);
    if (front) {
        const ON_Geometry* geo = geometryOf(g);
        const size_t n = geo ? at::elementCount(*geo, at::Domain::Point) : 0;
        if (n > 0) {
            auto col = at::makeColumn("front", at::Domain::Point, at::AType::Integer, n);
            for (size_t i = 0; i < n; ++i) col->ints[i] = front->empty() ? 0 : (*front)[i % front->size()];
            a = (a ? a : std::make_shared<at::Attributes>())->with(col);
        }
    }
    return at::withAttributes(g, a);
}

Value ringCurve(const Ring& r, double z)
{
    ON_3dPointArray pts;
    for (const Pt& p : r) pts.Append(ON_3dPoint(p.x, p.y, z));
    if (!r.empty()) pts.Append(ON_3dPoint(r[0].x, r[0].y, z));
    return geometry(std::make_unique<ON_PolylineCurve>(pts));
}

Value regionMesh(const Region& g, double z)
{
    std::vector<ON_2dPoint> outer(g.outer.begin(), g.outer.end());
    std::vector<std::vector<ON_2dPoint>> holes;
    for (const Ring& h : g.holes) holes.emplace_back(h.begin(), h.end());
    std::vector<ON_2dPoint> pts;
    const auto tris = dn::triangulatePolygon(outer, holes, pts);
    auto m = std::make_unique<ON_Mesh>(int(tris.size()), int(pts.size()), true, false);
    for (const ON_2dPoint& p : pts) m->SetVertex(m->VertexCount(), ON_3dPoint(p.x, p.y, z));
    for (const auto& t : tris) m->SetTriangle(m->FaceCount(), t[0], t[1], t[2]);
    for (int i = 0; i < m->VertexCount(); ++i) m->SetVertexNormal(i, ON_3dVector(0, 0, 1));
    m->ComputeFaceNormals();
    return geometry(std::move(m));
}

// A flat surface (a trimmed plane, the holes as inner loops); a mesh when that cannot be made.
Value regionSurface(const Region& g, double z)
{
    ON_Plane plane = ON_Plane::World_xy;
    plane.origin = ON_3dPoint(0, 0, z);
    plane.UpdateEquation();
    auto loop = [&](const Ring& r) {
        ON_SimpleArray<ON_Curve*> c;
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt& a = r[i];
            const Pt& b = r[(i + 1) % r.size()];
            c.Append(new ON_LineCurve(ON_3dPoint(a.x, a.y, z), ON_3dPoint(b.x, b.y, z)));
        }
        return c;
    };
    ON_SimpleArray<ON_Curve*> outer = loop(g.outer);
    ON_Brep* b = ON_BrepTrimmedPlane(plane, outer, false);
    if (!b) {
        for (int i = 0; i < outer.Count(); ++i) delete outer[i];
        return regionMesh(g, z);
    }
    for (const Ring& hole : g.holes) {
        ON_SimpleArray<ON_Curve*> in = loop(hole);
        if (!b->NewPlanarFaceLoop(0, ON_BrepLoop::inner, in, false))
            for (int i = 0; i < in.Count(); ++i) delete in[i];
    }
    return geometry(b);
}

// A closed solid: the region extruded up by h.
Value regionSolid(const Region& g, double z, double h)
{
    ON_Plane plane = ON_Plane::World_xy;
    plane.origin = ON_3dPoint(0, 0, z);
    plane.UpdateEquation();
    auto loop = [&](const Ring& r) {
        ON_SimpleArray<ON_Curve*> c;
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt& a = r[i];
            const Pt& b = r[(i + 1) % r.size()];
            c.Append(new ON_LineCurve(ON_3dPoint(a.x, a.y, z), ON_3dPoint(b.x, b.y, z)));
        }
        return c;
    };
    ON_SimpleArray<ON_Curve*> outer = loop(g.outer);
    ON_Brep* b = ON_BrepTrimmedPlane(plane, outer, false);
    if (!b) {
        for (int i = 0; i < outer.Count(); ++i) delete outer[i];
        return {};
    }
    for (const Ring& hole : g.holes) {
        ON_SimpleArray<ON_Curve*> in = loop(hole);
        if (!b->NewPlanarFaceLoop(0, ON_BrepLoop::inner, in, false))
            for (int i = 0; i < in.Count(); ++i) delete in[i];
    }
    const ON_LineCurve path(ON_3dPoint(0, 0, z), ON_3dPoint(0, 0, z + h));
    if (!ON_BrepExtrude(*b, path, true)) {
        delete b;
        return {};
    }
    // Card 45G: ON_BrepExtrude's solid came out inside out (the base's normal up) while SolidOrientation() said it was
    // outward, so window points of the sunlight analysis sat inside the masses (0 h everywhere). Judge it by the
    // signed volume of its mesh instead.
    orientSolidOutward(*b);
    return geometry(b);
}

// The width each road has: its own `width` attribute, else Widths (repeated round).
double widthOf(const Value& v, const Data& widths, size_t i)
{
    if (const at::AttrPtr a = at::attributesOf(v))
        if (const at::Column* c = a->find("width"); c && c->domain == at::Domain::Detail && c->size() == 1) {
            const double w = c->numberAt(0);
            if (w > 0) return w;
        }
    if (widths.empty()) return 20;
    const Value& w = widths[i % widths.size()];
    if (const double* d = w.asNumber()) return *d;
    if (const long long* k = w.asInteger()) return double(*k);
    return 20;
}

struct RoadsIn {
    std::vector<Road> roads;
    Ring site;
    double z = 0;
    bool any = false;
};

bool readRoads(RunArgs& a, size_t roadsIn, size_t widthsIn, size_t siteIn, RoadsIn& r, std::string& error)
{
    const Data roads = withoutEmpty(a, roadsIn, "Roads");
    for (size_t i = 0; i < roads.size(); ++i) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(roads[i]));
        if (!c) {
            a.warnings.push_back(tr("Roads item %1 is not a curve; it is left out.", (long long)i));
            continue;
        }
        Road road;
        double z = 0;
        if (!pointsOf(*c, road.pts, road.closed, z)) continue;
        if (!r.any) r.z = z, r.any = true;
        road.width = widthOf(roads[i], a.in[widthsIn], i);
        if (!lengths().legacy && road.width > 0 && road.width < 2) {
            // Card 46A: the run is in metres here; say it in the model's units.
            const Lengths& L = lengths();
            const double typed = road.width * L.model / L.typed;
            return error = tr("Road width %1: the model is in %2, so that is too narrow for a road (%3 m; at least 2 m). Did you mean %1 m = %4? (Or set Metre=1 to type metres.)",
                              toText(Value::number(typed)), lengthUnitWord(L.model), toText(Value::number(road.width)), toText(Value::number(typed * L.model))),
                   false;
        }
        if (!(road.width > 0) || road.width > 1000) return error = tr("A road width must be above 0 and at most 1000. The street-block nodes (urban.*) work in metres: in a millimetre model scale the roads by 0.001 (Scale) and the results back by 1000."), false;
        r.roads.push_back(std::move(road));
    }
    if (r.roads.empty()) return error = tr("Give Roads: centre line curves (a width each in Widths)."), false;
    if (!a.in[siteIn].empty()) {
        const ON_Curve* c = ON_Curve::Cast(geometryOf(a.in[siteIn]));
        bool closed = false;
        double z = 0;
        std::vector<Pt> pts;
        if (!c || !pointsOf(*c, pts, closed, z) || !closed || pts.size() < 3) return error = tr("Site must be a closed curve."), false;
        r.site = pts;
    }
    for (const Road& road : r.roads)
        for (const Pt& p : road.pts)
            if (std::fabs(p.x) > 1e7 || std::fabs(p.y) > 1e7) return error = tr("The roads are too far from the origin (beyond 10 000 km)."), false;
    return true;
}

// A block or lot curve read back: its ring (counterclockwise), the `front` flags per edge and its z.
bool readRing(const Value& v, Ring& ring, std::vector<unsigned char>& front, double& z)
{
    const ON_Curve* c = ON_Curve::Cast(geometryOf(v));
    if (!c) return false;
    bool closed = false;
    if (!pointsOf(*c, ring, closed, z) || !closed || ring.size() < 3) return false;
    front.clear();
    if (const at::AttrPtr a = at::attributesOf(v))
        if (const at::Column* col = a->find("front"); col && col->domain == at::Domain::Point && col->size() >= ring.size())
            for (size_t i = 0; i < ring.size(); ++i) front.push_back(col->numberAt(i) != 0 ? 1 : 0);
    if (signedArea(ring) < 0) {
        std::reverse(ring.begin(), ring.end());
        if (front.size() == ring.size()) {
            const size_t n = front.size();
            std::vector<unsigned char> f(n);
            for (size_t i = 0; i < n; ++i) f[(2 * n - 2 - i) % n] = front[i];
            front = f;
        }
    }
    return true;
}

long long intAttr(const Value& v, const char* name, long long fallback)
{
    if (const at::AttrPtr a = at::attributesOf(v))
        if (const at::Column* c = a->find(name); c && c->domain == at::Domain::Detail && c->size() == 1) return (long long)std::llround(c->numberAt(0));
    return fallback;
}

double bearingOf(const ON_2dVector& f)
{
    double b = std::atan2(f.x, f.y) * 180 / ON_PI;
    if (b < 0) b += 360;
    return std::fabs(b) < 1e-9 ? 0 : b;
}

// Card 46A: the street-block nodes run in metres (their tolerances and corner merges are metres); in another model
// the geometry goes in scaled to metres and comes back scaled, with these attributes (lengths, areas).
const std::vector<std::pair<std::string, int>> kUrbanAttributes = {{"width", 1}, {"area", 2}, {"frontage", 1}, {"depth", 1}, {"height", 1}, {"gfa", 2}};

// ---- the kinds

NodeKind blocksKind()
{
    NodeKind k = kind("urban.blocks", "Street Blocks", kCat);
    k.group = kGroup;
    k.inputs = {whole("Roads", Type::Geometry), whole("Widths", Type::Number, num(20)), maybe(in("Site", Type::Geometry)), in("Min Area", Type::Number, num(40))};
    k.outputs = {out("Blocks", Type::Geometry), out("Centre Lines", Type::Geometry), out("Count", Type::Integer), out("Areas", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        RoadsIn r;
        if (!readRoads(a, 0, 1, 2, r, error)) return false;
        const BlocksResult b = blocksFromRoads(r.roads, r.site, std::max(0.0, number(a.in[3])));
        for (const std::string& n : b.notes) a.warnings.push_back(n);
        for (const Block& blk : b.blocks) {
            Value c = ringCurve(blk.shape.outer, r.z);
            c = withAttrs(c,
                          {{"block", Value::integer(blk.id), at::AType::Integer},
                           {"area", Value::number(blk.shape.area()), at::AType::Number},
                           {"holes", Value::integer((long long)blk.shape.holes.size()), at::AType::Integer}},
                          &blk.front);
            a.out[0].push_back(c);
            a.out[3].push_back(Value::number(blk.shape.area()));
        }
        for (const Road& road : b.roads) {
            ON_3dPointArray pts;
            for (const Pt& p : road.pts) pts.Append(ON_3dPoint(p.x, p.y, r.z));
            if (road.closed) pts.Append(ON_3dPoint(road.pts[0].x, road.pts[0].y, r.z));
            a.out[1].push_back(withAttrs(geometry(std::make_unique<ON_PolylineCurve>(pts)), {{"width", Value::number(road.width), at::AType::Number}}));
        }
        a.out[2].push_back(Value::integer((long long)b.blocks.size()));
        if (b.blocks.empty()) a.warnings.push_back(tr("The roads enclose no block (give a Site, or roads that close round an area)."));
        return true;
    };
    withLengths(k, {LengthMode::WorkInMetres, {{"Widths", 20, 1, 2, 1000, "a road"}, {"Min Area", 40, 2}}, kUrbanAttributes, {{"Areas", 2}}});  // card 46A
    return k;
}

NodeKind roadsKind()
{
    NodeKind k = kind("urban.roads", "Road Surfaces", kCat);
    k.group = kGroup;
    k.inputs = {whole("Roads", Type::Geometry), whole("Widths", Type::Number, num(20)), maybe(in("Site", Type::Geometry)),
                in("Pavement", Type::Number, num(3.5)), in("Kerb Radius", Type::Number, num(9))};
    k.outputs = {out("Carriageway", Type::Geometry), out("Pavements", Type::Geometry), out("Kerbs", Type::Geometry), out("Blocks", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        RoadsIn r;
        if (!readRoads(a, 0, 1, 2, r, error)) return false;
        const BlocksResult b = blocksFromRoads(r.roads, r.site);
        double pave = std::max(0.0, number(a.in[3])), radius = std::max(0.0, number(a.in[4]));
        double narrow = 1e300;
        for (const Road& road : b.roads) narrow = std::min(narrow, road.width);
        if (pave > narrow * 0.45) {
            a.warnings.push_back(tr("Pavement %1 is too wide for a %2 road; %3 is used.", toText(Value::number(pave)), toText(Value::number(narrow)), toText(Value::number(narrow * 0.45))));
            pave = narrow * 0.45;
        }
        const RoadSurfaces s = roadSurfaces(b, r.site, pave, radius);
        for (const Region& g : s.carriageway) a.out[0].push_back(withAttrs(regionSurface(g, r.z), {{"surface", Value::text("carriageway"), at::AType::Text}}));
        for (size_t i = 0; i < s.pavements.size(); ++i)
            a.out[1].push_back(withAttrs(regionSurface(s.pavements[i], r.z),
                                         {{"surface", Value::text("pavement"), at::AType::Text}, {"block", Value::integer((long long)i), at::AType::Integer}}));
        for (size_t i = 0; i < s.kerbs.size(); ++i)
            a.out[2].push_back(withAttrs(ringCurve(s.kerbs[i], r.z), {{"block", Value::integer((long long)i), at::AType::Integer}}));
        for (const Block& blk : b.blocks)
            a.out[3].push_back(withAttrs(ringCurve(blk.shape.outer, r.z),
                                         {{"block", Value::integer(blk.id), at::AType::Integer}, {"area", Value::number(blk.shape.area()), at::AType::Number}},
                                         &blk.front));
        return true;
    };
    withLengths(k, {LengthMode::WorkInMetres, {{"Widths", 20, 1, 2, 1000, "a road"}, {"Pavement", 3.5, 1, 0, 50, "a pavement"}, {"Kerb Radius", 9, 1, 0, 200, "a kerb"}}, kUrbanAttributes, {}});  // card 46A
    return k;
}

NodeKind lotsKind()
{
    NodeKind k = kind("urban.lots", "Subdivide Lots", kCat);
    k.group = kGroup;
    k.inputs = {whole("Blocks", Type::Geometry),      in("Method", Type::Text, text("perimeter")), in("Frontage", Type::Number, num(24)),
                in("Min Frontage", Type::Number, num(14)), in("Depth", Type::Number, num(32)),        in("Target Area", Type::Number, num(900)),
                in("Seed", Type::Integer, integer(1))};
    k.outputs = {out("Lots", Type::Geometry), out("Count", Type::Integer), out("Mean Area", Type::Number), out("Corner Lots", Type::Integer),
                 out("Areas", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        LotParams p;
        if (!readLotMethod(words(a.in[1]), p.method))
            return error = tr("Method must be perimeter (lots along every street, corner lots at the corners), rows (two rows back to back along the block) or split (halved again and again)."),
                   false;
        p.frontage = number(a.in[2]), p.minFrontage = number(a.in[3]), p.depth = number(a.in[4]), p.targetArea = number(a.in[5]);
        p.seed = integerOf(a.in[6]);
        for (const double v : {p.frontage, p.depth, p.targetArea})
            if (!(v > 0) || !std::isfinite(v)) return error = tr("Frontage, Depth and Target Area must be above 0."), false;
        if (p.minFrontage < 0 || !std::isfinite(p.minFrontage)) return error = tr("Min Frontage must be 0 or more."), false;
        if (p.minFrontage > p.frontage) {
            a.warnings.push_back(tr("Min Frontage is above Frontage; Frontage is used."));
            p.minFrontage = p.frontage;
        }
        const Data blocks = withoutEmpty(a, 0, "Blocks");
        long long count = 0, corners = 0;
        double total = 0;
        std::vector<std::string> notes;
        for (size_t i = 0; i < blocks.size(); ++i) {
            Block b;
            double z = 0;
            if (!readRing(blocks[i], b.shape.outer, b.front, z)) {
                a.warnings.push_back(tr("Blocks item %1 is not a closed curve; it is left out.", (long long)i));
                continue;
            }
            if (b.front.size() != b.shape.outer.size()) b.front.assign(b.shape.outer.size(), 1);  // drawn by hand: every edge on a street
            b.id = int(intAttr(blocks[i], "block", (long long)i));
            // A block's size against the lots asked for: at most 20 000 lots.
            const double est = b.shape.area() / std::max(1.0, std::min(p.targetArea, p.frontage * p.depth) * 0.25);
            if (est > 20000) return error = tr("Block %1 would make more than 20 000 lots: make Frontage, Depth or Target Area larger.", (long long)b.id), false;
            for (const Lot& l : subdivideBlock(b, p, &notes)) {
                Value c = ringCurve(l.shape.outer, z);
                const double depth = l.frontage > 0 ? l.area / l.frontage : 0;
                c = withAttrs(c,
                              {{"lot", Value::integer(count), at::AType::Integer},
                               {"block", Value::integer(l.block), at::AType::Integer},
                               {"area", Value::number(l.area), at::AType::Number},
                               {"frontage", Value::number(l.frontage), at::AType::Number},
                               {"depth", Value::number(depth), at::AType::Number},
                               {"orientation", Value::number(l.interior ? 0 : bearingOf(l.facing)), at::AType::Number},
                               {"facing", Value::vector(ON_3dVector(l.facing.x, l.facing.y, 0)), at::AType::Vector},
                               {"corner", Value::integer(l.corner ? 1 : 0), at::AType::Integer},
                               {"interior", Value::integer(l.interior ? 1 : 0), at::AType::Integer}},
                              &l.front);
                a.out[0].push_back(c);
                a.out[4].push_back(Value::number(l.area));
                ++count;
                corners += l.corner ? 1 : 0;
                total += l.area;
            }
        }
        std::sort(notes.begin(), notes.end());
        notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
        for (const std::string& n : notes) a.warnings.push_back(n);
        a.out[1].push_back(Value::integer(count));
        a.out[2].push_back(Value::number(count ? total / double(count) : 0));
        a.out[3].push_back(Value::integer(corners));
        return true;
    };
    withLengths(k, {LengthMode::WorkInMetres, {{"Frontage", 24, 1, 2, 2000, "a lot"}, {"Min Frontage", 14, 1, 0, 2000, "a lot"}, {"Depth", 32, 1, 2, 2000, "a lot"}, {"Target Area", 900, 2}}, kUrbanAttributes, {{"Mean Area", 2}, {"Areas", 2}}});  // card 46A
    return k;
}

NodeKind footprintsKind()
{
    NodeKind k = kind("urban.footprints", "Lot Footprints", kCat);
    k.group = kGroup;
    k.inputs = {whole("Lots", Type::Geometry),          in("Type", Type::Text, text("auto")),      in("Front", Type::Number, num(3)),
                in("Side", Type::Number, num(0)),         in("Rear", Type::Number, num(8)),          in("Coverage", Type::Number, num(0.5)),
                in("FAR", Type::Number, num(2.5)),          in("Min Storeys", Type::Integer, integer(2)), in("Max Storeys", Type::Integer, integer(18)),
                in("Storey Height", Type::Number, num(3.2)), in("Depth", Type::Number, num(14)),       in("Tower", Type::Number, num(26))};
    k.outputs = {out("Footprints", Type::Geometry), out("Masses", Type::Geometry), out("Buildable", Type::Geometry), out("Count", Type::Integer),
                 out("GFA", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        FootprintParams p;
        p.type = words(a.in[1]);
        p.front = number(a.in[2]), p.side = number(a.in[3]), p.rear = number(a.in[4]);
        p.coverage = number(a.in[5]), p.far = number(a.in[6]);
        p.minStoreys = int(std::clamp<long long>(integerOf(a.in[7]), 1, 500));
        p.maxStoreys = int(std::clamp<long long>(integerOf(a.in[8]), 1, 500));
        p.storeyHeight = number(a.in[9]), p.depth = number(a.in[10]), p.tower = number(a.in[11]);
        for (const double v : {p.front, p.side, p.rear})
            if (v < 0 || !std::isfinite(v)) return error = tr("Setbacks (Front, Side, Rear) must be 0 or more."), false;
        if (!(p.coverage > 0) || p.coverage > 1) return error = tr("Coverage must be above 0 and at most 1 (0.45 is 45%)."), false;
        if (!(p.far > 0) || !std::isfinite(p.far)) return error = tr("FAR must be above 0."), false;
        if (!(p.storeyHeight > 0) || !(p.depth > 0) || !(p.tower > 0)) return error = tr("Storey Height, Depth and Tower must be above 0."), false;
        const Data lots = withoutEmpty(a, 0, "Lots");
        if (lots.size() > 20000) return error = tr("At most 20 000 lots (%1 given).", (long long)lots.size()), false;
        long long count = 0, none = 0;
        double gfa = 0;
        std::string firstWhy;
        for (size_t i = 0; i < lots.size(); ++i) {
            Ring ring;
            std::vector<unsigned char> front;
            double z = 0;
            if (!readRing(lots[i], ring, front, z)) {
                a.warnings.push_back(tr("Lots item %1 is not a closed curve; it is left out.", (long long)i));
                continue;
            }
            if (intAttr(lots[i], "interior", 0)) continue;  // the open inside of a block stays open
            Footprint f;
            std::string why;
            if (!footprintForLot(Region{ring, {}}, front, intAttr(lots[i], "corner", 0) != 0, p, f, why)) {
                if (why.rfind("unknown", 0) == 0) return error = why, false;
                if (firstWhy.empty()) firstWhy = why;
                ++none;
                continue;
            }
            const double lotArea = std::fabs(signedArea(ring));
            const long long lot = intAttr(lots[i], "lot", (long long)i), block = intAttr(lots[i], "block", 0);
            const std::vector<Attr> attrs = {{"footprint", Value::integer(count), at::AType::Integer},
                                             {"lot", Value::integer(lot), at::AType::Integer},
                                             {"block", Value::integer(block), at::AType::Integer},
                                             {"type", Value::text(f.type), at::AType::Text},
                                             {"storeys", Value::integer(f.storeys), at::AType::Integer},
                                             {"height", Value::number(f.height), at::AType::Number},
                                             {"area", Value::number(f.area), at::AType::Number},
                                             {"gfa", Value::number(f.gfa), at::AType::Number},
                                             {"coverage", Value::number(lotArea > 0 ? f.area / lotArea : 0), at::AType::Number},
                                             {"far", Value::number(lotArea > 0 ? f.gfa / lotArea : 0), at::AType::Number}};
            a.out[0].push_back(withAttrs(ringCurve(f.shape.outer, z), attrs));
            for (const Ring& h : f.shape.holes) {
                std::vector<Attr> ha = attrs;
                ha.push_back({"hole", Value::integer(1), at::AType::Integer});
                a.out[0].push_back(withAttrs(ringCurve(h, z), ha));
            }
            const Value solid = regionSolid(f.shape, z, f.height);
            if (!solid.empty()) a.out[1].push_back(withAttrs(solid, attrs));
            a.out[2].push_back(withAttrs(ringCurve(f.buildable.outer, z), {{"lot", Value::integer(lot), at::AType::Integer}}));
            ++count;
            gfa += f.gfa;
        }
        if (none > 0) a.warnings.push_back(tr("%1 lot(s) got no building: %2.", none, firstWhy));
        a.out[3].push_back(Value::integer(count));
        a.out[4].push_back(Value::number(gfa));
        return true;
    };
    withLengths(k, {LengthMode::WorkInMetres, {{"Front", 3, 1, 0, 500, "a setback"}, {"Side", -1, 1, 0, 500, "a setback"}, {"Rear", 8, 1, 0, 500, "a setback"}, {"Storey Height", 3.2, 1, 2, 30, "a storey"}, {"Depth", 14, 1, 2, 500, "a building"}, {"Tower", 26, 1, 2, 500, "a tower"}}, kUrbanAttributes, {{"GFA", 2}}});  // card 46A
    return k;
}

const bool kDescribed = [] {
    addKindDescription("urban.blocks",
                       QT_TRANSLATE_NOOP("DNURBS", "The blocks between roads: each road a centre line with its width (Widths, or the curve's width attribute), inside a Site curve when given; ends near another road join it, ends near the site edge run out of it. Each block carries block, area and a front point attribute (the edge from that point faces a road)"));
    addKindDescription("urban.roads",
                       QT_TRANSLATE_NOOP("DNURBS", "Road surfaces from the same centre lines: the carriageway, a pavement round every block and the kerb lines, the kerb corners at junctions rounded to Kerb Radius"));
    addKindDescription("urban.lots",
                       QT_TRANSLATE_NOOP("DNURBS", "Blocks cut into lots: perimeter (lots Depth deep along every street, Frontage wide, a corner lot at each corner, a large inside kept open), rows (two rows back to back) or split (halved again and again to Target Area); lots narrower than Min Frontage join a neighbour. Each lot carries lot, block, area, frontage, depth, orientation, facing, corner and interior"));
    addKindDescription("urban.footprints",
                       QT_TRANSLATE_NOOP("DNURBS", "A building footprint on each lot by rule: set back Front, Side and Rear, a slab, point tower, perimeter block, L or the whole buildable area (Type auto picks by the lot's size, shape and corner), shrunk to Coverage, storeys from FAR; footprints and masses carry type, storeys, height, area and gfa"));
    return true;
}();

[[maybe_unused]] const bool kUrbanAdded = addKindSource([] { return std::vector<NodeKind>{blocksKind(), roadsKind(), lotsKind(), footprintsKind()}; });

}  // namespace

}  // namespace dn::nodes::kindlib
