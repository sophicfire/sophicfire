// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The node kinds of batch 23 card C (docs/commands/panels_shapes_nodes.md): Panels on a surface, math Shapes, Structure
// (trusses and diagrids), Learn (clustering, regression, nearest neighbours) and Data (CSV read and write). The
// geometry and numbers are in PanelShapes.cpp; this file gives them ports. Added with addKindSource, listed after the
// basic kinds; the library shows the categories in basicCategories() order.
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>

#include "core/CurveMath.h"
#include "core/PatchDrape.h"
#include "core/PolyMesh.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/MeshCraft.h"
#include "core/nodes/PanelShapes.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace {

using namespace kindlib;
using namespace psl;

// ---------------------------------------------------------------- shared

// The first face of a surface or polysurface (a warning when there are more), else an error.
const ON_BrepFace* faceOf(RunArgs& a, size_t input, std::shared_ptr<const ON_Brep>& keep, std::string& error)
{
    const ON_Brep* b = brepOf(a.in[input], keep);
    if (!b || b->m_F.Count() == 0) {
        error = tr("Surface takes a surface.");
        return nullptr;
    }
    if (b->m_F.Count() > 1 && a.item == 0) a.warnings.push_back(tr("A polysurface: its first face is used."));
    return &b->m_F[0];
}

ON_3dPoint surfacePoint(const ON_BrepFace& f, double nu, double nv)
{
    return f.PointAt(f.Domain(0).ParameterAt(nu), f.Domain(1).ParameterAt(nv));
}

ON_3dVector surfaceNormal(const ON_BrepFace& f, double nu, double nv)
{
    ON_3dVector n = f.NormalAt(f.Domain(0).ParameterAt(nu), f.Domain(1).ParameterAt(nv));
    if (f.m_bRev) n = -n;
    return n;
}

// U Count and V Count read and checked (at least 1, at most `most` cells in all).
bool counts(RunArgs& a, size_t first, long long most, int& nu, int& nv, std::string& error)
{
    const long long u = integerOf(a.in[first]), v = integerOf(a.in[first + 1]);
    if (u < 1 || v < 1 || u > 2000 || v > 2000 || u * v > most) {
        error = tr("U Count and V Count must be 1 or more, at most %1 cells in all.", std::to_string(most));
        return false;
    }
    nu = int(u);
    nv = int(v);
    return true;
}

Value lineValue(const ON_Line& l) { return geometry(new ON_LineCurve(l)); }

void pushLines(Data& d, const std::vector<ON_Line>& lines)
{
    d.reserve(d.size() + lines.size());
    for (const ON_Line& l : lines)
        if (l.Length() > ON_ZERO_TOLERANCE) d.push_back(lineValue(l));
}

void pushPoints(Data& d, const std::vector<ON_3dPoint>& pts)
{
    for (const ON_3dPoint& p : pts) d.push_back(Value::point(p));
}

// ---------------------------------------------------------------- panels

NodeKind panelKind(const char* key, const char* name, Pattern pattern)
{
    NodeKind k = kind(key, name, "Panels");
    k.inputs = {in("Surface", Type::Geometry),       in("U Count", Type::Integer, integer(8)), in("V Count", Type::Integer, integer(8)),
                in("Make", Type::Integer, integer(0)), in("Planar", Type::Boolean, boolean(false)), in("Edge Cells", Type::Boolean, boolean(true)),
                in("Centres", Type::Boolean, boolean(false))};
    k.outputs = {out("Panels", Type::Geometry), out("Centres", Type::Point), out("Normals", Type::Vector)};
    k.run = [pattern](RunArgs& a, std::string& error) {
        std::shared_ptr<const ON_Brep> keep;
        const ON_BrepFace* f = faceOf(a, 0, keep, error);
        if (!f) return false;
        int nu, nv;
        if (!counts(a, 1, 250000, nu, nv, error)) return false;
        const long long make = integerOf(a.in[3]);
        if (make < 0 || make > 2) {
            error = tr("Make is 0 (outlines), 1 (surfaces) or 2 (meshes).");
            return false;
        }
        const bool planar = yes(a.in[4]), edges = yes(a.in[5]), centres = yes(a.in[6]);
        const std::vector<Polygon2> cells = patternCells(pattern, nu, nv, edges);
        if (make == 1 && cells.size() > 40000) {
            error = tr("At most %1 panels as surfaces; use fewer cells or make meshes.", "40000");
            return false;
        }
        const double tol = tolerance(a.ctx);
        bool bent = false;
        for (const Polygon2& cell : cells) {
            std::vector<ON_3dPoint> pts;
            pts.reserve(cell.size());
            ON_2dPoint mid(0, 0);
            for (const ON_2dPoint& p : cell) {
                pts.push_back(surfacePoint(*f, p.x, p.y));
                mid += p;
            }
            mid = mid / double(cell.size());
            const ON_Plane fit = bestPlane(pts);
            if (planar) pts = flatten(pts, fit);
            if (make == 0) {
                ON_3dPointArray arr;
                for (const ON_3dPoint& p : pts) arr.Append(p);
                arr.Append(pts.front());
                a.out[0].push_back(geometry(new ON_PolylineCurve(arr)));
            } else if (make == 2) {
                if (ON_Mesh* m = panelMesh(pts)) a.out[0].push_back(geometry(m));
            } else if (pts.size() == 4 && !planar && planarity(pts, fit) > tol) {
                // A bent four-sided panel: the bilinear surface through its corners.
                ON_NurbsSurface ns(3, false, 2, 2, 2, 2);
                ns.m_knot[0][0] = 0, ns.m_knot[0][1] = 1, ns.m_knot[1][0] = 0, ns.m_knot[1][1] = 1;
                ns.SetCV(0, 0, pts[0]);
                ns.SetCV(1, 0, pts[1]);
                ns.SetCV(1, 1, pts[2]);
                ns.SetCV(0, 1, pts[3]);
                if (ON_Brep* b = ns.BrepForm()) a.out[0].push_back(geometry(b));
            } else {
                if (!planar && planarity(pts, fit) > tol) bent = true;
                const std::vector<ON_3dPoint> flat = flatten(pts, fit);
                ON_3dPointArray arr;
                for (const ON_3dPoint& p : flat) arr.Append(p);
                arr.Append(flat.front());
                ON_PolylineCurve outline(arr);
                if (ON_Brep* b = ON_BrepTrimmedPlane(fit, outline)) a.out[0].push_back(geometry(b));
            }
            if (centres) {
                ON_3dPoint c(0, 0, 0);
                for (const ON_3dPoint& p : pts) c += p;
                a.out[1].push_back(Value::point(c / double(pts.size())));
                ON_3dVector n = surfaceNormal(*f, mid.x, mid.y);
                n.Unitize();
                a.out[2].push_back(Value::vector(n));
            }
        }
        if (bent) a.warnings.push_back(tr("Some panels with more than four corners were not flat: their surfaces are flattened."));
        return true;
    };
    return k;
}

// ---------------------------------------------------------------- shapes

struct ShapeInfo {
    const char* key;
    const char* name;
    Shape shape;
    // Extra inputs: name and default, mapped to ShapeParams a, b (numbers) or p, q (integers).
    std::vector<std::pair<const char*, double>> numbers;
    std::vector<std::pair<const char*, long long>> integers;
    int columns, rows;
};

NodeKind shapeKind(const ShapeInfo& s)
{
    NodeKind k = kind(s.key, s.name, "Shapes");
    k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Size", Type::Number, num(10)),
                in("U Count", Type::Integer, integer(s.columns)), in("V Count", Type::Integer, integer(s.rows))};
    for (const auto& [n, d] : s.numbers) k.inputs.push_back(in(n, Type::Number, num(d)));
    for (const auto& [n, d] : s.integers) k.inputs.push_back(in(n, Type::Integer, integer(d)));
    k.inputs.push_back(in("Mesh", Type::Boolean, boolean(false)));
    k.outputs = {out("Shape", Type::Geometry)};
    const Shape shape = s.shape;
    const size_t nNumbers = s.numbers.size(), nIntegers = s.integers.size();
    k.run = [shape, nNumbers, nIntegers](RunArgs& a, std::string& error) {
        const ON_Plane pl = planeOf(a.in[0]);
        const double size = number(a.in[1]);
        if (!(size > ON_ZERO_TOLERANCE) || !std::isfinite(size)) {
            error = tr("Size must be more than zero.");
            return false;
        }
        const long long cu = integerOf(a.in[2]), cv = integerOf(a.in[3]);
        if (cu < 4 || cv < 4 || cu > 1000 || cv > 1000) {
            error = tr("U Count and V Count must be between 4 and 1000.");
            return false;
        }
        ShapeParams sp;
        size_t at = 4;
        if (nNumbers > 0) sp.a = number(a.in[at++]);
        if (nNumbers > 1) sp.b = number(a.in[at++]);
        if (nIntegers > 0) sp.p = int(integerOf(a.in[at++]));
        if (nIntegers > 1) sp.q = int(integerOf(a.in[at++]));
        const bool asMesh = yes(a.in[at]);
        if (shape == Shape::TorusKnot && (sp.p < 1 || sp.q < 1 || sp.p > 50 || sp.q > 50)) {
            error = tr("P and Q must be between 1 and 50.");
            return false;
        }
        if ((shape == Shape::Torus && !(sp.a > 0 && sp.b > 0)) || (shape == Shape::TorusKnot && !(sp.a > 0))) {
            error = tr("The radii must be more than zero.");
            return false;
        }
        ON_Xform place;
        place.Rotation(ON_Plane::World_xy, pl);
        ON_Xform scale = ON_Xform::DiagonalTransformation(size);
        const ON_Xform x = place * scale;
        auto grid = shapeGrid(shape, int(cu), int(cv), sp);
        for (auto& row : grid)
            for (ON_3dPoint& p : row) {
                if (!p.IsValid()) {
                    error = tr("The shape has no finite points with these settings.");
                    return false;
                }
                p.Transform(x);
            }
        std::unique_ptr<ON_Geometry> g;
        if (asMesh) {
            g.reset(gridMesh(grid));
        } else if (shape == Shape::Sphere || shape == Shape::Torus) {
            // These two exactly, as NURBS of their own.
            auto ns = std::make_unique<ON_NurbsSurface>();
            const bool ok = shape == Shape::Sphere ? ON_Sphere(ON_3dPoint::Origin, 1).GetNurbForm(*ns) != 0
                                                   : ON_Torus(ON_Plane::World_xy, sp.a, sp.b).GetNurbForm(*ns) != 0;
            if (ok) {
                ns->Transform(x);
                g.reset(ns->BrepForm());
            }
        } else {
            // Through the points where it can be, else with them as control points (rows of one repeated point).
            std::unique_ptr<ON_NurbsSurface> ns = surfaceFromGrid(grid, true, 3);
            if (!ns) ns = surfaceFromGrid(grid, false, 3);
            if (ns) g.reset(ns->BrepForm());
        }
        if (!g) {
            error = tr("The shape could not be made with these settings.");
            return false;
        }
        a.out[0].push_back(geometry(std::move(g)));
        return true;
    };
    return k;
}

// ---------------------------------------------------------------- learn

// Numbers (as x) or points, one per item; false and `error` for anything else.
bool vectorsOf(const Data& d, std::vector<Vec3>& out, std::string& error)
{
    for (const Value& v : d) {
        if (v.empty()) continue;
        if (const auto n = convert(v, Type::Number); n && (v.asNumber() || v.asInteger() || v.asText())) {
            out.push_back({*n->asNumber(), 0, 0});
            continue;
        }
        if (const auto p = convert(v, Type::Point); p && p->asPoint()) {
            out.push_back({p->asPoint()->x, p->asPoint()->y, p->asPoint()->z});
            continue;
        }
        if (const auto* g = v.asGeometry(); g && *g)
            if (const auto* pt = ON_Point::Cast(g->get())) {
                out.push_back({pt->point.x, pt->point.y, pt->point.z});
                continue;
            }
        error = tr("Data takes numbers or points; \"%1\" is neither.", toText(v));
        return false;
    }
    return true;
}

Value colouredPoint(const Vec3& v, int label)
{
    auto* p = new ON_Point(ON_3dPoint(v[0], v[1], v[2]));
    setDisplayColour(*p, clusterColour(label));
    return geometry(p);
}

NodeKind clusterKind(const char* key, const char* name, bool mixture)
{
    NodeKind k = kind(key, name, "Learn");
    k.inputs = {whole("Data", Type::Any), in("Clusters", Type::Integer, integer(3)), in("Seed", Type::Integer, integer(1)),
                in("Iterations", Type::Integer, integer(100))};
    k.outputs = {out("Labels", Type::Integer), out("Centres", Type::Point), out("Weights", Type::Number), out("Coloured", Type::Geometry)};
    if (mixture) k.outputs.insert(k.outputs.begin() + 3, out("Probability", Type::Number));
    k.run = [mixture](RunArgs& a, std::string& error) {
        std::vector<Vec3> data;
        if (!vectorsOf(a.in[0], data, error)) return false;
        const long long kk = integerOf(a.in[1]), it = integerOf(a.in[3]);
        if (kk < 1 || kk > 1000) {
            error = tr("Clusters must be between 1 and 1000.");
            return false;
        }
        if (it < 1 || it > 10000) {
            error = tr("Iterations must be between 1 and 10000.");
            return false;
        }
        if (data.empty()) return true;
        const std::uint64_t seed = std::uint64_t(integerOf(a.in[2]));
        const Clusters c = mixture ? gaussianMixture(data, int(kk), int(it), seed) : kMeans(data, int(kk), int(it), seed);
        if (int(c.centres.size()) < kk) a.warnings.push_back(tr("Only %1 different items: that many clusters.", std::to_string(c.centres.size())));
        for (size_t i = 0; i < data.size(); ++i) a.out[0].push_back(Value::integer(c.labels[i]));
        for (const Vec3& m : c.centres) a.out[1].push_back(Value::point(ON_3dPoint(m[0], m[1], m[2])));
        for (double w : c.weights) a.out[2].push_back(Value::number(w));
        size_t col = 3;
        if (mixture) {
            for (double p : c.probability) a.out[3].push_back(Value::number(p));
            col = 4;
        }
        for (size_t i = 0; i < data.size(); ++i) a.out[col].push_back(colouredPoint(data[i], c.labels[i]));
        return true;
    };
    return k;
}

bool numbersOf(const Data& d, std::vector<double>& out, const char* port, std::string& error)
{
    for (const Value& v : d) {
        const auto n = convert(v, Type::Number);
        if (!n || !n->asNumber() || !std::isfinite(*n->asNumber())) {
            error = tr("%1 takes numbers; \"%2\" is not one.", tr(port), toText(v));
            return false;
        }
        out.push_back(*n->asNumber());
    }
    return true;
}

// ---------------------------------------------------------------- CSV

std::string firstText(const Tree& t)
{
    for (const Branch& b : t.branches)
        if (!b.items.empty()) return toText(b.items[0]);
    return {};
}

bool firstYes(const Tree& t, bool fallback)
{
    for (const Branch& b : t.branches)
        if (!b.items.empty()) {
            const auto c = convert(b.items[0], Type::Boolean);
            return c && c->asBoolean() ? *c->asBoolean() : fallback;
        }
    return fallback;
}

Port treeInput(const char* name, Type t, Data d = {})
{
    Port p = whole(name, t, std::move(d));
    return p;
}

std::vector<NodeKind> panelShapeKinds()
{
    std::vector<NodeKind> ks;
    // ---- Panels
    ks.push_back(panelKind("panel.diamond", "Diamond Panels", Pattern::Diamond));
    ks.push_back(panelKind("panel.quad", "Quad Panels", Pattern::Quad));
    ks.push_back(panelKind("panel.tri.a", "Triangle Panels A", Pattern::TriangleA));
    ks.push_back(panelKind("panel.tri.b", "Triangle Panels B", Pattern::TriangleB));
    ks.push_back(panelKind("panel.staggered", "Staggered Panels", Pattern::Staggered));
    ks.push_back(panelKind("panel.hexagon", "Hexagon Cells", Pattern::Hexagon));
    // Card NODEGAP2 (3-5, gap 10): panels with more than four corners on a curved surface are not flat. Flattening each
    // on its own plane (Planar) opens gaps between neighbours; this moves the shared corners together, as little as it
    // goes, until every panel is flat, and says how flat they are and how far the corners moved.
    {
        NodeKind k = kind("panel.planarize", "Planarize Panels", "Panels");
        k.inputs = {whole("Panels", Type::Geometry), in("Iterations", Type::Integer, integer(2000)), in("Closeness", Type::Number, num(0)),
                    in("Fix Borders", Type::Boolean, boolean(false)), in("Tolerance", Type::Number, num(0))};
        k.outputs = {out("Panels", Type::Geometry), out("Surfaces", Type::Geometry), out("Deviation", Type::Number), out("Moved", Type::Number),
                     out("Worst", Type::Number)};
        k.outputs[0].list = k.outputs[1].list = k.outputs[2].list = k.outputs[3].list = true;
        k.run = [](RunArgs& a, std::string& error) {
            const long long it = integerOf(a.in[1]);
            if (it < 0 || it > 100000) return error = tr("Iterations must be 0 to %1.", 100000), false;
            const double close = number(a.in[2]);
            double tol = number(a.in[4]);
            if (!finite(close, error) || !finite(tol, error)) return false;
            const double modelTol = tolerance(a.ctx);
            if (tol <= 0) tol = std::max(modelTol * 0.1, 1e-9);
            // Corners: the panels' polyline corners, those within the model's tolerance of each other made one point.
            PolyMesh pm;
            std::map<std::array<long long, 3>, std::vector<int>> cells;
            const double cell = std::max(modelTol, 1e-9) * 10;
            auto pointIndex = [&](const ON_3dPoint& p) {
                const std::array<long long, 3> c = {(long long)std::floor(p.x / cell), (long long)std::floor(p.y / cell), (long long)std::floor(p.z / cell)};
                for (long long dx = -1; dx <= 1; ++dx)
                    for (long long dy = -1; dy <= 1; ++dy)
                        for (long long dz = -1; dz <= 1; ++dz) {
                            const auto found = cells.find({c[0] + dx, c[1] + dy, c[2] + dz});
                            if (found == cells.end()) continue;
                            for (int i : found->second)
                                if (pm.v[size_t(i)].DistanceTo(p) <= modelTol) return i;
                        }
                pm.v.push_back(p);
                cells[c].push_back(int(pm.v.size()) - 1);
                return int(pm.v.size()) - 1;
            };
            int unread = 0;
            for (const Value& v : a.in[0]) {
                if (v.empty()) continue;
                const ON_Curve* c = ON_Curve::Cast(geometryOf(v));
                ON_SimpleArray<ON_3dPoint> pts;
                ON_Polyline pl;
                if (c && c->IsPolyline(&pts) >= 4 && pts[0].DistanceTo(*pts.Last()) <= modelTol) {
                    std::vector<int> face;
                    for (int i = 0; i + 1 < pts.Count(); ++i) {
                        const int idx = pointIndex(pts[i]);
                        if (face.empty() || face.back() != idx) face.push_back(idx);
                    }
                    if (face.size() >= 3) {
                        pm.f.push_back(std::move(face));
                        continue;
                    }
                }
                ++unread;
            }
            if (unread) a.warnings.push_back(tr("%1 items are not closed polylines (panel outlines): left out.", unread));
            if (pm.f.empty()) return true;
            pm.resetParents();
            namespace cr = dn::nodes::craft;
            cr::PlanarizeReport rep;
            const PolyMesh m = cr::planarize(pm, int(it), close, yes(a.in[3]), tol, &rep);
            double moved = 0;
            for (size_t f = 0; f < m.f.size(); ++f) {
                std::vector<ON_3dPoint> q;
                double most = 0;
                for (int i : m.f[f]) {
                    q.push_back(m.v[size_t(i)]);
                    most = std::max(most, m.v[size_t(i)].DistanceTo(pm.v[size_t(i)]));
                }
                moved = std::max(moved, most);
                // Each panel put exactly on its plane (the corners it shares are then at most twice Deviation apart).
                const ON_Plane fit = bestPlane(q);
                const std::vector<ON_3dPoint> flat = flatten(q, fit);
                ON_3dPointArray arr;
                for (const ON_3dPoint& p : flat) arr.Append(p);
                arr.Append(flat.front());
                a.out[0].push_back(geometry(new ON_PolylineCurve(arr)));
                ON_PolylineCurve outline(arr);
                if (ON_Brep* b = ON_BrepTrimmedPlane(fit, outline)) a.out[1].push_back(geometry(b));
                else a.out[1].push_back(Value());
                a.out[2].push_back(Value::number(f < rep.perFace.size() ? rep.perFace[f] : 0.0));
                a.out[3].push_back(Value::number(most));
            }
            a.out[4].push_back(Value::number(rep.worst));
            char b0[32], b1[32], b2[32];
            std::snprintf(b0, sizeof b0, "%.3g", rep.worstBefore);
            std::snprintf(b1, sizeof b1, "%.3g", rep.worst);
            std::snprintf(b2, sizeof b2, "%.3g", moved);
            if (rep.worst > modelTol)
                a.warnings.push_back(tr("Panels flat to %1 (from %2) after %3 iterations, corners moved up to %4: neighbours' shared corners are up to "
                                        "twice that apart once each panel is made exactly flat. More iterations, or less Closeness, flatten them further.",
                                        std::string(b1), std::string(b0), rep.iterations, std::string(b2)));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- Shapes
    const std::vector<ShapeInfo> shapes = {
        {"shape.klein", "Klein Bottle", Shape::Klein, {}, {}, 40, 24},
        {"shape.mobius", "Moebius Strip", Shape::Mobius, {{"Width", 0.5}}, {}, 60, 6},
        {"shape.enneper", "Enneper Surface", Shape::Enneper, {{"Extent", 1.5}}, {}, 24, 24},
        {"shape.boy", "Boy Surface", Shape::Boy, {}, {}, 48, 16},
        {"shape.dini", "Dini Surface", Shape::Dini, {{"Turns", 2}, {"Rise", 0.2}}, {}, 60, 20},
        {"shape.torusknot", "Torus Knot", Shape::TorusKnot, {{"Tube Radius", 0.3}}, {{"P", 2}, {"Q", 3}}, 160, 12},
        {"shape.helicoid", "Helicoid", Shape::Helicoid, {{"Turns", 2}, {"Rise", 0.5}}, {}, 48, 8},
        {"shape.catenoid", "Catenoid", Shape::Catenoid, {{"Width", 1}, {"Height", 1}}, {}, 40, 16},
        {"shape.hypar", "Hyperbolic Paraboloid", Shape::HyperbolicParaboloid, {{"Twist", 1}}, {}, 12, 12},
        {"shape.scherk", "Scherk Surface", Shape::Scherk, {}, {}, 24, 24},
        {"shape.sphere", "Parametric Sphere", Shape::Sphere, {}, {}, 32, 16},
        {"shape.torus", "Parametric Torus", Shape::Torus, {{"Radius", 1}, {"Tube Radius", 0.3}}, {}, 40, 16},
    };
    for (const ShapeInfo& s : shapes) ks.push_back(shapeKind(s));

    // ---- Structure
    {
        NodeKind k = kind("struct.spacetruss", "Space Truss", "Structure");
        k.inputs = {in("Surface", Type::Geometry), in("U Count", Type::Integer, integer(8)), in("V Count", Type::Integer, integer(8)),
                    in("Depth", Type::Number, num(1))};
        k.outputs = {out("Top", Type::Geometry), out("Bottom", Type::Geometry), out("Web", Type::Geometry), out("Nodes", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceOf(a, 0, keep, error);
            if (!f) return false;
            int nu, nv;
            if (!counts(a, 1, 40000, nu, nv, error)) return false;
            const double depth = number(a.in[3]);
            if (!finite(depth, error)) return false;
            std::vector<std::vector<ON_3dPoint>> top(static_cast<size_t>(nv + 1), std::vector<ON_3dPoint>(static_cast<size_t>(nu + 1)));
            std::vector<std::vector<ON_3dPoint>> bottom(static_cast<size_t>(nv), std::vector<ON_3dPoint>(static_cast<size_t>(nu)));
            for (int j = 0; j <= nv; ++j)
                for (int i = 0; i <= nu; ++i) top[size_t(j)][size_t(i)] = surfacePoint(*f, double(i) / nu, double(j) / nv);
            for (int j = 0; j < nv; ++j)
                for (int i = 0; i < nu; ++i) {
                    const double u = (i + 0.5) / nu, v = (j + 0.5) / nv;
                    ON_3dVector n = surfaceNormal(*f, u, v);
                    n.Unitize();
                    // Under the surface: against its normal (a negative Depth puts the layer on the other side).
                    bottom[size_t(j)][size_t(i)] = surfacePoint(*f, u, v) - depth * n;
                }
            const Members m = spaceTruss(top, bottom);
            pushLines(a.out[0], m.a);
            pushLines(a.out[1], m.b);
            pushLines(a.out[2], m.c);
            pushPoints(a.out[3], m.nodes);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("struct.diagrid", "Diagrid", "Structure");
        k.inputs = {in("Surface", Type::Geometry), in("U Count", Type::Integer, integer(12)), in("V Count", Type::Integer, integer(8)),
                    in("Rings", Type::Boolean, boolean(false))};
        k.outputs = {out("Diagonals", Type::Geometry), out("Rings", Type::Geometry), out("Nodes", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceOf(a, 0, keep, error);
            if (!f) return false;
            int nu, nv;
            if (!counts(a, 1, 100000, nu, nv, error)) return false;
            std::vector<std::vector<ON_3dPoint>> grid(static_cast<size_t>(nv + 1), std::vector<ON_3dPoint>(static_cast<size_t>(nu + 1)));
            for (int j = 0; j <= nv; ++j)
                for (int i = 0; i <= nu; ++i) grid[size_t(j)][size_t(i)] = surfacePoint(*f, double(i) / nu, double(j) / nv);
            const Members m = diagrid(grid, yes(a.in[3]));
            pushLines(a.out[0], m.a);
            pushLines(a.out[1], m.b);
            pushPoints(a.out[2], m.nodes);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("struct.quadtruss", "Quad Truss", "Structure");
        k.inputs = {in("Curve", Type::Geometry), in("Count", Type::Integer, integer(12)), in("Width", Type::Number, num(1)),
                    in("Height", Type::Number, num(1))};
        k.outputs = {out("Chords", Type::Geometry), out("Struts", Type::Geometry), out("Diagonals", Type::Geometry), out("Nodes", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!c) {
                error = tr("Curve takes a curve.");
                return false;
            }
            const long long n = integerOf(a.in[1]);
            if (n < 1 || n > 10000) {
                error = tr("Count must be between 1 and 10000.");
                return false;
            }
            const double w = number(a.in[2]), h = number(a.in[3]);
            if (!(w > ON_ZERO_TOLERANCE) || !(h > ON_ZERO_TOLERANCE)) {
                error = tr("Width and Height must be more than zero.");
                return false;
            }
            // Stations evenly along the curve's length.
            std::vector<ON_3dPoint> pts;
            std::vector<ON_3dVector> tans;
            const double len = arcLength(*c, c->Domain()[0], c->Domain()[1]);
            std::vector<double> at;
            for (long long i = 0; i <= n; ++i) at.push_back(len * double(i) / double(n));
            for (double t : parametersAtLengths(*c, at)) {
                pts.push_back(c->PointAt(t));
                tans.push_back(c->TangentAt(t));
            }
            const Members m = quadTruss(parallelFrames(pts, tans), w, h);
            pushLines(a.out[0], m.a);
            pushLines(a.out[1], m.b);
            pushLines(a.out[2], m.c);
            pushPoints(a.out[3], m.nodes);
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- Learn
    ks.push_back(clusterKind("learn.kmeans", "K-Means", false));
    ks.push_back(clusterKind("learn.gmm", "Gaussian Mixture", true));
    {
        NodeKind k = kind("learn.linear", "Linear Regression", "Learn");
        k.inputs = {whole("X", Type::Number), whole("Y", Type::Number), maybe(whole("At", Type::Number))};
        k.outputs = {out("Slope", Type::Number), out("Intercept", Type::Number), out("R Squared", Type::Number), out("Fitted", Type::Number),
                     out("Predicted", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<double> x, y, at;
            if (!numbersOf(a.in[0], x, "X", error) || !numbersOf(a.in[1], y, "Y", error) || !numbersOf(a.in[2], at, "At", error)) return false;
            if (x.size() != y.size()) {
                error = tr("X and Y must have as many numbers each.");
                return false;
            }
            const Fit f = polynomialFit(x, y, 1);
            if (!f.ok) {
                error = tr("A line needs at least two different X values.");
                return false;
            }
            a.out[0].push_back(Value::number(f.coefficients[1]));
            a.out[1].push_back(Value::number(f.coefficients[0]));
            a.out[2].push_back(Value::number(f.r2));
            for (double v : x) a.out[3].push_back(Value::number(evaluate(f, v)));
            for (double v : at) a.out[4].push_back(Value::number(evaluate(f, v)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("learn.polynomial", "Polynomial Regression", "Learn");
        k.inputs = {whole("X", Type::Number), whole("Y", Type::Number), in("Degree", Type::Integer, integer(2)), maybe(whole("At", Type::Number))};
        k.outputs = {out("Coefficients", Type::Number), out("R Squared", Type::Number), out("Fitted", Type::Number), out("Predicted", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<double> x, y, at;
            if (!numbersOf(a.in[0], x, "X", error) || !numbersOf(a.in[1], y, "Y", error) || !numbersOf(a.in[3], at, "At", error)) return false;
            if (x.size() != y.size()) {
                error = tr("X and Y must have as many numbers each.");
                return false;
            }
            const long long d = integerOf(a.in[2]);
            if (d < 0 || d > 12) {
                error = tr("Degree must be between 0 and 12.");
                return false;
            }
            const Fit f = polynomialFit(x, y, int(d));
            if (!f.ok) {
                error = tr("A polynomial of degree %1 needs at least %2 different X values.", std::to_string(d), std::to_string(d + 1));
                return false;
            }
            for (double c : f.coefficients) a.out[0].push_back(Value::number(c));
            a.out[1].push_back(Value::number(f.r2));
            for (double v : x) a.out[2].push_back(Value::number(evaluate(f, v)));
            for (double v : at) a.out[3].push_back(Value::number(evaluate(f, v)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("learn.knn", "Nearest Neighbour Classify", "Learn");
        k.inputs = {whole("Training", Type::Any), whole("Labels", Type::Any), whole("Query", Type::Any), in("Neighbours", Type::Integer, integer(3))};
        k.outputs = {out("Label", Type::Any), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Vec3> train, query;
            if (!vectorsOf(a.in[0], train, error) || !vectorsOf(a.in[2], query, error)) return false;
            if (a.in[1].size() != train.size()) {
                error = tr("Training and Labels must have as many items each.");
                return false;
            }
            const long long kk = integerOf(a.in[3]);
            if (kk < 1 || kk > 1000) {
                error = tr("Neighbours must be between 1 and 1000.");
                return false;
            }
            if (train.empty()) {
                if (!query.empty()) error = tr("Classifying needs training items.");
                return query.empty();
            }
            // Labels by what they read as, so 1 and "1" are one label; each given back as it first came.
            std::vector<std::string> names;
            std::vector<int> ids;
            for (const Value& v : a.in[1]) {
                const std::string t = toText(v);
                const auto it = std::find(names.begin(), names.end(), t);
                ids.push_back(int(it - names.begin()));
                if (it == names.end()) names.push_back(t);
            }
            std::vector<double> dist;
            const std::vector<int> got = nearestNeighbours(train, ids, query, int(kk), &dist);
            for (size_t i = 0; i < got.size(); ++i) {
                const auto first = std::find(ids.begin(), ids.end(), got[i]) - ids.begin();
                a.out[0].push_back(a.in[1][size_t(first)]);
                a.out[1].push_back(Value::number(dist[i]));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- Data: CSV
    {
        NodeKind k = kind("data.csv.read", "Read CSV", "Data");
        k.wholeTree = true;
        k.inputs = {treeInput("Path", Type::Text), treeInput("Separator", Type::Text, text(",")), treeInput("Header", Type::Boolean, boolean(false))};
        k.outputs = {out("Rows", Type::Any), out("Header", Type::Text), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string path = firstText((*a.inTrees)[0]);
            if (path.empty()) {
                error = tr("Choose a file to read.");
                return false;
            }
            const char sep = separatorOf(firstText((*a.inTrees)[1]));
            if (!sep) {
                error = tr("Separator is one character, or \"tab\" or \"space\".");
                return false;
            }
            std::ifstream f(path, std::ios::binary);
            if (!f) {
                error = tr("Cannot read \"%1\".", path);
                return false;
            }
            std::stringstream ss;
            ss << f.rdbuf();
            std::string text = ss.str();
            if (text.rfind("\xEF\xBB\xBF", 0) == 0) text.erase(0, 3);  // a byte-order mark
            auto rows = parseCsv(text, sep);
            Tree head;
            if (firstYes((*a.inTrees)[2], false) && !rows.empty()) {
                for (const std::string& c : rows.front()) head.at({0}).push_back(Value::text(c));
                rows.erase(rows.begin());
            }
            // One branch per row; cells that read as numbers become numbers.
            Tree out;
            for (size_t r = 0; r < rows.size(); ++r) {
                Data& d = out.at({int(r)});
                for (const std::string& c : rows[r]) d.push_back(readTyped(c));
            }
            (*a.outTrees)[0] = std::move(out);
            (*a.outTrees)[1] = std::move(head);
            (*a.outTrees)[2] = Tree::list({Value::integer((long long)rows.size())});
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("data.csv.write", "Write CSV", "Data");
        k.wholeTree = true;
        k.inputs = {treeInput("Path", Type::Text), treeInput("Data", Type::Any), treeInput("Separator", Type::Text, text(",")),
                    treeInput("Write", Type::Boolean, boolean(false))};
        k.outputs = {out("Written", Type::Boolean), out("Lines", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            // Each branch of Data is a row. Nothing is written until Write is on, and only to the path given.
            std::vector<std::vector<std::string>> rows;
            for (const Branch& b : (*a.inTrees)[1].branches) {
                rows.emplace_back();
                for (const Value& v : b.items) rows.back().push_back(toText(v));
            }
            const long long lines = (long long)rows.size();
            if (!firstYes((*a.inTrees)[3], false)) {
                (*a.outTrees)[0] = Tree::list({Value::boolean(false)});
                (*a.outTrees)[1] = Tree::list({Value::integer(lines)});
                return true;
            }
            const char sep = separatorOf(firstText((*a.inTrees)[2]));
            if (!sep) {
                error = tr("Separator is one character, or \"tab\" or \"space\".");
                return false;
            }
            const std::string path = firstText((*a.inTrees)[0]);
            std::string why;
            if (!writablePath(path, why)) {
                error = why;
                return false;
            }
            std::ofstream f(path, std::ios::binary | std::ios::trunc);
            f << writeCsv(rows, sep);
            if (!f) {
                error = tr("Cannot write \"%1\".", path);
                return false;
            }
            (*a.outTrees)[0] = Tree::list({Value::boolean(true)});
            (*a.outTrees)[1] = Tree::list({Value::integer(lines)});
            return true;
        };
        ks.push_back(std::move(k));
    }

    // What each kind does, for the library and the help.
    static const std::pair<const char*, const char*> said[] = {
        {"panel.diamond", QT_TRANSLATE_NOOP("DNURBS", "Diamond panels on a surface; Make: 0 outlines, 1 surfaces, 2 meshes")},
        {"panel.quad", QT_TRANSLATE_NOOP("DNURBS", "Four-sided panels, one per cell of the surface's U x V grid")},
        {"panel.tri.a", QT_TRANSLATE_NOOP("DNURBS", "Each cell of the grid cut into two triangles from its first corner")},
        {"panel.tri.b", QT_TRANSLATE_NOOP("DNURBS", "Each cell of the grid cut into two triangles along its other diagonal")},
        {"panel.staggered", QT_TRANSLATE_NOOP("DNURBS", "Four-sided panels laid like bricks: every other row moved half a cell")},
        {"panel.hexagon", QT_TRANSLATE_NOOP("DNURBS", "Six-sided cells on a surface, cut at its edges")},
        {"panel.planarize", QT_TRANSLATE_NOOP("DNURBS", "Panel outlines (closed polylines sharing corners, such as Hexagon Cells on a curved surface) made flat by moving their corners as little as it goes, neighbours keeping their shared corners; Deviation is how far each panel's corners still are from its plane, Moved how far its corners went, Surfaces the flat panels filled")},
        {"shape.klein", QT_TRANSLATE_NOOP("DNURBS", "A Klein bottle: a closed surface with only one side")},
        {"shape.mobius", QT_TRANSLATE_NOOP("DNURBS", "A Moebius strip: a band with a half twist and one side")},
        {"shape.enneper", QT_TRANSLATE_NOOP("DNURBS", "Enneper's minimal surface")},
        {"shape.boy", QT_TRANSLATE_NOOP("DNURBS", "Boy's surface: the projective plane in space")},
        {"shape.dini", QT_TRANSLATE_NOOP("DNURBS", "Dini's surface: a twisted pseudosphere")},
        {"shape.torusknot", QT_TRANSLATE_NOOP("DNURBS", "A tube round a (P, Q) torus knot")},
        {"shape.helicoid", QT_TRANSLATE_NOOP("DNURBS", "A helicoid: a straight line turning as it rises")},
        {"shape.catenoid", QT_TRANSLATE_NOOP("DNURBS", "A catenoid: a hanging chain turned round an axis")},
        {"shape.hypar", QT_TRANSLATE_NOOP("DNURBS", "A hyperbolic paraboloid (saddle) over a square")},
        {"shape.scherk", QT_TRANSLATE_NOOP("DNURBS", "Scherk's first minimal surface over a square")},
        {"shape.sphere", QT_TRANSLATE_NOOP("DNURBS", "A sphere from its longitude and latitude")},
        {"shape.torus", QT_TRANSLATE_NOOP("DNURBS", "A torus from the ring's and the tube's radius")},
        {"struct.spacetruss", QT_TRANSLATE_NOOP("DNURBS", "A two-layer space truss on a surface: top and bottom chords and the web between")},
        {"struct.diagrid", QT_TRANSLATE_NOOP("DNURBS", "Diagonal members making diamonds on a surface, with rings if wanted")},
        {"struct.quadtruss", QT_TRANSLATE_NOOP("DNURBS", "A box truss along a curve: four chords, a square at each station, diagonals")},
        {"learn.kmeans", QT_TRANSLATE_NOOP("DNURBS", "Numbers or points grouped into clusters round their centres (k-means)")},
        {"learn.gmm", QT_TRANSLATE_NOOP("DNURBS", "Numbers or points grouped by a mixture of Gaussian distributions")},
        {"learn.linear", QT_TRANSLATE_NOOP("DNURBS", "The straight line that fits X and Y best (least squares)")},
        {"learn.polynomial", QT_TRANSLATE_NOOP("DNURBS", "The polynomial of a degree that fits X and Y best (least squares)")},
        {"learn.knn", QT_TRANSLATE_NOOP("DNURBS", "Each query given the label most of its nearest training items have")},
        {"data.csv.read", QT_TRANSLATE_NOOP("DNURBS", "A CSV file read into rows (one branch each)")},
        {"data.csv.write", QT_TRANSLATE_NOOP("DNURBS", "Rows (one branch each) written to a CSV file when Write is on")},
    };
    for (const auto& [key, line] : said) addKindDescription(key, line);
    return ks;
}

const bool added = addKindSource(panelShapeKinds);

}  // namespace

namespace psl {

const std::vector<std::string>& panelShapeWords()
{
    (void)added;
    static const std::vector<std::string> w = {
        // categories
        QT_TRANSLATE_NOOP("DNURBS", "Panels"), QT_TRANSLATE_NOOP("DNURBS", "Shapes"), QT_TRANSLATE_NOOP("DNURBS", "Structure"),
        QT_TRANSLATE_NOOP("DNURBS", "Learn"), QT_TRANSLATE_NOOP("DNURBS", "Data"),
        // names
        QT_TRANSLATE_NOOP("DNURBS", "Diamond Panels"), QT_TRANSLATE_NOOP("DNURBS", "Quad Panels"),
        QT_TRANSLATE_NOOP("DNURBS", "Triangle Panels A"), QT_TRANSLATE_NOOP("DNURBS", "Triangle Panels B"),
        QT_TRANSLATE_NOOP("DNURBS", "Staggered Panels"), QT_TRANSLATE_NOOP("DNURBS", "Hexagon Cells"),
        QT_TRANSLATE_NOOP("DNURBS", "Klein Bottle"), QT_TRANSLATE_NOOP("DNURBS", "Moebius Strip"),
        QT_TRANSLATE_NOOP("DNURBS", "Enneper Surface"), QT_TRANSLATE_NOOP("DNURBS", "Boy Surface"),
        QT_TRANSLATE_NOOP("DNURBS", "Dini Surface"), QT_TRANSLATE_NOOP("DNURBS", "Torus Knot"), QT_TRANSLATE_NOOP("DNURBS", "Helicoid"),
        QT_TRANSLATE_NOOP("DNURBS", "Catenoid"), QT_TRANSLATE_NOOP("DNURBS", "Hyperbolic Paraboloid"),
        QT_TRANSLATE_NOOP("DNURBS", "Scherk Surface"), QT_TRANSLATE_NOOP("DNURBS", "Parametric Sphere"),
        QT_TRANSLATE_NOOP("DNURBS", "Parametric Torus"), QT_TRANSLATE_NOOP("DNURBS", "Space Truss"), QT_TRANSLATE_NOOP("DNURBS", "Diagrid"),
        QT_TRANSLATE_NOOP("DNURBS", "Quad Truss"), QT_TRANSLATE_NOOP("DNURBS", "K-Means"), QT_TRANSLATE_NOOP("DNURBS", "Gaussian Mixture"),
        QT_TRANSLATE_NOOP("DNURBS", "Linear Regression"), QT_TRANSLATE_NOOP("DNURBS", "Polynomial Regression"),
        QT_TRANSLATE_NOOP("DNURBS", "Nearest Neighbour Classify"), QT_TRANSLATE_NOOP("DNURBS", "Read CSV"),
        QT_TRANSLATE_NOOP("DNURBS", "Write CSV"),
        // ports
        QT_TRANSLATE_NOOP("DNURBS", "Surface"), QT_TRANSLATE_NOOP("DNURBS", "U Count"), QT_TRANSLATE_NOOP("DNURBS", "V Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Make"), QT_TRANSLATE_NOOP("DNURBS", "Planar"), QT_TRANSLATE_NOOP("DNURBS", "Edge Cells"),
        QT_TRANSLATE_NOOP("DNURBS", "Centres"), QT_TRANSLATE_NOOP("DNURBS", "Normals"), QT_TRANSLATE_NOOP("DNURBS", "Plane"),
        QT_TRANSLATE_NOOP("DNURBS", "Size"), QT_TRANSLATE_NOOP("DNURBS", "Width"), QT_TRANSLATE_NOOP("DNURBS", "Extent"),
        QT_TRANSLATE_NOOP("DNURBS", "Turns"), QT_TRANSLATE_NOOP("DNURBS", "Rise"), QT_TRANSLATE_NOOP("DNURBS", "Tube Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "P"), QT_TRANSLATE_NOOP("DNURBS", "Q"), QT_TRANSLATE_NOOP("DNURBS", "Height"),
        QT_TRANSLATE_NOOP("DNURBS", "Twist"), QT_TRANSLATE_NOOP("DNURBS", "Radius"), QT_TRANSLATE_NOOP("DNURBS", "Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Shape"), QT_TRANSLATE_NOOP("DNURBS", "Points"), QT_TRANSLATE_NOOP("DNURBS", "Depth"),
        QT_TRANSLATE_NOOP("DNURBS", "Top"), QT_TRANSLATE_NOOP("DNURBS", "Bottom"), QT_TRANSLATE_NOOP("DNURBS", "Web"),
        QT_TRANSLATE_NOOP("DNURBS", "Nodes"), QT_TRANSLATE_NOOP("DNURBS", "Rings"), QT_TRANSLATE_NOOP("DNURBS", "Diagonals"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve"), QT_TRANSLATE_NOOP("DNURBS", "Count"), QT_TRANSLATE_NOOP("DNURBS", "Chords"),
        QT_TRANSLATE_NOOP("DNURBS", "Struts"), QT_TRANSLATE_NOOP("DNURBS", "Data"), QT_TRANSLATE_NOOP("DNURBS", "Clusters"),
        QT_TRANSLATE_NOOP("DNURBS", "Seed"), QT_TRANSLATE_NOOP("DNURBS", "Iterations"), QT_TRANSLATE_NOOP("DNURBS", "Labels"),
        QT_TRANSLATE_NOOP("DNURBS", "Weights"), QT_TRANSLATE_NOOP("DNURBS", "Probability"), QT_TRANSLATE_NOOP("DNURBS", "Coloured"),
        QT_TRANSLATE_NOOP("DNURBS", "X"), QT_TRANSLATE_NOOP("DNURBS", "Y"), QT_TRANSLATE_NOOP("DNURBS", "At"),
        QT_TRANSLATE_NOOP("DNURBS", "Slope"), QT_TRANSLATE_NOOP("DNURBS", "Intercept"), QT_TRANSLATE_NOOP("DNURBS", "R Squared"),
        QT_TRANSLATE_NOOP("DNURBS", "Fitted"), QT_TRANSLATE_NOOP("DNURBS", "Predicted"), QT_TRANSLATE_NOOP("DNURBS", "Degree"),
        QT_TRANSLATE_NOOP("DNURBS", "Coefficients"), QT_TRANSLATE_NOOP("DNURBS", "Training"), QT_TRANSLATE_NOOP("DNURBS", "Query"),
        QT_TRANSLATE_NOOP("DNURBS", "Neighbours"), QT_TRANSLATE_NOOP("DNURBS", "Label"), QT_TRANSLATE_NOOP("DNURBS", "Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Path"), QT_TRANSLATE_NOOP("DNURBS", "Separator"), QT_TRANSLATE_NOOP("DNURBS", "Header"),
        QT_TRANSLATE_NOOP("DNURBS", "Rows"), QT_TRANSLATE_NOOP("DNURBS", "Write"), QT_TRANSLATE_NOOP("DNURBS", "Written"),
        QT_TRANSLATE_NOOP("DNURBS", "Lines"), QT_TRANSLATE_NOOP("DNURBS", "Panels"),
    };
    return w;
}

}  // namespace psl

}  // namespace dn::nodes
