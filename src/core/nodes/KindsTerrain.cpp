// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45D (docs/commands/procedural_architecture.md, "45D 地形"): terrain as node kinds in the Architecture category.
// A terrain travels between nodes as the batch-15 terrain mesh (core/Terrain.h: a quad grid marked as a terrain, so a
// baked one is sculpted and painted like any other) carrying point attributes height, slope (degrees) and aspect
// (degrees clockwise from north, -1 where flat); a node that changes heights gives them again and keeps the other point
// attributes (a mask, cutfill). The work is in core/TerrainField.h.
#include <algorithm>
#include <memory>
#include <functional>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>

#include "core/AnalysisCode.h"
#include "core/Interrupt.h"
#include "core/Terrain.h"
#include "core/TerrainField.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;
namespace tf = dn::tfield;

constexpr const char* kCat = "Architecture";

Port listPort(const char* name, Type t)
{
    Port p = out(name, t);
    p.list = true;
    return p;
}

std::shared_ptr<Column> numbers(const std::string& name, Domain d, const std::vector<double>& v)
{
    auto c = makeColumn(name, d, AType::Number, v.size());
    c->num = v;
    return c;
}

// The terrain an input holds (a terrain mesh, with or without attributes).
std::optional<Terrain> terrainIn(const Data& d, std::string& error, AttrPtr* attrs = nullptr)
{
    const Value* v = d.empty() ? nullptr : &d[0];
    const auto* g = v ? v->asGeometry() : nullptr;
    if (!g || !*g) {
        error = tr("Terrain is empty: give a terrain (from Terrain Plane, Terrain from Contours, Points or Mesh).");
        return std::nullopt;
    }
    auto t = terrainOf(**g);
    if (!t) {
        error = tr("Terrain takes a terrain; a plain mesh becomes one through Terrain from Mesh.");
        return std::nullopt;
    }
    if (attrs) *attrs = attributesOf(*g);
    return t;
}

// The terrain as a value: its mesh with height, slope and aspect on its points (and the point and whole attributes of
// `keep` that still fit, `extra` added).
Value terrainValue(const Terrain& t, const AttrPtr& keep = nullptr, const std::vector<std::shared_ptr<Column>>& extra = {})
{
    auto mesh = std::make_shared<ON_Mesh>(terrainMesh(t));
    std::vector<double> slope, aspect;
    tf::slopeAspect(t, slope, aspect);
    std::shared_ptr<const Attributes> cur = std::make_shared<Attributes>();
    const size_t n = t.z.size();
    if (keep)
        for (const ColumnPtr& c : keep->columns) {
            if (!c || c->name == "height" || c->name == "slope" || c->name == "aspect") continue;
            if ((c->domain == Domain::Point && c->size() == n) || c->domain == Domain::Detail) cur = cur->with(c);
        }
    cur = cur->with(numbers("height", Domain::Point, t.z));
    cur = cur->with(numbers("slope", Domain::Point, slope));
    cur = cur->with(numbers("aspect", Domain::Point, aspect));
    for (const auto& c : extra) cur = cur->with(c);
    return Value::geometry(withAttributes(GeomPtr(mesh), cur));
}

std::vector<const ON_Curve*> curvesIn(const Data& d, std::vector<GeomPtr>& keep)
{
    std::vector<const ON_Curve*> out;
    for (const Value& v : d)
        if (const auto* g = v.asGeometry(); g && *g)
            if (const ON_Curve* c = ON_Curve::Cast(g->get())) {
                keep.push_back(*g);
                out.push_back(c);
            }
    return out;
}

std::vector<ON_3dPoint> pointsIn(const Data& d)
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

std::vector<ON_2dPoint> outline2d(const ON_Polyline& pl)
{
    std::vector<ON_2dPoint> o;
    for (int k = 0; k < pl.Count(); ++k) o.emplace_back(pl[k].x, pl[k].y);
    if (o.size() > 1 && o.front().DistanceTo(o.back()) < 1e-9) o.pop_back();
    return o;
}

Value curveValue(const ON_Polyline& pl) { return geometry(std::make_unique<ON_PolylineCurve>(pl)); }

// Card 40G: numbers that would make nonsense (not finite, or beyond 1e12) refused with the input's name.
bool sane(RunArgs& a, std::initializer_list<std::pair<size_t, const char*>> inputs, std::string& error)
{
    for (const auto& [i, name] : inputs) {
        if (i >= a.in.size()) continue;
        for (const Value& v : a.in[i])
            if (const double* d = v.asNumber(); d && (!std::isfinite(*d) || std::fabs(*d) > 1e12)) {
                error = tr("%1 must be a finite number.", name);
                return false;
            }
    }
    return true;
}

bool stoppedRun(RunArgs& a) { return (a.ctx.cancel && a.ctx.cancel->load()) || dn::interrupted(); }

bool positive(double v, const char* what, std::string& error)
{
    if (std::isfinite(v) && v > 0) return true;
    error = tr("%1 must be more than 0.", what);
    return false;
}

tf::FitSettings fitSettings(RunArgs& a, size_t cell, size_t margin, int tension)
{
    tf::FitSettings s;
    s.cell = number(a.in[cell]);
    s.margin = number(a.in[margin]);
    if (tension >= 0) s.tension = number(a.in[size_t(tension)]);
    s.cancel = a.ctx.cancel;
    return s;
}

bool built(RunArgs& a, std::string& error, std::optional<Terrain> t, const std::string& why, const char* who)
{
    if (!t) {
        if (stoppedRun(a)) return error = tr("Stopped."), false;
        error = tr("%1: %2", who, tr(why.c_str()));  // the core says it in English; translated when it is a known sentence
        return false;
    }
    a.out[0].push_back(terrainValue(*t));
    return true;
}

std::vector<NodeKind> terrainKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("terrain.plane", "Terrain Plane", kCat);
        k.inputs = {in("Corner", Type::Point, point(0, 0, 0)), in("Width", Type::Number, num(100)), in("Length", Type::Number, num(100)),
                    in("Cell", Type::Number, num(1)), in("Height", Type::Number, num(0)), in("Grade", Type::Number, num(0)),
                    in("Direction", Type::Number, num(0))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Width"}, {2, "Length"}, {3, "Cell"}, {4, "Height"}, {5, "Grade"}, {6, "Direction"}}, error)) return false;
            const ON_3dPoint c = pointOf(a.in[0]);
            if (farOut(c)) return error = tr("Corner is too far out."), false;
            if (!positive(number(a.in[1]), "Width", error) || !positive(number(a.in[2]), "Length", error) || !positive(number(a.in[3]), "Cell", error))
                return false;
            std::string why;
            auto t = tf::plane(c.x, c.y, number(a.in[1]), number(a.in[2]), number(a.in[3]), number(a.in[4]), number(a.in[5]), number(a.in[6]), &why);
            return built(a, error, std::move(t), why, "Terrain Plane");
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A rectangle of ground from its corner, Cell apart, Height high at its middle and rising Grade (rise over run) towards Direction (degrees from north): the start of a hillside (add Terrain Noise)"));
        withLengths(k, {LengthMode::Model, {{"Width", 100, 1, 0, 0, "a terrain"}, {"Length", 100, 1, 0, 0, "a terrain"}, {"Cell", 1, 1, 0.05, 0, "a terrain cell"}, {"Height"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.from_contours", "Terrain from Contours", kCat);
        k.inputs = {whole("Curves", Type::Geometry), in("Cell", Type::Number, num(1)), in("Margin", Type::Number, num(0)),
                    in("Tension", Type::Number, num(0.25))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Cell"}, {2, "Margin"}, {3, "Tension"}}, error)) return false;
            std::vector<GeomPtr> keep;
            const auto curves = curvesIn(a.in[0], keep);
            if (curves.empty()) return error = tr("Curves is empty: give contour curves, each at its own height."), false;
            if (!positive(number(a.in[1]), "Cell", error)) return false;
            std::string why;
            auto t = tf::fromContours(curves, fitSettings(a, 1, 2, 3), &why);
            return built(a, error, std::move(t), why, "Terrain from Contours");
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Ground through contour curves (each at its height): the smoothest surface that passes through them, as a grid Cell apart over their extent (plus Margin)"));
        withLengths(k, {LengthMode::Model, {{"Cell", 1, 1, 0.05, 0, "a terrain cell"}, {"Margin"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.from_points", "Terrain from Points", kCat);
        k.inputs = {whole("Points", Type::Point), in("Cell", Type::Number, num(1)), in("Margin", Type::Number, num(0)),
                    in("Tension", Type::Number, num(0))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Cell"}, {2, "Margin"}, {3, "Tension"}}, error)) return false;
            const auto pts = pointsIn(a.in[0]);
            if (pts.size() < 3) return error = tr("Points: at least 3 survey points are needed."), false;
            if (!positive(number(a.in[1]), "Cell", error)) return false;
            std::string why;
            auto t = tf::fromPoints(pts, fitSettings(a, 1, 2, 3), &why);
            return built(a, error, std::move(t), why, "Terrain from Points");
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Ground through survey points (spot heights): the smoothest surface through them, as a grid Cell apart over their extent (plus Margin)"));
        withLengths(k, {LengthMode::Model, {{"Cell", 1, 1, 0.05, 0, "a terrain cell"}, {"Margin"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.from_mesh", "Terrain from Mesh", kCat);
        k.inputs = {in("Mesh", Type::Geometry), in("Cell", Type::Number, num(1)), in("Margin", Type::Number, num(0))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Cell"}, {2, "Margin"}}, error)) return false;
            const ON_Geometry* g = geometryOf(a.in[0]);
            const ON_Mesh* m = ON_Mesh::Cast(g);
            if (!m) return error = tr("Mesh takes a mesh (a scanned or imported ground)."), false;
            if (!positive(number(a.in[1]), "Cell", error)) return false;
            std::string why;
            auto t = tf::fromMesh(*m, fitSettings(a, 1, 2, -1), &why);
            return built(a, error, std::move(t), why, "Terrain from Mesh");
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A mesh seen from above as a terrain grid Cell apart: each point takes the mesh's highest point over it, holes filled smoothly"));
        withLengths(k, {LengthMode::Model, {{"Cell", 1, 1, 0.05, 0, "a terrain cell"}, {"Margin"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.noise", "Terrain Noise", kCat);
        k.inputs = {in("Terrain", Type::Geometry), in("Amplitude", Type::Number, num(2)), in("Wavelength", Type::Number, num(40)),
                    in("Octaves", Type::Integer, integer(4)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Amplitude"}, {2, "Wavelength"}}, error)) return false;
            AttrPtr keep;
            auto t = terrainIn(a.in[0], error, &keep);
            if (!t) return false;
            if (!positive(number(a.in[2]), "Wavelength", error)) return false;
            tf::addNoise(*t, number(a.in[1]), number(a.in[2]), int(integerOf(a.in[3])), unsigned(integerOf(a.in[4])));
            a.out[0].push_back(terrainValue(*t, keep));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Rolling ups and downs added to a terrain: about Amplitude high, Wavelength across, Octaves layers of finer detail; the same Seed gives the same ground"));
        withLengths(k, {LengthMode::Model, {{"Amplitude", 2}, {"Wavelength", 40, 1, 0.1, 0, "a hill"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.smooth", "Terrain Smooth", kCat);
        k.inputs = {in("Terrain", Type::Geometry), in("Passes", Type::Integer, integer(4)), in("Strength", Type::Number, num(1))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{2, "Strength"}}, error)) return false;
            AttrPtr keep;
            auto t = terrainIn(a.in[0], error, &keep);
            if (!t) return false;
            const long long passes = integerOf(a.in[1]);
            if (passes < 0 || passes > 500) return error = tr("Passes is 0 to 500."), false;
            tf::smooth(*t, int(passes), number(a.in[2]));
            a.out[0].push_back(terrainValue(*t, keep));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A terrain smoothed: each pass blurs it over about one cell; Strength (0 to 1) blends from the old ground"));
        withLengths(k, {LengthMode::Model, {}});  // card 46A (the same Metre input as the other terrain nodes)
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.terrace", "Terrain Terrace", kCat);
        k.inputs = {in("Terrain", Type::Geometry), in("Step", Type::Number, num(1)), in("Sharpness", Type::Number, num(1)),
                    in("Base", Type::Number, num(0))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Step"}, {2, "Sharpness"}, {3, "Base"}}, error)) return false;
            AttrPtr keep;
            auto t = terrainIn(a.in[0], error, &keep);
            if (!t || !positive(number(a.in[1]), "Step", error)) return false;
            tf::terrace(*t, number(a.in[1]), number(a.in[2]), number(a.in[3]));
            a.out[0].push_back(terrainValue(*t, keep));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A terrain stepped into terraces every Step in height (from Base): flat treads and short eased risers; Sharpness 0 leaves the ground as it was, 1 full terraces"));
        withLengths(k, {LengthMode::Model, {{"Step", 1, 1, 0.01, 0, "a terrace"}, {"Base"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.grade", "Grade Pads", kCat);
        k.inputs = {in("Terrain", Type::Geometry), whole("Pads", Type::Geometry), maybe(whole("Levels", Type::Number)),
                    in("Cut Slope", Type::Number, num(1.5)), in("Fill Slope", Type::Number, num(2)),
                    in("Balance", Type::Text, text("each"))};  // 46E: each pad its own cut and fill, or all together
        k.outputs = {out("Terrain", Type::Geometry), out("Cut", Type::Number), out("Fill", Type::Number), listPort("Levels", Type::Number),
                     listPort("Pads", Type::Geometry), listPort("Slope Edges", Type::Geometry),
                     // 46E (after the old ones): what each pad moved, and the shift a together balance found
                     listPort("Pad Cut", Type::Number), listPort("Pad Fill", Type::Number), out("Shift", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{2, "Levels"}, {3, "Cut Slope"}, {4, "Fill Slope"}}, error)) return false;
            AttrPtr keep;
            auto t = terrainIn(a.in[0], error, &keep);
            if (!t) return false;
            std::vector<GeomPtr> hold;
            const auto curves = curvesIn(a.in[1], hold);
            if (curves.empty()) return error = tr("Pads is empty: give closed curves, the outlines of the level areas."), false;
            const double cutR = number(a.in[3]), fillR = number(a.in[4]);
            if (!std::isfinite(cutR) || !std::isfinite(fillR) || cutR < 0 || fillR < 0)
                return error = tr("Cut Slope and Fill Slope are horizontal over vertical (2 = 1:2), 0 or more."), false;
            std::vector<double> levels;
            for (const Value& v : a.in[2])
                if (const double* d = v.asNumber()) levels.push_back(*d);
            std::string balance = words(a.in[5]);
            std::transform(balance.begin(), balance.end(), balance.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (balance.empty()) balance = "each";
            if (balance != "each" && balance != "together")
                return error = tr("Balance is each (every pad its own cut and fill) or together (one shift for all the pads), not \"%1\".", balance), false;
            std::vector<tf::Pad> pads;
            for (size_t i = 0; i < curves.size(); ++i) {
                if (!curves[i]->IsClosed()) return error = tr("Pads: curve %1 is not closed.", int(i) + 1), false;
                tf::Pad p;
                p.outline = outline2d(tf::curvePolyline(*curves[i], 0));
                if (p.outline.size() < 3) return error = tr("Pads: curve %1 has no area.", int(i) + 1), false;
                if (levels.empty()) p.balance = true;
                else p.level = levels[std::min(i, levels.size() - 1)];
                pads.push_back(std::move(p));
            }
            tf::GradeSettings gs;
            gs.cutRatio = cutR, gs.fillRatio = fillR;
            // Together: Levels keep their steps between the pads (empty: each at the ground under it), one shift balances all.
            gs.together = balance == "together";
            std::vector<double> dz;
            const Terrain before = *t;
            const auto res = tf::grade(*t, pads, gs, &dz);
            double cut = 0, fill = 0;
            tf::volumes(before, *t, cut, fill);
            a.out[0].push_back(terrainValue(*t, keep, {numbers("cutfill", Domain::Point, dz)}));
            a.out[1].push_back(Value::number(cut));
            a.out[2].push_back(Value::number(fill));
            for (size_t i = 0; i < res.size(); ++i) {
                a.out[6].push_back(Value::number(res[i].cut));
                a.out[7].push_back(Value::number(res[i].fill));
            }
            a.out[8].push_back(Value::number(gs.together ? tf::lastTogetherShift() : 0.0));
            for (size_t i = 0; i < res.size(); ++i) {
                a.out[3].push_back(Value::number(res[i].level));
                ON_Polyline pl;
                for (const ON_2dPoint& p : pads[i].outline) pl.Append(ON_3dPoint(p.x, p.y, res[i].level));
                pl.Append(pl[0]);
                a.out[4].push_back(curveValue(pl));
            }
            // where the slopes meet the old ground: the edge of the changed ground (a tenth of a cell's worth of height)
            // (inside a pad counts as changed: its own cut / fill boundary is not a slope edge)
            std::vector<double> mag(dz.size());
            for (size_t i = 0; i < dz.size(); ++i) mag[i] = std::fabs(dz[i]);
            for (const tf::Pad& p : pads) {
                ON_BoundingBox pb;
                for (const ON_2dPoint& q : p.outline) pb.Set(ON_3dPoint(q.x, q.y, 0), true);
                const int i0 = std::max(0, int(std::floor((pb.m_min.x - t->x0) / t->dx))), i1 = std::min(t->nx - 1, int(std::ceil((pb.m_max.x - t->x0) / t->dx)));
                const int j0 = std::max(0, int(std::floor((pb.m_min.y - t->y0) / t->dy))), j1 = std::min(t->ny - 1, int(std::ceil((pb.m_max.y - t->y0) / t->dy)));
                for (int j = j0; j <= j1; ++j)
                    for (int i = i0; i <= i1; ++i)
                        if (tf::insidePolygon(p.outline, t->x0 + i * t->dx, t->y0 + j * t->dy)) mag[t->index(i, j)] = 1e9;
            }
            const double eps = 0.02;
            for (const ON_Polyline& pl : tf::fieldLines(*t, mag, eps)) a.out[5].push_back(curveValue(pl));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Level pads graded into a terrain: inside each closed curve the ground is its level (Levels, or empty: the level where cut equals fill); outside, cut and fill slopes at Cut Slope and Fill Slope (horizontal over vertical) meet the old ground. Gives the cut and fill volumes and cutfill on the points. Balance together: the pads keep their levels relative to each other (Levels, or the ground under each) and one shift for all balances the total cut and fill (Shift); Pad Cut and Pad Fill give what each pad moved"));
        withLengths(k, {LengthMode::Model, {{"Levels"}}});  // card 46A (the same Metre input as the other terrain nodes)
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.erode", "Terrain Erode", kCat);
        k.inputs = {in("Terrain", Type::Geometry), in("Droplets", Type::Integer, integer(20000)), in("Seed", Type::Integer, integer(1)),
                    in("Erosion", Type::Number, num(0.3)), in("Deposition", Type::Number, num(0.3)), in("Capacity", Type::Number, num(4)),
                    in("Inertia", Type::Number, num(0.1))};
        k.outputs = {out("Terrain", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{3, "Erosion"}, {4, "Deposition"}, {5, "Capacity"}, {6, "Inertia"}}, error)) return false;
            AttrPtr keep;
            auto t = terrainIn(a.in[0], error, &keep);
            if (!t) return false;
            tf::ErodeSettings s;
            const long long n = integerOf(a.in[1]);
            if (n < 0 || n > 5000000) return error = tr("Droplets is 0 to 5000000."), false;
            s.droplets = int(n);
            s.seed = unsigned(integerOf(a.in[2]));
            s.erosion = std::clamp(number(a.in[3]), 0.0, 1.0);
            s.deposition = std::clamp(number(a.in[4]), 0.0, 1.0);
            s.capacity = std::max(0.0, number(a.in[5]));
            s.inertia = std::clamp(number(a.in[6]), 0.0, 0.99);
            s.cancel = a.ctx.cancel;
            tf::erode(*t, s);
            if (stoppedRun(a)) return error = tr("Stopped."), false;
            a.out[0].push_back(terrainValue(*t, keep));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Simple water erosion: Droplets of rain run downhill, picking up soil where they speed up and dropping it where they slow, carving gullies and soft fans; heights stay within the old lowest and highest"));
        withLengths(k, {LengthMode::Model, {}});  // card 46A (the same Metre input as the other terrain nodes)
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.contours", "Terrain Contours", kCat);
        k.inputs = {in("Terrain", Type::Geometry), in("Interval", Type::Number, num(1)), in("Major Every", Type::Integer, integer(5)),
                    in("Base", Type::Number, num(0))};
        k.outputs = {listPort("Minor", Type::Geometry), listPort("Major", Type::Geometry), listPort("Minor Levels", Type::Number),
                     listPort("Major Levels", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Interval"}, {3, "Base"}}, error)) return false;
            auto t = terrainIn(a.in[0], error);
            if (!t || !positive(number(a.in[1]), "Interval", error)) return false;
            const double iv = number(a.in[1]), base = number(a.in[3]);
            const long long every = integerOf(a.in[2]);
            if ((t->highest() - t->lowest()) / iv > 2000) return error = tr("Interval gives more than 2000 contour levels; make it larger."), false;
            std::vector<double> levels;
            const auto lines = tf::contours(*t, iv, base, levels);
            for (size_t i = 0; i < lines.size(); ++i) {
                const long long k = std::llround((levels[i] - base) / iv);
                const bool major = every > 0 && k % every == 0;
                a.out[major ? 1 : 0].push_back(curveValue(lines[i]));
                a.out[major ? 3 : 2].push_back(Value::number(levels[i]));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Contour lines of a terrain every Interval in height (from Base), each at its height; every Major Every-th level among the Major lines (1 m and 5 m by default)"));
        withLengths(k, {LengthMode::Model, {{"Interval", 1, 1, 0.01, 0, "a contour interval"}, {"Base"}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.mask", "Terrain Mask", kCat);
        k.inputs = {in("Terrain", Type::Geometry), in("Slope Min", Type::Number, num(0)), in("Slope Max", Type::Number, num(90)),
                    maybe(in("Height Min", Type::Number)), maybe(in("Height Max", Type::Number)), maybe(whole("Avoid", Type::Geometry)),
                    in("Distance", Type::Number, num(0)), in("Falloff", Type::Number, num(2)), in("Name", Type::Text, text("mask"))};
        k.outputs = {out("Terrain", Type::Geometry), listPort("Values", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{1, "Slope Min"}, {2, "Slope Max"}, {3, "Height Min"}, {4, "Height Max"}, {6, "Distance"}, {7, "Falloff"}}, error)) return false;
            AttrPtr keep;
            auto t = terrainIn(a.in[0], error, &keep);
            if (!t) return false;
            tf::MaskSettings s;
            s.slopeMin = number(a.in[1]), s.slopeMax = number(a.in[2]);
            if (!a.in[3].empty() && a.in[3][0].asNumber()) s.heightMin = number(a.in[3]);
            if (!a.in[4].empty() && a.in[4][0].asNumber()) s.heightMax = number(a.in[4]);
            s.distance = std::max(0.0, number(a.in[6]));
            s.falloff = std::max(0.0, number(a.in[7]));
            std::vector<GeomPtr> hold;
            std::vector<ON_Polyline> avoid;
            const double spacing = 0;
            for (const ON_Curve* c : curvesIn(a.in[5], hold)) {
                ON_Polyline pl = tf::curvePolyline(*c, spacing);
                if (c->IsClosed() && pl.Count() > 2 && !pl.IsClosed(0)) pl.Append(pl[0]);
                avoid.push_back(std::move(pl));
            }
            std::string name = words(a.in[8]);
            while (!name.empty() && (name.front() == '@' || name.front() == ' ')) name.erase(name.begin());
            if (name.empty()) name = "mask";
            const auto m = tf::mask(*t, s, avoid);
            a.out[0].push_back(terrainValue(*t, keep, {numbers(name, Domain::Point, m)}));
            a.out[1].reserve(m.size());
            for (double v : m) a.out[1].push_back(Value::number(v));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A mask on a terrain's points (1 where every rule holds, 0 where one fails, fading over Falloff): slopes between Slope Min and Slope Max degrees, heights between Height Min and Height Max, at least Distance from the Avoid curves (and outside closed ones). Feed it to Scatter on Surface as its Density"));
        withLengths(k, {LengthMode::Model, {{"Height Min"}, {"Height Max"}, {"Distance"}, {"Falloff", 2}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("terrain.drape", "Drape on Terrain", kCat);
        k.inputs = {in("Terrain", Type::Geometry), whole("Geometry", Type::Geometry), in("Mode", Type::Text, text("auto")),
                    in("Sit", Type::Text, text("lowest")), in("Offset", Type::Number, num(0)), in("Smooth", Type::Number, num(10)),
                    // 46E: a road's grade limit (rise over run, 0.08 = 8 %; 0: none) and whether to ease the profile to it
                    in("Max Grade", Type::Number, num(0)), in("Ease", Type::Boolean, boolean(false))};
        k.outputs = {listPort("Geometry", Type::Geometry), listPort("Heights", Type::Number), listPort("Steepest", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            if (!sane(a, {{4, "Offset"}, {5, "Smooth"}, {6, "Max Grade"}}, error)) return false;
            auto t = terrainIn(a.in[0], error);
            if (!t) return false;
            const double maxGrade = number(a.in[6]);
            if (maxGrade < 0 || maxGrade > 1) return error = tr("Max Grade is rise over run, 0 to 1 (0.08 = 8 %; 0: no limit)."), false;
            const bool ease = yes(a.in[7]);
            std::string mode = words(a.in[2]), sit = words(a.in[3]);
            std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            std::transform(sit.begin(), sit.end(), sit.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (mode.empty()) mode = "auto";
            if (sit.empty()) sit = "lowest";
            if (mode != "auto" && mode != "follow" && mode != "sit") return error = tr("Mode is auto, follow or sit, not \"%1\".", mode), false;
            if (sit != "lowest" && sit != "average" && sit != "highest") return error = tr("Sit is lowest, average or highest, not \"%1\".", sit), false;
            const double offset = number(a.in[4]), smoothLen = std::max(0.0, number(a.in[5]));
            const double spacing = 0.5 * std::min(t->dx, t->dy);
            for (const Value& v : a.in[1]) {
                const auto* gp = v.asGeometry();
                if (const ON_3dPoint* p = v.asPoint()) {
                    const double z = t->heightAt(p->x, p->y) + offset;
                    a.out[0].push_back(Value::point(ON_3dPoint(p->x, p->y, z)));
                    a.out[1].push_back(Value::number(z));
                    continue;
                }
                if (!gp || !*gp) continue;
                const ON_Geometry* g = gp->get();
                const ON_BoundingBox b0 = g->BoundingBox();
                const ON_Curve* c = ON_Curve::Cast(g);
                const bool follow = mode == "follow" || (mode == "auto" && c && !c->IsClosed());
                if (follow) {
                    if (!c) {
                        a.warnings.push_back(tr("Only curves follow the ground; other geometry sits on it."));
                    } else {
                        tf::ProfileReport rep;
                        const ON_Polyline pl = tf::followGround(*t, *c, spacing, offset, smoothLen, maxGrade, ease, &rep);
                        a.out[0].push_back(curveValue(pl));
                        a.out[1].push_back(Value::number(pl.Count() ? pl[0].z : 0));
                        a.out[2].push_back(Value::number(rep.steepest));
                        if (maxGrade > 0 && rep.overLength > 0) {
                            auto fmt = [](double v, int places) {
                                char b[48];
                                std::snprintf(b, sizeof b, "%.*f", places, v);
                                return std::string(b);
                            };
                            if (rep.eased)
                                a.warnings.push_back(tr("Curve %1 was steeper than %2 % (%3 % at %4 along it): eased to the limit, cutting up to %5 and filling up to %6.",
                                                        (long long)a.out[0].size(), fmt(maxGrade * 100, 1), fmt(rep.steepestGround * 100, 1),
                                                        fmt(rep.atLength, 1), fmt(rep.maxCut, 2), fmt(rep.maxFill, 2)));
                            else
                                a.warnings.push_back(tr("Curve %1 is steeper than %2 %: %3 % at %4 along it, %5 of its length over the limit (Ease on lowers crests and fills dips to it).",
                                                        (long long)a.out[0].size(), fmt(maxGrade * 100, 1), fmt(rep.steepestGround * 100, 1),
                                                        fmt(rep.atLength, 1), fmt(rep.overLength, 1)));
                        }
                        continue;
                    }
                }
                // Card 46B: an open surface or mesh (a road area, a lawn, a paved square: what 45E's OSM import gives as planar
                // surfaces) follows the ground: meshed, its triangles split to the terrain's cell, every point put on the
                // ground (+ Offset). Closed solids still sit.
                bool sheet = false;
                if (const auto* mm = ON_Mesh::Cast(g)) sheet = !mm->IsClosed();
                else if (const auto* bb = ON_Brep::Cast(g)) sheet = !bb->IsSolid();
                else if (ON_Surface::Cast(g)) sheet = true;
                if (!c && sheet && (mode == "follow" || mode == "auto")) {
                    const double cellLen = std::max(1e-9, std::min(t->dx, t->dy));
                    auto out = std::make_shared<ON_Mesh>();
                    std::function<void(const std::array<ON_3dPoint, 3>&, int)> add = [&](const std::array<ON_3dPoint, 3>& tr, int depth) {
                        const double e = std::max({tr[0].DistanceTo(tr[1]), tr[1].DistanceTo(tr[2]), tr[2].DistanceTo(tr[0])});
                        if (e > cellLen && depth < 8) {
                            const ON_3dPoint p = (tr[0] + tr[1]) * 0.5, q = (tr[1] + tr[2]) * 0.5, r = (tr[2] + tr[0]) * 0.5;
                            add({tr[0], p, r}, depth + 1), add({p, tr[1], q}, depth + 1), add({r, q, tr[2]}, depth + 1), add({p, q, r}, depth + 1);
                            return;
                        }
                        const int v = out->m_V.Count();
                        for (const auto& pt : tr) out->SetVertex(out->m_V.Count(), ON_3dPoint(pt.x, pt.y, t->heightAt(pt.x, pt.y) + offset));
                        out->SetTriangle(out->m_F.Count(), v, v + 1, v + 2);
                    };
                    for (const auto& tr : dn::geometryTriangles({bareGeometry(*gp)})) {
                        if (out->m_F.Count() > 2000000) break;
                        add(tr, 0);
                    }
                    if (out->m_F.Count() > 0) {
                        out->CombineIdenticalVertices(true, true);
                        out->ComputeFaceNormals();
                        out->ComputeVertexNormals();
                        out->BoundingBox();
                        // The input's whole-object attributes (an OSM item's class, name, layer) carried; per-element ones dropped.
                        AttrPtr keep;
                        if (const AttrPtr ia = attributesOf(*gp)) {
                            auto k2 = std::make_shared<Attributes>();
                            for (const auto& col : ia->columns)
                                if (col && col->domain == Domain::Detail) k2->columns.push_back(col);
                            if (!k2->empty()) keep = k2;
                        }
                        a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(out), keep)));
                        a.out[1].push_back(Value::number(t->heightAt(b0.Center().x, b0.Center().y) + offset));
                        continue;
                    }
                }
                // sit: the footprint's heights (a closed curve's inside, else the bounding box seen from above)
                std::vector<ON_2dPoint> fp;
                if (c && c->IsClosed()) fp = outline2d(tf::curvePolyline(*c, 0));
                const ON_BoundingBox b = g->BoundingBox();
                if (fp.size() < 3) fp = {ON_2dPoint(b.m_min.x, b.m_min.y), ON_2dPoint(b.m_max.x, b.m_min.y), ON_2dPoint(b.m_max.x, b.m_max.y), ON_2dPoint(b.m_min.x, b.m_max.y)};
                const tf::Under u = tf::heightsUnder(*t, fp);
                const double base = (sit == "lowest" ? u.low : sit == "highest" ? u.high : u.mean) + offset;
                Value moved;
                std::string why;
                if (!transformValue(v, ON_Xform::TranslationTransformation(0, 0, base - b.m_min.z), moved, why)) {
                    a.warnings.push_back(why);
                    continue;
                }
                a.out[0].push_back(std::move(moved));
                a.out[1].push_back(Value::number(base));
            }
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Geometry put on a terrain: open curves (roads, paths) follow the ground, their profile smoothed over Smooth; open surfaces and meshes (road areas, lawns, squares, as Import OSM gives them) are meshed and laid on the ground point by point; buildings, closed outlines and other geometry sit level on it, their base at the lowest (average, highest) ground under them; points drop onto it. Max Grade (rise over run) warns where a road is steeper, with Ease its profile is eased to the limit (Steepest: each line's steepest grade)"));
        withLengths(k, {LengthMode::Model, {{"Offset"}, {"Smooth", 10}}});  // card 46A
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool terrainKindsAdded = addKindSource([] { return terrainKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
