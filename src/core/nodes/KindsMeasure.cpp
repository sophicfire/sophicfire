// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44C (docs/commands/nodes_attributes.md, "测量场"): measure fields as attributes. Each node measures something at
// every point (face, corner, edge, or the whole) of a geometry and gives the geometry back with the values written on
// those elements, plus the values as a list: the distance to another geometry, the distance along the surface from
// sources, the wall's thickness, the curvature, how many viewpoints see each element, how much each faces the sun, a
// point or a direction, and each element's own size. The work is in MeasureFields.h (all cores, the same numbers as one).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Shadows.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/MeasureFields.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;
namespace ms = dn::nodes::measure;

constexpr const char* kCat = "Attributes";

GeomPtr inputGeometry(RunArgs& a, std::string& error)
{
    const Value* v = a.in[0].empty() ? nullptr : &a.in[0][0];
    const auto* g = v ? v->asGeometry() : nullptr;
    if (!g || !*g) {
        error = tr("Geometry takes a mesh, SubD, surface, polysurface, curve or point cloud.");
        return nullptr;
    }
    return *g;
}

bool domainIn(const Data& d, Domain def, Domain& dom, std::string& error)
{
    const std::string w = words(d);
    if (w.empty()) {
        dom = def;
        return true;
    }
    const auto r = readDomain(w);
    if (!r) {
        error = tr("Domain is point, face, corner, edge or whole, not \"%1\".", w);
        return false;
    }
    dom = *r;
    return true;
}

std::string nameIn(const Data& d, const std::string& fallback)
{
    std::string n = words(d);
    while (!n.empty() && (n.front() == ' ' || n.front() == '@')) n.erase(n.begin());
    while (!n.empty() && n.back() == ' ') n.pop_back();
    return n.empty() ? fallback : n;
}

std::vector<GeomPtr> geometries(const Data& d)
{
    std::vector<GeomPtr> out;
    for (const Value& v : d)
        if (const auto* g = v.asGeometry(); g && *g) out.push_back(*g);
    return out;
}

std::vector<ON_3dPoint> points(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d) {
        if (const ON_3dPoint* p = v.asPoint()) out.push_back(*p);
        else if (const auto* g = v.asGeometry(); g && *g) {
            if (const ON_Point* pt = ON_Point::Cast(g->get())) out.push_back(pt->point);
            else if (const ON_PointCloud* pc = ON_PointCloud::Cast(g->get()))
                for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
        }
    }
    return out;
}

std::string hoursText(double h)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", h);
    return b;
}

ms::Common commonOf(RunArgs& a)
{
    ms::Common c;
    c.cancel = a.ctx.cancel;
    return c;
}

// The geometry with these columns written on it (each replacing an attribute of its name).
Value written(const GeomPtr& g, const std::vector<std::shared_ptr<Column>>& cols)
{
    AttrPtr base = attributesOf(g);
    std::shared_ptr<const Attributes> cur = base ? base : std::make_shared<Attributes>();
    for (const auto& c : cols) cur = cur->with(c);
    return Value::geometry(withAttributes(bareGeometry(g), cur));
}

std::shared_ptr<Column> numbers(const std::string& name, Domain d, const std::vector<double>& v)
{
    auto c = makeColumn(name, d, AType::Number, v.size());
    c->num = v;
    return c;
}

void listOut(Data& out, const std::vector<double>& v)
{
    out.reserve(out.size() + v.size());
    for (double x : v) out.push_back(Value::number(x));
}

Port listPort(const char* name, Type t)
{
    Port p = out(name, t);
    p.list = true;
    return p;
}

bool failed(RunArgs& a, std::string& error, const std::string& why)
{
    if (a.ctx.cancel && a.ctx.cancel->load()) return error = tr("Stopped."), false;
    error = why;
    return false;
}

std::vector<NodeKind> measureKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("measure.distance", "Distance Field", kCat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("point")), whole("Target", Type::Geometry),
                    in("Signed", Type::Boolean, boolean(true)), in("Name", Type::Text, text("distance"))};
        k.outputs = {out("Geometry", Type::Geometry), listPort("Values", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const GeomPtr g = inputGeometry(a, error);
            Domain d;
            if (!g || !domainIn(a.in[1], Domain::Point, d, error)) return false;
            const std::vector<GeomPtr> targets = geometries(a.in[2]);
            if (targets.empty()) return error = tr("Target is empty: give the geometry to measure the distance to."), false;
            std::vector<double> v;
            std::vector<ON_3dVector> at;
            std::string why;
            if (!ms::distanceTo(g, d, targets, yes(a.in[3]), v, &at, why, commonOf(a))) return failed(a, error, tr("Distance Field: %1", why));
            const std::string name = nameIn(a.in[4], "distance");
            auto cp = makeColumn(name + "_point", d, AType::Vector, at.size());
            cp->vec = at;
            a.out[0].push_back(written(g, {numbers(name, d, v), cp}));
            listOut(a.out[1], v);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The distance from each point (face ...) of a geometry to the target geometry, written as an attribute (distance, negative inside a closed target, and distance_point, the nearest point)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("measure.geodesic", "Distance Along Surface", kCat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("point")), maybe(whole("Sources", Type::Point)),
                    maybe(in("Source Group", Type::Text)), in("Name", Type::Text, text("geodesic"))};
        k.outputs = {out("Geometry", Type::Geometry), listPort("Values", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const GeomPtr g = inputGeometry(a, error);
            Domain d;
            if (!g || !domainIn(a.in[1], Domain::Point, d, error)) return false;
            const std::vector<ON_3dPoint> src = points(a.in[2]);
            std::vector<unsigned char> flags;
            const std::string group = nameIn(a.in[3], "");
            if (!group.empty()) {
                const AttrPtr at = attributesOf(g);
                const Column* c = at ? at->find(group) : nullptr;
                if (!c || !c->isGroup()) return error = tr("Source Group: the geometry has no group \"%1\".", group), false;
                // the group's elements as points: on its own domain
                std::vector<ON_3dPoint> pos = elementPositions(*bareGeometry(g), c->domain);
                if (c->domain == d) flags = c->flag;
                else {
                    std::vector<ON_3dPoint> extra;
                    for (size_t i = 0; i < pos.size() && i < c->flag.size(); ++i)
                        if (c->flag[i]) extra.push_back(pos[i]);
                    std::vector<ON_3dPoint> all = src;
                    all.insert(all.end(), extra.begin(), extra.end());
                    std::vector<double> v;
                    std::string why;
                    if (!ms::geodesicFrom(g, d, all, nullptr, v, why, commonOf(a))) return failed(a, error, tr("Distance Along Surface: %1", why));
                    a.out[0].push_back(written(g, {numbers(nameIn(a.in[4], "geodesic"), d, v)}));
                    listOut(a.out[1], v);
                    return true;
                }
            }
            if (src.empty() && flags.empty()) return error = tr("Give Sources (points) or a Source Group to measure from."), false;
            std::vector<double> v;
            std::string why;
            if (!ms::geodesicFrom(g, d, src, flags.empty() ? nullptr : &flags, v, why, commonOf(a)))
                return failed(a, error, tr("Distance Along Surface: %1", why));
            if (std::any_of(v.begin(), v.end(), [](double x) { return x < 0; }))
                a.warnings.push_back(tr("Some elements are on parts of the surface the sources do not reach (their value is -1)."));
            a.out[0].push_back(written(g, {numbers(nameIn(a.in[4], "geodesic"), d, v)}));
            listOut(a.out[1], v);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The shortest distance along the surface (geodesic, by fast marching on its triangles) from source points or a group, written on each point (face ...) as an attribute (geodesic)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("measure.thickness", "Thickness Field", kCat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("point")), in("Max Distance", Type::Number, num(0)),
                    in("Name", Type::Text, text("thickness"))};
        k.outputs = {out("Geometry", Type::Geometry), listPort("Values", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const GeomPtr g = inputGeometry(a, error);
            Domain d;
            if (!g || !domainIn(a.in[1], Domain::Point, d, error)) return false;
            std::vector<double> v;
            std::string why;
            if (!ms::thickness(g, d, std::max(0.0, number(a.in[2])), v, why, commonOf(a))) return failed(a, error, tr("Thickness Field: %1", why));
            if (std::any_of(v.begin(), v.end(), [](double x) { return x < 0; }))
                a.warnings.push_back(tr("Some elements meet nothing straight through the object (their value is -1): is it closed?"));
            a.out[0].push_back(written(g, {numbers(nameIn(a.in[3], "thickness"), d, v)}));
            listOut(a.out[1], v);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "How thick the wall is at each point (face ...) of a closed object, straight in along the normal to the far side, written as an attribute (thickness)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("measure.curvature", "Curvature Field", kCat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("point")), in("Prefix", Type::Text, text(""))};
        k.outputs = {out("Geometry", Type::Geometry), listPort("Mean", Type::Number), listPort("Gaussian", Type::Number), listPort("Max", Type::Number),
                     listPort("Min", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const GeomPtr g = inputGeometry(a, error);
            Domain d;
            if (!g || !domainIn(a.in[1], Domain::Point, d, error)) return false;
            ms::Curvature c;
            std::string why;
            if (!ms::curvature(g, d, c, why, commonOf(a))) return failed(a, error, tr("Curvature Field: %1", why));
            const std::string p = nameIn(a.in[2], "");
            a.out[0].push_back(written(g, {numbers(p + "mean_curvature", d, c.mean), numbers(p + "gaussian_curvature", d, c.gauss),
                                           numbers(p + "max_curvature", d, c.kmax), numbers(p + "min_curvature", d, c.kmin)}));
            listOut(a.out[1], c.mean), listOut(a.out[2], c.gauss), listOut(a.out[3], c.kmax), listOut(a.out[4], c.kmin);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Mean, Gaussian and the two principal curvatures at each point (face ...), written as attributes (mean_curvature, gaussian_curvature, max_curvature, min_curvature); exact on surfaces, discrete on meshes"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("measure.visibility", "Visibility Field", kCat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("face")), whole("Viewpoints", Type::Point),
                    maybe(whole("Obstacles", Type::Geometry)), in("Self Blocks", Type::Boolean, boolean(true)),
                    in("Facing Only", Type::Boolean, boolean(true)), in("Max Distance", Type::Number, num(0)), in("Name", Type::Text, text("visibility"))};
        k.outputs = {out("Geometry", Type::Geometry), listPort("Fraction", Type::Number), listPort("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const GeomPtr g = inputGeometry(a, error);
            Domain d;
            if (!g || !domainIn(a.in[1], Domain::Face, d, error)) return false;
            const std::vector<ON_3dPoint> vp = points(a.in[2]);
            if (vp.empty()) return error = tr("Viewpoints is empty: give the points the geometry is seen from."), false;
            std::vector<long long> cnt;
            std::vector<double> fr;
            std::string why;
            if (!ms::visibility(g, d, vp, geometries(a.in[3]), yes(a.in[4]), yes(a.in[5]), std::max(0.0, number(a.in[6])), cnt, fr, why, commonOf(a)))
                return failed(a, error, tr("Visibility Field: %1", why));
            const std::string name = nameIn(a.in[7], "visibility");
            auto cc = makeColumn(name + "_count", d, AType::Integer, cnt.size());
            cc->ints = cnt;
            a.out[0].push_back(written(g, {numbers(name, d, fr), cc}));
            listOut(a.out[1], fr);
            for (long long x : cnt) a.out[2].push_back(Value::integer(x));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "How many of the viewpoints see each face (point ...) past the obstacles, written as attributes (visibility, the share of the viewpoints, and visibility_count)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("measure.facing", "Facing Field", kCat);
        k.inputs = {in("Geometry", Type::Geometry),
                    in("Domain", Type::Text, text("face")),
                    in("Towards", Type::Text, text("sun")),
                    in("Direction", Type::Vector, vector(0, -1, 0)),
                    in("Target", Type::Point, point(0, 0, 0)),
                    in("Month", Type::Integer, integer(6)),
                    in("Day", Type::Integer, integer(21)),
                    in("Hour", Type::Number, num(12)),
                    in("Latitude", Type::Number, num(30)),
                    in("Longitude", Type::Number, num(120)),
                    in("Time Zone", Type::Number, num(8)),
                    in("Name", Type::Text, text("facing"))};
        k.outputs = {out("Geometry", Type::Geometry), listPort("Values", Type::Number), out("Way", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            const GeomPtr g = inputGeometry(a, error);
            Domain d;
            if (!g || !domainIn(a.in[1], Domain::Face, d, error)) return false;
            std::string mode = words(a.in[2]);
            std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
            ON_3dVector way = vectorOf(a.in[3]);
            bool towardsPoint = false;
            if (mode.empty() || mode == "sun") {
                dn::ShadowSettings s;
                s.month = int(std::clamp<long long>(integerOf(a.in[5]), 1, 12));
                s.day = int(std::clamp<long long>(integerOf(a.in[6]), 1, 31));
                s.hours = number(a.in[7]);
                s.latitude = number(a.in[8]), s.longitude = number(a.in[9]), s.timeZone = number(a.in[10]);
                const auto sun = dn::sunDirection(s);
                if (!sun) return error = tr("The sun is below the horizon at that time (month %1, day %2, %3 h).", std::to_string(s.month), std::to_string(s.day), hoursText(s.hours)), false;
                way = *sun;
            } else if (mode == "point" || mode == "target") {
                towardsPoint = true;
            } else if (mode != "direction" && mode != "view" && mode != "landscape") {
                return error = tr("Towards is sun, point or direction, not \"%1\".", mode), false;
            }
            std::vector<double> v;
            std::string why;
            if (!ms::facing(g, d, way, pointOf(a.in[4]), towardsPoint, v, why, commonOf(a))) return failed(a, error, tr("Facing Field: %1", why));
            const std::string name = nameIn(a.in[11], "facing");
            std::vector<double> deg(v.size());
            for (size_t i = 0; i < v.size(); ++i) deg[i] = std::acos(v[i]) * 180.0 / ON_PI;
            a.out[0].push_back(written(g, {numbers(name, d, v), numbers(name + "_angle", d, deg)}));
            listOut(a.out[1], v);
            if (!towardsPoint) a.out[2].push_back(Value::vector(way));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "How much each face (point ...) faces the sun at a time, a target point or a direction (the cosine: 1 straight at it, 0 side on, -1 away), written as attributes (facing, facing_angle in degrees)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("measure.size", "Element Size", kCat);
        k.inputs = {in("Geometry", Type::Geometry), in("Domain", Type::Text, text("face")), maybe(in("Name", Type::Text))};
        k.outputs = {out("Geometry", Type::Geometry), listPort("Values", Type::Number), out("Total", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const GeomPtr g = inputGeometry(a, error);
            Domain d;
            if (!g || !domainIn(a.in[1], Domain::Face, d, error)) return false;
            std::vector<double> v;
            std::string why;
            if (!ms::sizes(g, d, v, why)) return error = tr("Element Size: %1", why), false;
            const bool length = d == Domain::Edge || (d == Domain::Detail && ON_Curve::Cast(bareGeometry(g).get()));
            a.out[0].push_back(written(g, {numbers(nameIn(a.in[2], length ? "length" : "area"), d, v)}));
            listOut(a.out[1], v);
            double total = 0;
            for (double x : v) total += x;
            a.out[2].push_back(Value::number(total));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Each element's own size written as an attribute: a face's area, an edge's length, a point's share of the area round it, the whole's area (a curve's length)"));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool measureKindsAdded = addKindSource([] { return measureKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
