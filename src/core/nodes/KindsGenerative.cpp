// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72H (docs/commands/batch72_node_ecosystem.md, 72H 生成式小工具): the generative nodes. The work is in Generative.h;
// this file reads the inputs and hands the results on. Added with addKindSource.
//
//   Generative: agg.aggregate, gen.phyllotaxis, gen.ifs, gen.attractor, agent.flock, agent.crawl, agent.bundle
//   Structure:  lattice.conformal (struts following a solid's surface)      SDF: sdf.tpms_infill (graded TPMS in a solid)
//   Morph:      tween.curves (several, on a surface too), tween.meshes, tween.values (numbers, points, vectors, planes,
//               colours)
//   Curve:      shape.rect_area, shape.ellipse_area           Math: numbers.share, numbers.round_to
//   Model:      model.objects_by_key, model.bake_file
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>

#include "core/Document.h"
#include "core/EqualDistance.h"
#include "core/File3dm.h"
#include "core/FlatPanelFrame.h"
#include "core/FlatPanels.h"
#include "core/FlowForms.h"
#include "core/Interrupt.h"
#include "core/Membrane.h"
#include "core/MoreIntersect.h"
#include "core/Rebuild.h"
#include "core/Sdf.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/Tween.h"
#include "core/VoxelField.h"
#include "core/nodes/Generative.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/KindsVT.h"
#include "core/nodes/MeshCraft.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/ModelRefs.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace gn = dn::nodes::gen;
namespace cr = dn::nodes::craft;

constexpr const char* kGen = "Generative";

void describe(const std::string& key, const char* text) { addKindDescription(key, text); }

Port choicePort(const char* name, const char* fallback, std::vector<const char*> values)
{
    Port p = in(name, Type::Text, text(fallback));
    p.choices = [values] {
        std::vector<std::pair<std::string, std::string>> out;
        for (const char* v : values) out.push_back({v, v});
        return out;
    };
    return p;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool stopped(RunArgs& a) { return (a.ctx.cancel && a.ctx.cancel->load()) || dn::interrupted(); }
std::function<bool()> stopper(RunArgs& a)
{
    auto cancel = a.ctx.cancel;
    return [cancel] { return (cancel && cancel->load()) || dn::interrupted(); };
}

// A mesh of a value: a mesh, SubD or extrusion as it is drawn, a surface or polysurface meshed at the tolerance.
std::shared_ptr<const ON_Mesh> meshOfValue(const Value& v, double tol)
{
    const Value::Geometry* gp = v.asGeometry();
    if (!gp || !*gp) return nullptr;
    if (auto m = dn::meshOfObject(*gp)) return m;
    std::shared_ptr<const ON_Brep> keep;
    if (const ON_Brep* b = brepOf(Data{v}, keep))
        if (auto m = dn::meshOfBrep(*b, tol)) return std::shared_ptr<const ON_Mesh>(m.release());
    return nullptr;
}

std::vector<ON_3dPoint> pointsOf(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d) {
        if (const ON_3dPoint* p = v.asPoint()) {
            out.push_back(*p);
            continue;
        }
        if (const ON_Plane* pl = v.asPlane()) {
            out.push_back(pl->origin);
            continue;
        }
        const ON_Geometry* g = geometryOf(v);
        if (const ON_Point* p = ON_Point::Cast(g)) out.push_back(p->point);
        else if (const ON_Curve* c = ON_Curve::Cast(g)) {
            const ON_Interval dom = c->Domain();
            for (int i = 0; i <= 48; ++i) out.push_back(c->PointAt(dom.ParameterAt(i / 48.0)));
        } else if (const ON_PointCloud* pc = ON_PointCloud::Cast(g)) {
            for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
        }
    }
    return out;
}

Value lineValue(const ON_Line& l) { return geometry(std::make_unique<ON_LineCurve>(l)); }
Value polyValue(const ON_Polyline& p) { return geometry(std::make_unique<ON_PolylineCurve>(p)); }
Value meshValue(ON_Mesh m) { return geometry(new ON_Mesh(std::move(m))); }

// Tubes along polylines (radius r, 6 sides), one mesh.
ON_Mesh tubes(const std::vector<ON_Polyline>& lines, double r)
{
    ON_Mesh m;
    for (const auto& l : lines)
        if (l.Count() >= 2) cr::sweep(m, l, {}, cr::roundProfile(r, 6), false);
    if (m.m_F.Count()) {
        m.ComputeFaceNormals();
        m.ComputeVertexNormals();
    }
    return m;
}

bool countIn(const Data& d, int lo, int hi, int& n, const char* what, std::string& error)
{
    const long long v = integerOf(d);
    if (v < lo || v > hi) return error = tr("%1 must be %2 to %3.", std::string(what), lo, hi), false;
    n = int(v);
    return true;
}

std::shared_ptr<TriangleTree> closedTree(const Value& v, double tol)
{
    auto m = meshOfValue(v, tol);
    if (!m) return nullptr;
    auto t = std::make_shared<TriangleTree>(trianglesOfMeshes({m.get()}));
    return t->empty() ? nullptr : t;
}

// ================================================================ part 1: aggregation

NodeKind aggregateKind()
{
    NodeKind k = kind("agg.aggregate", "Aggregate Parts", kGen);
    k.inputs = {whole("Parts", Type::Geometry),
                maybe(whole("Names", Type::Text)),
                maybe(whole("Connectors", Type::Any)),
                maybe(whole("Connector Parts", Type::Integer)),
                in("Rules", Type::Text, text("")),
                in("Count", Type::Integer, integer(30)),
                choicePort("Mode", "Random", {"Random", "Grammar", "Field"}),
                in("Turns", Type::Integer, integer(4)),
                in("Seed", Type::Integer, integer(1)),
                maybe(whole("Attractors", Type::Any)),
                maybe(in("Boundary", Type::Geometry)),
                in("Collide", Type::Boolean, boolean(true)),
                in("Start", Type::Plane, plane(ON_Plane::World_xy))};
    k.outputs = {out("Parts", Type::Geometry), out("Names", Type::Text), out("Frames", Type::Plane), out("Links", Type::Geometry),
                 out("Open Connectors", Type::Plane), out("Report", Type::Text)};
    for (auto& o : k.outputs) o.list = true;
    k.outputs[3].aside = k.outputs[4].aside = true;
    k.run = [](RunArgs& a, std::string& error) {
        const double tol = tolerance(a.ctx);
        std::vector<gn::AggPart> parts;
        for (const Value& v : a.in[0]) {
            auto m = meshOfValue(v, tol);
            if (!m || m->m_F.Count() == 0) return error = tr("Parts takes meshes, SubDs or solids (one per kind of part)."), false;
            gn::AggPart p;
            p.mesh = *m;
            parts.push_back(std::move(p));
        }
        if (parts.empty()) return error = tr("Parts: give at least one part."), false;
        if (parts.size() > 64) return error = tr("At most %1 kinds of part.", 64), false;
        for (size_t i = 0; i < parts.size(); ++i) {
            std::string nm = i < a.in[1].size() ? toText(a.in[1][i]) : std::string();
            if (nm.empty()) nm = std::string(1, char('A' + int(i % 26))) + (i >= 26 ? std::to_string(i / 26) : std::string());
            parts[i].name = nm;
        }
        // Connectors: planes (z out of the part) or points (z from the part's centre out through the point).
        const Data& cons = a.in[2];
        const Data& owners = a.in[3];
        if (!cons.empty()) {
            if (owners.empty() && parts.size() > 1)
                return error = tr("Connector Parts: say which part each connector belongs to (0, 1 ...) when there are several parts."), false;
            for (size_t i = 0; i < cons.size(); ++i) {
                long long owner = 0;
                if (!owners.empty()) {
                    const auto c = convert(owners[std::min(i, owners.size() - 1)], Type::Integer);
                    owner = c && c->asInteger() ? *c->asInteger() : 0;
                }
                if (owner < 0 || owner >= (long long)parts.size()) return error = tr("Connector Parts: %1 is not a part (0 to %2).", owner, int(parts.size()) - 1), false;
                gn::AggPart& P = parts[size_t(owner)];
                ON_Plane pl;
                if (const ON_Plane* q = cons[i].asPlane()) pl = *q;
                else if (const auto pt = convert(cons[i], Type::Point); pt && pt->asPoint()) {
                    const ON_3dPoint c = P.mesh.BoundingBox().Center();
                    ON_3dVector z = *pt->asPoint() - c;
                    if (!z.Unitize()) z = ON_3dVector(0, 0, 1);
                    pl = ON_Plane(*pt->asPoint(), z);
                } else return error = tr("Connectors takes planes (z pointing out of the part) or points."), false;
                P.connectors.push_back(pl);
            }
        }
        for (auto& P : parts)
            if (P.connectors.empty()) P.connectors = gn::boxConnectors(P.mesh.BoundingBox());
        std::string why;
        const std::vector<gn::AggRule> rules = gn::parseAggRules(words(a.in[4]), why);
        if (!why.empty()) return error = tr(why.c_str()), false;
        gn::AggOptions o;
        if (!countIn(a.in[5], 1, 5000, o.count, "Count", error)) return false;
        const std::string mode = lower(words(a.in[6]));
        if (mode == "random" || mode.empty()) o.mode = gn::AggMode::Random;
        else if (mode == "grammar") o.mode = gn::AggMode::Grammar;
        else if (mode == "field") o.mode = gn::AggMode::Field;
        else return error = tr("Mode is Random, Grammar or Field."), false;
        if (!countIn(a.in[7], 1, 12, o.turns, "Turns", error)) return false;
        o.seed = unsigned(integerOf(a.in[8]));
        o.attractors = pointsOf(a.in[9]);
        std::shared_ptr<TriangleTree> bound;
        if (!a.in[10].empty() && geometryOf(a.in[10])) {
            bound = closedTree(a.in[10][0], tol);
            if (!bound) return error = tr("Boundary takes a closed mesh or solid."), false;
            o.boundary = bound.get();
        }
        o.collide = yes(a.in[11]);
        o.startPlane = planeOf(a.in[12]);
        o.stop = stopper(a);
        // Check the rules name parts there are.
        for (const auto& r : rules)
            for (const std::string* nm : {&r.a, &r.b}) {
                if (nm->empty()) continue;
                bool found = false;
                for (const auto& P : parts) found = found || lower(P.name) == lower(*nm);
                if (!found) return error = tr("The rules name part %1, which is not among Names.", *nm), false;
            }
        const gn::AggResult r = gn::aggregate(parts, rules, o);
        if (!r.why.empty()) return error = tr(r.why.c_str()), false;
        for (const auto& p : r.placed) {
            // The part as it came in (a solid stays a solid); its mesh when it cannot be moved that way.
            Value moved;
            std::string whyNot;
            if (transformValue(a.in[0][size_t(p.part)], p.xform, moved, whyNot)) a.out[0].push_back(std::move(moved));
            else {
                auto m = std::make_unique<ON_Mesh>(parts[size_t(p.part)].mesh);
                m->Transform(p.xform);
                a.out[0].push_back(geometry(std::move(m)));
            }
            a.out[1].push_back(Value::text(parts[size_t(p.part)].name));
            ON_Plane f = ON_Plane::World_xy;
            f.Transform(p.xform);
            a.out[2].push_back(Value::plane(f));
        }
        for (const auto& [x, y] : r.links) {
            ON_3dPoint cx = parts[size_t(r.placed[size_t(x)].part)].mesh.BoundingBox().Center(), cy = parts[size_t(r.placed[size_t(y)].part)].mesh.BoundingBox().Center();
            cx.Transform(r.placed[size_t(x)].xform), cy.Transform(r.placed[size_t(y)].xform);
            a.out[3].push_back(lineValue(ON_Line(cx, cy)));
        }
        for (const ON_Plane& p : r.open) a.out[4].push_back(Value::plane(p));
        a.out[5].push_back(Value::text(std::to_string(r.placed.size()) + " parts placed, " + std::to_string(r.links.size()) + " joints, " +
                                       std::to_string(r.open.size()) + " connectors open; " + std::to_string(r.tried) + " tried, " +
                                       std::to_string(r.clashes) + " clashed, " + std::to_string(r.outside) + " outside"));
        if (int(r.placed.size()) < o.count)
            a.warnings.push_back(tr("Only %1 of %2 parts could be placed: no free connector takes another part (rules, clashes or the boundary).", int(r.placed.size()), o.count));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Discrete aggregation: parts with connectors joined one at a time, connector to connector (the new part's connector facing the free one, turned one of Turns ways about it). Connectors are planes, z out of the part (or points: z out from the part's centre); none: the middle of each side of its box. Rules A0>B1 (connector 0 of part A takes connector 1 of part B; * or nothing for any), one a line or separated by ';'; empty: anything joins anything. Mode Random picks free connectors and rules by chance (Seed); Grammar takes the rules in turn, each on the oldest connector it fits (a graph grammar); Field grows towards Attractors (points or curves; none: compact round the start). Parts never pass into one another (Collide) and stay inside Boundary. Complements WFC: WFC fills cells, this joins parts"));
    return k;
}

// ================================================================ part 2: phyllotaxis, IFS, attractors

NodeKind phyllotaxisKind()
{
    NodeKind k = kind("gen.phyllotaxis", "Phyllotaxis", kGen);
    k.inputs = {in("Count", Type::Integer, integer(300)), choicePort("Shape", "Disc", {"Disc", "Sphere", "Cylinder", "Cone", "Surface"}),
                in("Angle", Type::Number, num(137.50776405)), in("Spacing", Type::Number, num(1)), in("Radius", Type::Number, num(10)),
                in("Height", Type::Number, num(10)), maybe(in("Surface", Type::Geometry)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    k.outputs = {out("Points", Type::Point), out("Normals", Type::Vector), out("Sizes", Type::Number), out("Spirals", Type::Geometry), out("Families", Type::Integer)};
    for (auto& o : k.outputs) o.list = true;
    k.outputs[3].aside = true;
    k.run = [](RunArgs& a, std::string& error) {
        int n = 0;
        if (!countIn(a.in[0], 1, 200000, n, "Count", error)) return false;
        const std::string shape = lower(words(a.in[1]));
        const double angle = number(a.in[2]);
        if (!finite(angle, error)) return false;
        std::vector<gn::PhylloPoint> pts;
        if (shape == "surface") {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[6], keep);
            const ON_Surface* s = b && b->m_F.Count() ? b->m_F[0].SurfaceOf() : nullptr;
            if (!s) return error = tr("Shape Surface needs a Surface."), false;
            pts = gn::phyllotaxisOnSurface(*s, n, angle);
        } else {
            gn::PhylloOptions o;
            o.count = n, o.angle = angle, o.spacing = number(a.in[3]), o.radius = number(a.in[4]), o.height = number(a.in[5]);
            if (!(o.spacing > 0) || !(o.radius > 0) || !(o.height > 0)) return error = tr("Spacing, Radius and Height must be more than 0."), false;
            if (shape == "disc" || shape.empty()) o.shape = gn::PhylloShape::Disc;
            else if (shape == "sphere") o.shape = gn::PhylloShape::Sphere;
            else if (shape == "cylinder") o.shape = gn::PhylloShape::Cylinder;
            else if (shape == "cone") o.shape = gn::PhylloShape::Cone;
            else return error = tr("Shape is Disc, Sphere, Cylinder, Cone or Surface."), false;
            pts = gn::phyllotaxis(o);
            ON_Xform x;
            x.Rotation(ON_Plane::World_xy, planeOf(a.in[7]));
            for (auto& p : pts) p.p.Transform(x), p.normal.Transform(x);
        }
        for (const auto& p : pts) {
            a.out[0].push_back(Value::point(p.p));
            a.out[1].push_back(Value::vector(p.normal));
            a.out[2].push_back(Value::number(p.size));
        }
        int f1 = 0, f2 = 0;
        for (const auto& l : gn::parastichies(pts, &f1, &f2)) a.out[3].push_back(polyValue(l));
        if (f1) a.out[4].push_back(Value::integer(f1)), a.out[4].push_back(Value::integer(f2));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Points set out as seeds in a sunflower head (Vogel's model): each Angle (the golden angle 137.5 by default) round from the last. Disc: point k at Spacing times the square root of k from the centre; Sphere, Cylinder, Cone of Radius and Height: by equal area, so they spread evenly; Surface: by equal area along the surface's v, round its u. Sizes is about half the gap to the nearest point (to scale seeds, scales, studs); Spirals are the two families of spirals the eye sees, joining every F-th point, F the Fibonacci numbers given in Families"));
    return k;
}

NodeKind ifsKind()
{
    NodeKind k = kind("gen.ifs", "Iterated Function System", kGen);
    k.inputs = {choicePort("Preset", "Fern", {"Fern", "Sierpinski", "Carpet", "Tree", "Maple", "Custom", "Dragon", "Levy", "Koch", "Arrowhead"}),
                in("Iterations", Type::Integer, integer(10)), in("Count", Type::Integer, integer(20000)), in("Size", Type::Number, num(10)),
                in("Maps", Type::Text, text("")), in("Seed", Type::Integer, integer(1)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    k.outputs = {out("Points", Type::Point), out("Cloud", Type::Geometry), out("Curve", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        static const std::map<std::string, gn::IfsPreset> names = {
            {"fern", gn::IfsPreset::Fern},     {"sierpinski", gn::IfsPreset::Sierpinski}, {"carpet", gn::IfsPreset::Carpet}, {"tree", gn::IfsPreset::Tree},
            {"maple", gn::IfsPreset::Maple},   {"custom", gn::IfsPreset::Custom},         {"dragon", gn::IfsPreset::Dragon}, {"levy", gn::IfsPreset::Levy},
            {"koch", gn::IfsPreset::Koch},     {"arrowhead", gn::IfsPreset::Arrowhead}};
        const auto it = names.find(lower(words(a.in[0])));
        if (it == names.end()) return error = tr("Preset is Fern, Sierpinski, Carpet, Tree, Maple, Custom, Dragon, Levy, Koch or Arrowhead."), false;
        const gn::IfsPreset p = it->second;
        const double size = number(a.in[3]);
        if (!(size > 0)) return error = tr("Size must be more than 0."), false;
        std::vector<ON_2dPoint> pts;
        if (gn::ifsIsCurve(p)) {
            int iter = 0;
            const int most = p == gn::IfsPreset::Koch ? 8 : p == gn::IfsPreset::Arrowhead ? 10 : 18;
            if (!countIn(a.in[1], 0, most, iter, "Iterations", error)) return false;
            pts = gn::ifsCurve(p, iter);
        } else {
            std::vector<gn::AffineMap> maps;
            if (p == gn::IfsPreset::Custom) {
                std::string why;
                maps = gn::parseMaps(words(a.in[4]), why);
                if (!why.empty()) return error = tr(why.c_str()), false;
                if (maps.empty()) return error = tr("Custom needs Maps: a b c d e f (and a weight) for each map, separated by ';'."), false;
            } else maps = gn::ifsMaps(p);
            int count = 0;
            if (!countIn(a.in[2], 10, 2000000, count, "Count", error)) return false;
            pts = gn::chaosGame(maps, count, unsigned(integerOf(a.in[5])));
            for (const auto& q : pts)
                if (std::abs(q.x) > 1e9 || std::abs(q.y) > 1e9) return error = tr("The maps do not shrink: the points run away (each map must make things smaller)."), false;
        }
        if (pts.empty()) return error = tr("Nothing was made."), false;
        // Fitted to Size (its larger side), its lower left corner at the plane's origin.
        ON_BoundingBox b;
        for (const auto& q : pts) b.Set(ON_3dPoint(q.x, q.y, 0), true);
        const double big = std::max({b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y, 1e-300});
        const double s = size / big;
        const ON_Plane pl = planeOf(a.in[6]);
        auto put = [&](const ON_2dPoint& q) { return pl.PointAt((q.x - b.m_min.x) * s, (q.y - b.m_min.y) * s); };
        if (gn::ifsIsCurve(p)) {
            ON_Polyline l;
            for (const auto& q : pts) l.Append(put(q));
            a.out[2].push_back(polyValue(l));
            for (int i = 0; i < l.Count() && i < 200000; ++i) a.out[0].push_back(Value::point(l[i]));
        } else {
            auto cloud = std::make_unique<ON_PointCloud>();
            for (const auto& q : pts) cloud->AppendPoint(put(q));
            const int show = std::min(int(pts.size()), 50000);
            for (int i = 0; i < show; ++i) a.out[0].push_back(Value::point(cloud->m_P[i]));
            if (int(pts.size()) > show && a.item == 0) a.warnings.push_back(tr("Points gives the first %1; Cloud has all %2.", show, int(pts.size())));
            a.out[1].push_back(geometry(std::move(cloud)));
        }
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Fractals from a few maps used again and again. Point sets by the chaos game (Count points, Seed): Fern (Barnsley's), Sierpinski triangle, Carpet, Tree, Maple, or Custom Maps (a b c d e f and a weight for each, separated by ';': x' = a x + b y + e, y' = c x + d y + f). Curves by rewriting, Iterations deep: Dragon, Levy C, Koch snowflake, Sierpinski Arrowhead. Fitted to Size on Plane. For patterns, engraving, leaves and edges"));
    return k;
}

NodeKind attractorKind()
{
    NodeKind k = kind("gen.attractor", "Strange Attractor", kGen);
    k.inputs = {choicePort("Type", "Lorenz", {"Lorenz", "Rossler", "Aizawa", "Thomas", "Halvorsen", "Chen", "Dadras"}),
                in("Steps", Type::Integer, integer(4000)), in("Step", Type::Number, num(0)), in("Trails", Type::Integer, integer(1)),
                in("Skip", Type::Integer, integer(200)), in("Size", Type::Number, num(20)), in("Thickness", Type::Number, num(0)),
                in("Seed", Type::Integer, integer(1)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    k.outputs = {out("Curves", Type::Geometry), out("Mesh", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        static const std::map<std::string, gn::AttractorType> names = {
            {"lorenz", gn::AttractorType::Lorenz},       {"rossler", gn::AttractorType::Rossler}, {"aizawa", gn::AttractorType::Aizawa},
            {"thomas", gn::AttractorType::Thomas},       {"halvorsen", gn::AttractorType::Halvorsen}, {"chen", gn::AttractorType::Chen},
            {"dadras", gn::AttractorType::Dadras}};
        const auto it = names.find(lower(words(a.in[0])));
        if (it == names.end()) return error = tr("Type is Lorenz, Rossler, Aizawa, Thomas, Halvorsen, Chen or Dadras."), false;
        int steps = 0, trails = 0, skip = 0;
        if (!countIn(a.in[1], 10, 500000, steps, "Steps", error) || !countIn(a.in[3], 1, 200, trails, "Trails", error) ||
            !countIn(a.in[4], 0, 100000, skip, "Skip", error))
            return false;
        const double dt = number(a.in[2]), size = number(a.in[5]), thick = number(a.in[6]);
        if (!finite(dt, error) || dt < 0 || !(size > 0) || !finite(thick, error)) return error = tr("Step must be 0 or more, Size more than 0."), false;
        auto ls = gn::attractorTrails(it->second, trails, steps, dt, skip, gn::attractorStart(it->second), unsigned(integerOf(a.in[7])));
        if (ls.empty()) return error = tr("The trail ran away (a smaller Step)."), false;
        ON_BoundingBox b;
        for (const auto& l : ls)
            for (int i = 0; i < l.Count(); ++i) b.Set(l[i], true);
        const ON_3dVector d = b.Diagonal();
        const double s = size / std::max({d.x, d.y, d.z, 1e-300});
        const ON_3dPoint c = b.Center();
        const ON_Plane pl = planeOf(a.in[8]);
        for (auto& l : ls)
            for (int i = 0; i < l.Count(); ++i) {
                const ON_3dVector q = (l[i] - c) * s;
                l[i] = pl.origin + pl.xaxis * q.x + pl.yaxis * q.y + pl.zaxis * q.z;
            }
        for (const auto& l : ls) a.out[0].push_back(polyValue(l));
        if (thick > 0) a.out[1].push_back(meshValue(tubes(ls, thick / 2)));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "The trail of a point carried by a chaotic flow: Lorenz, Rossler, Aizawa, Thomas, Halvorsen, Chen or Dadras, Steps steps of Step (0: the system's own) after Skip steps of settling, by Runge-Kutta. Trails more than 1 start that many points close together (by Seed), which part ways. Fitted to Size centred on Plane; Thickness above 0 gives the trails as tubes too: sculpture, wire, light paths"));
    return k;
}

// ================================================================ part 3: agents

NodeKind flockKind()
{
    NodeKind k = kind("agent.flock", "Flock", kGen);
    k.inputs = {in("Count", Type::Integer, integer(60)),       in("Steps", Type::Integer, integer(200)),     in("Separation", Type::Number, num(1.5)),
                in("Alignment", Type::Number, num(1)),         in("Cohesion", Type::Number, num(1)),         in("Radius", Type::Number, num(2)),
                in("Speed", Type::Number, num(0.3)),           in("Size", Type::Number, num(10)),            maybe(in("Mesh", Type::Geometry)),
                maybe(in("Bounds", Type::Geometry)),           maybe(whole("Attractors", Type::Any)),        in("Attraction", Type::Number, num(0.5)),
                in("Thickness", Type::Number, num(0)),         in("Seed", Type::Integer, integer(1)),        in("Centre", Type::Point, point(0, 0, 0))};
    k.outputs = {out("Trails", Type::Geometry), out("Points", Type::Point), out("Headings", Type::Vector), out("Mesh", Type::Geometry)};
    k.outputs[0].list = k.outputs[1].list = k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        gn::FlockOptions o;
        if (!countIn(a.in[0], 1, 5000, o.count, "Count", error) || !countIn(a.in[1], 1, 20000, o.steps, "Steps", error)) return false;
        if ((long long)o.count * o.steps > 20000000LL) return error = tr("Count times Steps is at most %1.", 20000000), false;
        o.separation = number(a.in[2]), o.alignment = number(a.in[3]), o.cohesion = number(a.in[4]);
        o.radius = number(a.in[5]), o.speed = number(a.in[6]), o.size = number(a.in[7]);
        if (!(o.radius > 0) || !(o.speed > 0) || !(o.size > 0)) return error = tr("Radius, Speed and Size must be more than 0."), false;
        const double tol = tolerance(a.ctx);
        gn::AgentSurface surf;
        if (!a.in[8].empty() && geometryOf(a.in[8])) {
            auto m = meshOfValue(a.in[8][0], tol);
            if (!m) return error = tr("Mesh takes a mesh, SubD or surface for the agents to move on."), false;
            surf = gn::agentSurface(*m);
            o.surface = &surf;
        }
        std::shared_ptr<TriangleTree> bounds;
        if (!a.in[9].empty() && geometryOf(a.in[9])) {
            bounds = closedTree(a.in[9][0], tol);
            if (!bounds) return error = tr("Bounds takes a closed mesh or solid."), false;
            o.bounds = bounds.get();
            o.centre = bounds->box().Center();
            o.size = std::min(o.size, 0.5 * bounds->box().Diagonal().Length());
        } else o.centre = pointOf(a.in[14]);
        o.attractors = pointsOf(a.in[10]);
        o.attraction = number(a.in[11]);
        o.seed = unsigned(integerOf(a.in[13]));
        o.stop = stopper(a);
        std::vector<ON_3dVector> heads;
        const auto trails = gn::flock(o, &heads);
        if (stopped(a)) return error = tr("Stopped."), false;
        for (const auto& t : trails) {
            a.out[0].push_back(polyValue(t));
            a.out[1].push_back(Value::point(t[t.Count() - 1]));
        }
        for (const auto& h : heads) a.out[2].push_back(Value::vector(h));
        const double thick = number(a.in[12]);
        if (thick > 0) a.out[3].push_back(meshValue(tubes(trails, thick / 2)));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "A flock (Reynolds' boids): Count agents, each step turning away from neighbours too close (Separation), towards their heading (Alignment) and their middle (Cohesion), seeing Radius round them, moving Speed a step, Steps steps. In a space Size across round Centre, inside Bounds (a closed mesh or solid), or on Mesh (a mesh, SubD or surface: they move along it, so the trails become a pattern on it); drawn to Attractors (points or curves) by Attraction. Trails are where each went; Thickness above 0 gives them as tubes"));
    return k;
}

NodeKind crawlKind()
{
    NodeKind k = kind("agent.crawl", "Trail Crawlers", kGen);
    k.inputs = {in("Mesh", Type::Geometry),                      in("Count", Type::Integer, integer(150)),     in("Steps", Type::Integer, integer(300)),
                in("Step Length", Type::Number, num(0)),         choicePort("Follow", "Trail", {"Trail", "Slope", "Wander"}),
                in("Sensor Angle", Type::Number, num(35)),       in("Sensor Distance", Type::Number, num(0)),  in("Turn Angle", Type::Number, num(25)),
                in("Decay", Type::Number, num(0.05)),            in("Wander", Type::Number, num(10)),          maybe(whole("Starts", Type::Any)),
                in("Down", Type::Vector, vector(0, 0, -1)),      in("Thickness", Type::Number, num(0)),        in("Seed", Type::Integer, integer(1))};
    k.outputs = {out("Trails", Type::Geometry), out("Density", Type::Number), out("Density Mesh", Type::Geometry), out("Mesh", Type::Geometry)};
    k.outputs[0].list = k.outputs[1].list = true;
    k.outputs[2].aside = true;
    k.run = [](RunArgs& a, std::string& error) {
        const double tol = tolerance(a.ctx);
        if (a.in[0].empty()) return error = tr("Mesh takes a mesh, SubD or surface to crawl on."), false;
        auto m = meshOfValue(a.in[0][0], tol);
        if (!m || m->m_F.Count() == 0) return error = tr("Mesh takes a mesh, SubD or surface to crawl on."), false;
        PolyMesh pm = weldPoints(polyFromMesh(*m), std::max(tol * 1e-3, 1e-9));
        gn::CrawlOptions o;
        if (!countIn(a.in[1], 1, 5000, o.count, "Count", error) || !countIn(a.in[2], 1, 20000, o.steps, "Steps", error)) return false;
        if ((long long)o.count * o.steps > 10000000LL) return error = tr("Count times Steps is at most %1.", 10000000), false;
        const double size = m->BoundingBox().Diagonal().Length();
        o.stepLength = number(a.in[3]);
        if (!(o.stepLength > 0)) o.stepLength = size / 200;
        const std::string f = lower(words(a.in[4]));
        if (f == "trail" || f.empty()) o.follow = gn::CrawlFollow::Trail;
        else if (f == "slope") o.follow = gn::CrawlFollow::Slope;
        else if (f == "wander") o.follow = gn::CrawlFollow::Wander;
        else return error = tr("Follow is Trail, Slope or Wander."), false;
        o.sensorAngle = number(a.in[5]), o.sensorDistance = number(a.in[6]), o.turnAngle = number(a.in[7]);
        if (!(o.sensorDistance > 0)) o.sensorDistance = 4 * o.stepLength;
        o.decay = std::clamp(number(a.in[8]), 0.0, 1.0);
        o.wander = number(a.in[9]);
        o.starts = pointsOf(a.in[10]);
        o.down = vectorOf(a.in[11]);
        o.seed = unsigned(integerOf(a.in[13]));
        o.stop = stopper(a);
        const gn::CrawlResult r = gn::crawl(pm, o);
        if (stopped(a)) return error = tr("Stopped."), false;
        for (const auto& t : r.trails) a.out[0].push_back(polyValue(t));
        for (double d : r.density) a.out[1].push_back(Value::number(d));
        ON_Mesh dm = meshFromPoly(pm);
        dm.m_C.SetCount(0);
        if (dm.m_V.Count() == int(r.density.size()) || dm.m_V.Count() >= int(r.density.size())) {
            dm.m_C.Reserve(dm.m_V.Count());
            for (int i = 0; i < dm.m_V.Count(); ++i) {
                const double d = i < int(r.density.size()) ? std::sqrt(r.density[size_t(i)]) : 0;
                dm.m_C.Append(blendColour(ON_Color(235, 232, 225), ON_Color(170, 40, 30), d));
            }
        }
        a.out[2].push_back(meshValue(std::move(dm)));
        const double thick = number(a.in[12]);
        if (thick > 0) a.out[3].push_back(meshValue(tubes(r.trails, thick / 2)));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Agents crawling over a mesh, SubD or surface, leaving a trail that fades (Decay a step). Each looks ahead left, ahead and right (Sensor Angle, Sensor Distance) and turns by Turn Angle: Trail towards the most trail, so paths gather into veins and networks (stigmergy, as slime moulds and ants do); Slope downhill along Down (rivulets); Wander at random. Count agents (from Starts, or spread over the mesh), Steps steps of Step Length (0: 1/200 of the mesh). Trails are their paths; Density per mesh point and the Density Mesh coloured by it; Thickness above 0 gives tubes: grooves, ridges and patterns grown on a surface"));
    return k;
}

NodeKind bundleKind()
{
    NodeKind k = kind("agent.bundle", "Bundle Lines", kGen);
    k.inputs = {whole("Curves", Type::Geometry), in("Cycles", Type::Integer, integer(5)), in("Iterations", Type::Integer, integer(50)),
                in("Stiffness", Type::Number, num(0.1)), in("Compatibility", Type::Number, num(0.6)), in("Smooth", Type::Integer, integer(2)),
                in("Thickness", Type::Number, num(0))};
    k.outputs = {out("Curves", Type::Geometry), out("Mesh", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<ON_Polyline> lines;
        for (const Value& v : a.in[0]) {
            const ON_Curve* c = ON_Curve::Cast(geometryOf(v));
            if (!c) continue;
            ON_Polyline l;
            l.Append(c->PointAtStart());
            l.Append(c->PointAtEnd());
            lines.push_back(l);
        }
        if (lines.size() < 2) return error = tr("Curves: give at least two lines (or curves: their ends are used)."), false;
        if (lines.size() > 3000) return error = tr("At most %1 curves.", 3000), false;
        gn::BundleOptions o;
        if (!countIn(a.in[1], 1, 7, o.cycles, "Cycles", error) || !countIn(a.in[2], 1, 500, o.iterations, "Iterations", error) ||
            !countIn(a.in[5], 0, 50, o.smooth, "Smooth", error))
            return false;
        o.stiffness = number(a.in[3]), o.compatibility = number(a.in[4]);
        if (!finite(o.stiffness, error) || !finite(o.compatibility, error)) return false;
        o.stop = stopper(a);
        const auto out = gn::bundle(lines, o);
        if (stopped(a) || out.empty()) return error = tr("Stopped."), false;
        for (const auto& l : out) a.out[0].push_back(polyValue(l));
        const double thick = number(a.in[6]);
        if (thick > 0) a.out[1].push_back(meshValue(tubes(out, thick / 2)));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Lines gathered into bundles (force-directed edge bundling, Holten and van Wijk): lines alike in direction, length and place (Compatibility 0..1: how alike) pull each other's points together, springs (Stiffness) keep each line whole, over Cycles rounds of finer points; ends stay put. For flows, cables, roots, tendons, a diagram's links: give lines between points (a curve's ends are used)"));
    return k;
}

// ================================================================ part 4: lattices in a solid

double gradeFactor(const ON_3dPoint& p, double depth01, const std::vector<ON_3dPoint>& attractors, double reach)
{
    if (attractors.empty()) return depth01;
    double d = 1e300;
    for (const ON_3dPoint& q : attractors) d = std::min(d, p.DistanceTo(q));
    return std::clamp(d / std::max(reach, 1e-12), 0.0, 1.0);
}

NodeKind conformalLatticeKind()
{
    NodeKind k = kind("lattice.conformal", "Conformal Lattice", "Structure");
    k.inputs = {in("Solid", Type::Geometry),
                in("Cell", Type::Number, num(1)),
                in("Layers", Type::Integer, integer(4)),
                in("Grade", Type::Number, num(1.3)),
                choicePort("Pattern", "Crossed", {"Vertical", "Crossed", "Pyramid", "Octet"}),
                in("Radius", Type::Number, num(0.08)),
                in("Inner Radius", Type::Number, num(0.04)),
                maybe(whole("Attractors", Type::Any)),
                in("Reach", Type::Number, num(0)),
                in("Remesh", Type::Boolean, boolean(true))};
    k.outputs = {out("Struts", Type::Geometry), out("Nodes", Type::Point), out("Mesh", Type::Geometry), out("Skin", Type::Geometry), out("Depth", Type::Number),
                 out("Report", Type::Text)};
    k.outputs[0].list = k.outputs[1].list = k.outputs[4].list = true;
    k.outputs[3].aside = true;
    k.run = [](RunArgs& a, std::string& error) {
        const double tol = tolerance(a.ctx);
        if (a.in[0].empty()) return error = tr("Solid takes a closed mesh, SubD or solid."), false;
        auto m = meshOfValue(a.in[0][0], tol);
        if (!m || m->m_F.Count() == 0) return error = tr("Solid takes a closed mesh, SubD or solid."), false;
        gn::VolumeLatticeOptions o;
        o.cell = number(a.in[1]);
        if (!(o.cell > 0)) return error = tr("Cell must be more than 0."), false;
        if (!countIn(a.in[2], 1, 32, o.layers, "Layers", error)) return false;
        o.grade = number(a.in[3]);
        if (!(o.grade >= 0.25 && o.grade <= 4)) return error = tr("Grade is 0.25 to 4 (1: every layer the same; more: thicker deeper)."), false;
        const std::string pat = lower(words(a.in[4]));
        if (pat == "vertical") o.pattern = gn::LatticeCell::Vertical;
        else if (pat == "crossed" || pat.empty()) o.pattern = gn::LatticeCell::Crossed;
        else if (pat == "pyramid") o.pattern = gn::LatticeCell::Pyramid;
        else if (pat == "octet") o.pattern = gn::LatticeCell::Octet;
        else return error = tr("Pattern is Vertical, Crossed, Pyramid or Octet."), false;
        const double r0 = number(a.in[5]), r1 = number(a.in[6]);
        if (!finite(r0, error) || !finite(r1, error) || r0 < 0 || r1 < 0) return error = tr("Radius and Inner Radius must be 0 or more."), false;
        const std::vector<ON_3dPoint> attractors = pointsOf(a.in[7]);
        double reach = number(a.in[8]);
        o.remesh = yes(a.in[9]);
        auto cancel = a.ctx.cancel;
        o.progress = [&a, cancel](double t) {
            if ((cancel && cancel->load()) || dn::interrupted()) return false;
            return !a.ctx.progress || a.ctx.progress("Lattice", t);
        };
        const gn::VolumeLatticeResult r = gn::volumeLattice(*m, o);
        if (!r.why.empty()) return error = tr(r.why.c_str()), false;
        if (!(reach > 0)) reach = 0.5 * m->BoundingBox().Diagonal().Length();
        std::vector<double> rad, nodeRad;
        for (size_t i = 0; i < r.struts.size(); ++i) {
            const double t = gradeFactor(r.struts[i].PointAt(0.5), r.strutDepth[i], attractors, reach);
            rad.push_back(r0 + (r1 - r0) * t);
            a.out[0].push_back(lineValue(r.struts[i]));
        }
        for (size_t i = 0; i < r.nodes.size(); ++i) {
            const double t = gradeFactor(r.nodes[i], r.nodeDepth[i], attractors, reach);
            nodeRad.push_back(1.3 * (r0 + (r1 - r0) * t));
            a.out[1].push_back(Value::point(r.nodes[i]));
            a.out[4].push_back(Value::number(r.nodeDepth[i]));
        }
        if (r.struts.size() > 60000) a.warnings.push_back(tr("%1 struts: too many to make as tubes (at most %2); the lines are given.", (long long)r.struts.size(), 60000));
        else if (r0 > 0 || r1 > 0) a.out[2].push_back(meshValue(gn::strutTubes(r.struts, rad, r.nodes, nodeRad)));
        a.out[3].push_back(meshValue(meshFromPoly(r.skin)));
        a.out[5].push_back(Value::text(std::to_string(r.struts.size()) + " struts, " + std::to_string(r.nodes.size()) + " nodes, " + std::to_string(r.layers) +
                                       " layers, " + std::to_string(r.skin.f.size()) + " skin cells; " + std::to_string(r.dropped) + " columns stopped short where the solid is thin"));
        if (r.layers < o.layers) a.warnings.push_back(tr("Only %1 of %2 layers fit: the solid is not that thick anywhere.", r.layers, o.layers));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "A strut lattice filling a solid, its cells following the surface: the skin laid out in quads about Cell across (Remesh; off: its own faces), then layer under layer marched inwards along the solid's distance field, each Grade times as thick as the one above (stopping where the solid gets thin). Pattern as Lattice Between (Vertical, Crossed, Pyramid, Octet). Struts go from Radius at the skin to Inner Radius deepest; with Attractors, from Radius near them to Inner Radius Reach away. For light 3D-printed parts, jewellery, sculpture; SDF TPMS Infill makes the sheet kind"));
    return k;
}

Value carryGrid(std::shared_ptr<const ScalarGrid> grid, const char* name)
{
    SdfNode part;
    part.shape = SdfShape::Field;
    part.name = name;
    part.field = std::move(grid);
    SdfTree t;
    t.root.children.push_back(std::move(part));
    t.root.name = "SDF";
    return Value::geometry(std::make_shared<const ON_Mesh>(sdfCarrier(t)));
}

double tpmsAt(int type, double x, double y, double z)
{
    using std::cos;
    using std::sin;
    switch (type) {
    case 0: return sin(x) * cos(y) + sin(y) * cos(z) + sin(z) * cos(x);  // gyroid
    case 1: return cos(x) + cos(y) + cos(z);                             // Schwarz P
    case 2:                                                              // diamond
        return sin(x) * sin(y) * sin(z) + sin(x) * cos(y) * cos(z) + cos(x) * sin(y) * cos(z) + cos(x) * cos(y) * sin(z);
    case 3: return 3 * (cos(x) + cos(y) + cos(z)) + 4 * cos(x) * cos(y) * cos(z);  // neovius
    default: return 0;
    }
}

NodeKind tpmsInfillKind()
{
    NodeKind k = kind("sdf.tpms_infill", "SDF TPMS Infill", "SDF");
    k.inputs = {in("Solid", Type::Geometry),
                choicePort("Type", "Gyroid", {"Gyroid", "Schwarz P", "Diamond", "Neovius"}),
                in("Cell", Type::Number, num(4)),
                in("Inner Cell", Type::Number, num(0)),
                in("Thickness", Type::Number, num(0.4)),
                in("Inner Thickness", Type::Number, num(0)),
                in("Skin", Type::Number, num(0.5)),
                maybe(whole("Attractors", Type::Any)),
                in("Reach", Type::Number, num(0)),
                in("Resolution", Type::Integer, integer(96))};
    k.outputs = {out("SDF", Type::Geometry), out("Depth", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const double tol = tolerance(a.ctx);
        if (a.in[0].empty()) return error = tr("Solid takes a closed mesh, SubD or solid."), false;
        auto m = meshOfValue(a.in[0][0], tol);
        if (!m || m->m_F.Count() == 0) return error = tr("Solid takes a closed mesh, SubD or solid."), false;
        const std::string tn = lower(words(a.in[1]));
        int type = -1;
        if (tn == "gyroid" || tn.empty()) type = 0;
        else if (tn == "schwarz p" || tn == "primitive") type = 1;
        else if (tn == "diamond") type = 2;
        else if (tn == "neovius") type = 3;
        else return error = tr("Type is Gyroid, Schwarz P, Diamond or Neovius."), false;
        const double c0 = number(a.in[2]);
        double c1 = number(a.in[3]);
        const double t0 = number(a.in[4]);
        double t1 = number(a.in[5]);
        const double skin = number(a.in[6]);
        if (!(c0 > 0) || !(t0 > 0) || skin < 0 || !std::isfinite(skin)) return error = tr("Cell and Thickness must be more than 0, Skin 0 or more."), false;
        if (!(c1 > 0)) c1 = c0;
        if (!(t1 > 0)) t1 = t0;
        int res = 0;
        if (!countIn(a.in[9], 16, 256, res, "Resolution", error)) return false;
        const std::vector<ON_3dPoint> attractors = pointsOf(a.in[7]);
        double reach = number(a.in[8]);
        TriangleTree tree(trianglesOfMeshes({m.get()}));
        SolidFieldSettings s;
        s.cells = res;
        s.pad = 0;
        auto cancel = a.ctx.cancel;
        ScalarGrid g = solidSignedDistance(tree, s, [cancel](double) { return !(cancel && cancel->load()) && !dn::interrupted(); });
        if (g.count() == 0) return error = stopped(a) ? tr("Stopped.") : tr("The solid gave no distances."), false;
        double deepest = 0;
        for (float v : g.v) deepest = std::max(deepest, double(v));
        if (!(deepest > 0)) return error = tr("The solid has no inside (is it closed?)."), false;
        if (!(reach > 0)) reach = 0.5 * tree.box().Diagonal().Length();
        // The cell size changes smoothly. Position over the local cell alone would squeeze the sheets far from the
        // origin (the phase there changes with the cell size times the distance), so the phase is counted in cells
        // along the straight line from the deepest point: across the grading the cells are exactly the local size,
        // sideways they take the mean size along that line. With one size everywhere it is the plain surface.
        size_t deepId = 0;
        for (size_t id = 0; id < g.v.size(); ++id)
            if (g.v[id] > g.v[deepId]) deepId = id;
        const ON_3dPoint centre = g.node(deepId);
        const bool graded = std::abs(c1 - c0) > 1e-9 * c0;
        auto cellAt = [&](const ON_3dPoint& q, double inside) {
            return c0 + (c1 - c0) * gradeFactor(q, std::clamp(inside / deepest, 0.0, 1.0), attractors, reach);
        };
        const double cMin = std::min(c0, c1);
        std::vector<float> out(g.v.size());
        for (size_t kz = 0; kz < g.nz; ++kz) {
            if (stopped(a)) break;
            for (size_t j = 0; j < g.ny; ++j)
                for (size_t i = 0; i < g.nx; ++i) {
                    const size_t id = g.at(i, j, kz);
                    const ON_3dPoint p = g.node(i, j, kz);
                    const double inside = g.v[id];  // positive inside
                    const double t = gradeFactor(p, std::clamp(inside / deepest, 0.0, 1.0), attractors, reach);
                    const double cell = c0 + (c1 - c0) * t, thick = t0 + (t1 - t0) * t;
                    // The phase, in cells.
                    ON_3dVector q = (p - centre) / c0;
                    if (graded) {
                        const ON_3dVector off = p - centre;
                        const double L = off.Length();
                        const int n = std::clamp(int(std::ceil(L / (0.5 * cMin))), 2, 24);
                        double cells = 0;
                        for (int k = 0; k < n; ++k) {
                            const ON_3dPoint x = centre + off * ((k + 0.5) / n);
                            cells += (L / n) / cellAt(x, g.sample(x));
                        }
                        q = L > 0 ? off * (cells / L) : ON_3dVector(0, 0, 0);
                    }
                    const double X = 2 * ON_PI * q.x, Y = 2 * ON_PI * q.y, Z = 2 * ON_PI * q.z, e = 1e-3;
                    const double v = tpmsAt(type, X, Y, Z);
                    const double gx = tpmsAt(type, X + e, Y, Z) - tpmsAt(type, X - e, Y, Z);
                    const double gy = tpmsAt(type, X, Y + e, Z) - tpmsAt(type, X, Y - e, Z);
                    const double gz = tpmsAt(type, X, Y, Z + e) - tpmsAt(type, X, Y, Z - e);
                    const double kk = 2 * ON_PI / cell;
                    const double gl = kk * std::sqrt(gx * gx + gy * gy + gz * gz) / (2 * e);  // the slope in the world
                    const double sheet = std::abs(v / std::max(gl, 0.25 * kk)) - thick / 2;
                    double d = std::max(sheet, -inside);  // the sheet inside the solid
                    if (skin > 0) d = std::min(d, std::max(-inside, inside - skin));  // and a skin Skin thick
                    out[id] = float(d);
                }
        }
        if (stopped(a)) return error = tr("Stopped."), false;
        auto grid = std::make_shared<ScalarGrid>(g);
        grid->v = std::move(out);
        a.out[0].push_back(carryGrid(grid, "TPMS Infill"));
        a.out[1].push_back(Value::number(deepest));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "A triply periodic minimal surface (Gyroid, Schwarz P, Diamond, Neovius) filling a solid, graded: from Cell and Thickness at the skin to Inner Cell and Inner Thickness deepest (0: the same), or with Attractors from near them to Reach away; with a solid Skin that thick round it. An SDF on a grid of about Resolution along the longest side: SDF To Mesh meshes it. For light 3D-printed parts and bone-like infill; Conformal Lattice makes the strut kind. Depth is how deep the solid gets"));
    return k;
}

// ================================================================ tweens

// The curves made alike (same degree, knots, point count): as they are when they already are, else rebuilt with as many
// points as the richest (at least 12).
bool alikeCurves(const std::vector<const ON_Curve*>& cs, std::vector<std::unique_ptr<ON_NurbsCurve>>& out, bool& rebuilt, std::string& error)
{
    out.clear();
    rebuilt = false;
    for (const ON_Curve* c : cs) out.emplace_back(c->NurbsCurve());
    bool same = true;
    for (size_t i = 1; i < out.size(); ++i) same = same && out[i] && out[0] && sameStructure(*out[0], *out[i]);
    if (same && out[0]) return true;
    int pts = 12;
    for (const auto& n : out) pts = std::max(pts, n ? n->CVCount() : 0);
    rebuilt = true;
    for (size_t i = 0; i < cs.size(); ++i) {
        double dev = 0;
        std::string why;
        out[i] = rebuildCurve(*cs[i], pts, 3, false, dev, why);
        if (!out[i]) return error = why.empty() ? tr("The curves could not be matched up.") : why, false;
    }
    return true;
}

double ease(const std::string& e, double t)
{
    if (e == "smooth") return t * t * (3 - 2 * t);
    if (e == "in") return t * t;
    if (e == "out") return 1 - (1 - t) * (1 - t);
    return t;
}

// The parameters of `count` steps from 0 to 1 (ends included or not), eased.
std::vector<double> steps(int count, bool ends, const std::string& e)
{
    std::vector<double> ts;
    for (int i = 0; i < count; ++i) {
        const double t = ends ? (count == 1 ? 0.5 : double(i) / (count - 1)) : double(i + 1) / (count + 1);
        ts.push_back(ease(e, t));
    }
    return ts;
}

// Four numbers (a control point with its weight) that add and scale plainly.
struct V4 {
    double x = 0, y = 0, z = 0, w = 0;
    V4 operator+(const V4& o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    V4 operator-(const V4& o) const { return {x - o.x, y - o.y, z - o.z, w - o.w}; }
    V4 operator*(double f) const { return {x * f, y * f, z * f, w * f}; }
};

// Catmull-Rom through values at 0, 1 ... n-1 (smooth) or straight between them, at s in [0, n-1].
template <class T>
T through(const std::vector<T>& v, double s, bool smooth)
{
    const int n = int(v.size());
    const int i = std::clamp(int(std::floor(s)), 0, n - 2);
    const double f = s - i;
    const T& p1 = v[size_t(i)];
    const T& p2 = v[size_t(i + 1)];
    if (!smooth || n < 3) return p1 + (p2 - p1) * f;
    const T& p0 = i > 0 ? v[size_t(i - 1)] : p1;
    const T& p3 = i + 2 < n ? v[size_t(i + 2)] : p2;
    const double f2 = f * f, f3 = f2 * f;
    return ((p1 * 2.0) + (p2 - p0) * f + (p0 * 2.0 - p1 * 5.0 + p2 * 4.0 - p3) * f2 + (p1 * 3.0 - p0 - p2 * 3.0 + p3) * f3) * 0.5;
}

NodeKind tweenCurvesKind()
{
    NodeKind k = kind("tween.curves", "Tween through Curves", "Morph");
    k.inputs = {whole("Curves", Type::Geometry), in("Count", Type::Integer, integer(10)), in("Ends", Type::Boolean, boolean(true)),
                in("Smooth", Type::Boolean, boolean(true)), choicePort("Ease", "Linear", {"Linear", "Smooth", "In", "Out"}), maybe(in("Surface", Type::Geometry))};
    k.outputs = {out("Curves", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<const ON_Curve*> cs;
        for (const Value& v : a.in[0])
            if (const ON_Curve* c = ON_Curve::Cast(geometryOf(v))) cs.push_back(c);
        if (cs.size() < 2) return error = tr("Curves: give two or more curves."), false;
        int count = 0;
        if (!countIn(a.in[1], 1, 2000, count, "Count", error)) return false;
        const bool smooth = yes(a.in[3]);
        const std::vector<double> ts = steps(count, yes(a.in[2]), lower(words(a.in[4])));
        const double span = double(cs.size() - 1);
        std::shared_ptr<const ON_Brep> keep;
        const ON_Brep* b = a.in[5].empty() ? nullptr : brepOf(a.in[5], keep);
        if (b && b->m_F.Count()) {
            // On a surface: each curve as (u, v) points by length, blended there, put back on the surface.
            const ON_Surface* s = b->m_F[0].SurfaceOf();
            const int n = 64;
            std::vector<std::vector<ON_3dPoint>> uv;
            for (const ON_Curve* c : cs) {
                const std::vector<ON_3dPoint> pts = dn::flow::evenPoints(*c, n, false);
                std::vector<ON_3dPoint> q;
                for (const ON_3dPoint& p : pts) {
                    double u = 0, v = 0;
                    nearestOnSurface(*s, p, u, v);
                    q.push_back(ON_3dPoint(u, v, 0));
                }
                uv.push_back(q);
            }
            for (double t : ts) {
                std::vector<ON_3dPoint> pts;
                std::vector<double> params;
                for (int i = 0; i < int(uv[0].size()); ++i) {
                    std::vector<ON_3dVector> col;
                    for (const auto& c : uv) col.push_back(ON_3dVector(c[size_t(std::min(i, int(c.size()) - 1))]));
                    const ON_3dVector q = through(col, t * span, smooth);
                    pts.push_back(s->PointAt(q.x, q.y));
                    params.push_back(double(i) / (uv[0].size() - 1));
                }
                auto c = dn::flow::interpolateCubic(pts, params);
                if (c) a.out[0].push_back(geometry(std::move(c)));
                else {
                    ON_Polyline l;
                    for (const auto& p : pts) l.Append(p);
                    a.out[0].push_back(polyValue(l));
                }
            }
            return true;
        }
        std::vector<std::unique_ptr<ON_NurbsCurve>> ns;
        bool rebuilt = false;
        if (!alikeCurves(cs, ns, rebuilt, error)) return false;
        if (rebuilt && a.item == 0) a.warnings.push_back(tr("The curves are built differently: they were rebuilt alike first."));
        for (double t : ts) {
            auto c = std::make_unique<ON_NurbsCurve>(*ns[0]);
            for (int i = 0; i < c->CVCount(); ++i) {
                std::vector<V4> col;
                for (const auto& n : ns) {
                    ON_4dPoint p;
                    n->GetCV(i, p);
                    col.push_back({p.x, p.y, p.z, p.w});
                }
                const V4 q = through(col, t * span, smooth);
                c->SetCV(i, ON_4dPoint(q.x, q.y, q.z, q.w));
            }
            a.out[0].push_back(geometry(std::move(c)));
        }
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Count curves blended through several curves in order (two or more): Ends includes the first and last, Smooth runs a smooth path through them (else straight from one to the next), Ease spaces them (Linear, Smooth, In, Out). With a Surface the curves are blended in its (u, v) and stay on it: a tween on a surface. Curves built differently are rebuilt alike first"));
    return k;
}

NodeKind tweenMeshesKind()
{
    NodeKind k = kind("tween.meshes", "Tween Meshes", "Morph");
    k.inputs = {in("Mesh A", Type::Geometry), in("Mesh B", Type::Geometry), in("Count", Type::Integer, integer(5)), in("Ends", Type::Boolean, boolean(true)),
                choicePort("Ease", "Linear", {"Linear", "Smooth", "In", "Out"})};
    k.outputs = {out("Meshes", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Mesh* ma = ON_Mesh::Cast(geometryOf(a.in[0]));
        const ON_Mesh* mb = ON_Mesh::Cast(geometryOf(a.in[1]));
        if (!ma || !mb) return error = tr("Mesh A and Mesh B take meshes."), false;
        if (ma->m_V.Count() != mb->m_V.Count() || ma->m_F.Count() != mb->m_F.Count())
            return error = tr("The meshes must have the same points and faces (one made from the other: moved, morphed, smoothed); these have %1 and %2 points.", ma->m_V.Count(), mb->m_V.Count()), false;
        int count = 0;
        if (!countIn(a.in[2], 1, 2000, count, "Count", error)) return false;
        for (double t : steps(count, yes(a.in[3]), lower(words(a.in[4])))) {
            auto m = std::make_unique<ON_Mesh>(*ma);
            for (int i = 0; i < m->m_V.Count(); ++i) {
                const ON_3dPoint p = ma->Vertex(i), q = mb->Vertex(i);
                m->SetVertex(i, p + (q - p) * t);
            }
            m->m_N.SetCount(0);
            m->m_FN.SetCount(0);
            m->ComputeFaceNormals();
            m->ComputeVertexNormals();
            a.out[0].push_back(geometry(std::move(m)));
        }
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Count meshes part way from Mesh A to Mesh B, point by point (the two must have the same points and faces: one made from the other), Ends included or not, spaced by Ease"));
    return k;
}

NodeKind tweenValuesKind()
{
    NodeKind k = kind("tween.values", "Tween Values", "Morph");
    k.inputs = {in("A", Type::Any, num(0)), in("B", Type::Any, num(1)), in("Count", Type::Integer, integer(5)), in("Ends", Type::Boolean, boolean(true)),
                choicePort("Ease", "Linear", {"Linear", "Smooth", "In", "Out"})};
    k.outputs = {out("Values", Type::Any)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        if (a.in[0].empty() || a.in[1].empty()) return error = tr("A and B: two values to go between."), false;
        const Value &x = a.in[0][0], &y = a.in[1][0];
        int count = 0;
        if (!countIn(a.in[2], 1, 100000, count, "Count", error)) return false;
        const std::vector<double> ts = steps(count, yes(a.in[3]), lower(words(a.in[4])));
        auto colourOf = [](const Value& v) -> std::optional<ON_Color> {
            if (const ON_Color* c = v.asColour()) return *c;
            if (const std::string* s = v.asText(); s && !s->empty() && !readNumber(*s)) return model::readColour(*s);
            return std::nullopt;
        };
        if (x.asPlane() && y.asPlane()) {
            const ON_Plane p = *x.asPlane(), q = *y.asPlane();
            ON_Plane p0 = p, q0 = q;
            p0.origin = q0.origin = ON_3dPoint::Origin;
            p0.UpdateEquation(), q0.UpdateEquation();
            ON_Quaternion rot;
            rot.SetRotation(p0, q0);
            double ang = 0;
            ON_3dVector axis(0, 0, 1);
            rot.GetRotation(ang, axis);
            for (double t : ts) {
                ON_Plane r = p;
                r.origin = p.origin + (q.origin - p.origin) * t;
                if (axis.Unitize() && ang != 0) {
                    r.xaxis.Rotate(ang * t, axis), r.yaxis.Rotate(ang * t, axis), r.zaxis.Rotate(ang * t, axis);
                }
                r.UpdateEquation();
                a.out[0].push_back(Value::plane(r));
            }
        } else if (x.asPoint() && y.asPoint()) {
            for (double t : ts) a.out[0].push_back(Value::point(*x.asPoint() + (*y.asPoint() - *x.asPoint()) * t));
        } else if (x.asVector() && y.asVector()) {
            for (double t : ts) a.out[0].push_back(Value::vector(*x.asVector() + (*y.asVector() - *x.asVector()) * t));
        } else if (auto cx = colourOf(x), cy = colourOf(y); cx && cy) {
            for (double t : ts) a.out[0].push_back(Value::text(model::colourText(blendColour(*cx, *cy, t))));
        } else if (auto nx = convert(x, Type::Number), ny = convert(y, Type::Number); nx && ny && nx->asNumber() && ny->asNumber()) {
            for (double t : ts) a.out[0].push_back(Value::number(*nx->asNumber() + (*ny->asNumber() - *nx->asNumber()) * t));
        } else return error = tr("A and B are two numbers, points, vectors, planes or colours."), false;
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Count values from A to B: numbers, points, vectors, planes (moved and turned the shortest way) or colours (#rrggbb), Ends included or not, spaced by Ease (Linear, Smooth, In, Out)"));
    return k;
}

// ================================================================ constrained shapes and numbers

NodeKind rectAreaKind()
{
    NodeKind k = kind("shape.rect_area", "Rectangle of Area", "Curve");
    k.inputs = {in("Area", Type::Number, num(100)), in("Ratio", Type::Number, num(1.618)), in("Width", Type::Number, num(0)),
                in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Centred", Type::Boolean, boolean(true))};
    k.outputs = {out("Rectangle", Type::Geometry), out("Width", Type::Number), out("Height", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const double area = number(a.in[0]), ratio = number(a.in[1]), width = number(a.in[2]);
        if (!(area > 0)) return error = tr("Area must be more than 0."), false;
        double w = 0, h = 0;
        if (width > 0) w = width, h = area / width;
        else {
            if (!(ratio > 0)) return error = tr("Ratio (width over height) must be more than 0."), false;
            w = std::sqrt(area * ratio), h = area / w;
        }
        const ON_Plane pl = planeOf(a.in[3]);
        const bool c = yes(a.in[4]);
        const double x0 = c ? -w / 2 : 0, y0 = c ? -h / 2 : 0;
        ON_Polyline l;
        for (const auto& [x, y] : std::vector<std::pair<double, double>>{{x0, y0}, {x0 + w, y0}, {x0 + w, y0 + h}, {x0, y0 + h}, {x0, y0}}) l.Append(pl.PointAt(x, y));
        a.out[0].push_back(polyValue(l));
        a.out[1].push_back(Value::number(w));
        a.out[2].push_back(Value::number(h));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "A rectangle of a given Area: Ratio width over height (1.618 the golden rectangle), or a given Width (then the height follows). On Plane, centred on its origin or from it: rooms and plots of a set area"));
    return k;
}

NodeKind ellipseAreaKind()
{
    NodeKind k = kind("shape.ellipse_area", "Ellipse of Area", "Curve");
    k.inputs = {in("Area", Type::Number, num(100)), in("Ratio", Type::Number, num(1)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    k.outputs = {out("Ellipse", Type::Geometry), out("Radius A", Type::Number), out("Radius B", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const double area = number(a.in[0]), ratio = number(a.in[1]);
        if (!(area > 0) || !(ratio > 0)) return error = tr("Area and Ratio must be more than 0."), false;
        const double ra = std::sqrt(area * ratio / ON_PI), rb = area / (ON_PI * ra);
        ON_Ellipse e(planeOf(a.in[2]), ra, rb);
        ON_NurbsCurve* c = new ON_NurbsCurve();
        e.GetNurbForm(*c);
        a.out[0].push_back(geometry(c));
        a.out[1].push_back(Value::number(ra));
        a.out[2].push_back(Value::number(rb));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "An ellipse (a circle at Ratio 1) of a given Area, Ratio its long radius over its short, centred on Plane"));
    return k;
}

NodeKind shareKind()
{
    NodeKind k = kind("numbers.share", "Share by Weights", "Math");
    k.inputs = {in("Total", Type::Number, num(100)), whole("Weights", Type::Number), in("Multiple", Type::Number, num(0))};
    k.outputs = {out("Shares", Type::Number), out("Left Over", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const double total = number(a.in[0]), mult = number(a.in[2]);
        std::vector<double> w;
        for (const Value& v : a.in[1])
            if (auto c = convert(v, Type::Number); c && c->asNumber()) w.push_back(*c->asNumber());
        if (w.empty()) return error = tr("Weights: give the proportions to share by."), false;
        double sw = 0;
        for (double x : w) {
            if (x < 0 || !std::isfinite(x)) return error = tr("Weights must be 0 or more."), false;
            sw += x;
        }
        if (!(sw > 0) || !std::isfinite(total)) return error = tr("The weights add up to 0."), false;
        std::vector<double> s;
        double left = 0;
        if (mult > 0) {
            // Largest remainder in whole multiples: each its floor, then one more multiple to the largest remainders.
            const long long units = (long long)std::floor(total / mult + 1e-9);
            std::vector<long long> got;
            std::vector<std::pair<double, size_t>> rem;
            long long used = 0;
            for (size_t i = 0; i < w.size(); ++i) {
                const double exact = units * w[i] / sw;
                got.push_back((long long)std::floor(exact + 1e-9));
                used += got.back();
                rem.push_back({exact - double(got.back()), i});
            }
            std::stable_sort(rem.begin(), rem.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
            for (size_t i = 0; used < units && i < rem.size(); ++i, ++used) ++got[rem[i].second];
            for (long long g : got) s.push_back(double(g) * mult);
            left = total - double(units) * mult;
        } else
            for (double x : w) s.push_back(total * x / sw);
        for (double x : s) a.out[0].push_back(Value::number(x));
        a.out[1].push_back(Value::number(left));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Total shared out in proportion to Weights. With Multiple above 0 every share is a whole number of Multiples and they still add up (the largest remainders get the extra ones): bays of a module, seats per row, panels per side; what cannot be shared in Multiples is Left Over"));
    return k;
}

NodeKind roundToKind()
{
    NodeKind k = kind("numbers.round_to", "Round to Multiple", "Math");
    k.inputs = {in("Number", Type::Number, num(0)), in("Multiple", Type::Number, num(1)), choicePort("Mode", "Nearest", {"Nearest", "Down", "Up"})};
    k.outputs = {out("Number", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const double x = number(a.in[0]), m = number(a.in[1]);
        if (!(m > 0)) return error = tr("Multiple must be more than 0."), false;
        const std::string mode = lower(words(a.in[2]));
        const double q = x / m;
        double r = 0;
        if (mode == "down") r = std::floor(q + 1e-12);
        else if (mode == "up") r = std::ceil(q - 1e-12);
        else if (mode == "nearest" || mode.empty()) r = std::round(q);
        else return error = tr("Mode is Nearest, Down or Up."), false;
        a.out[0].push_back(Value::number(r * m));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "A number rounded to a multiple of Multiple (a module, a brick, a stair riser): the Nearest, or Down or Up"));
    return k;
}

// ================================================================ by key, and to a file

NodeKind objectsByKeyKind()
{
    NodeKind k = kind("model.objects_by_key", "Query Objects by Key", "Model");
    k.mainThread = true;
    k.readsModel = true;
    k.inputs = {in("Key", Type::Text, text("")), in("Value", Type::Text, text("*")), in("Layer", Type::Text, text("*")), in("Hidden", Type::Boolean, boolean(false))};
    k.outputs = {out("Objects", Type::Geometry), out("Values", Type::Text), out("IDs", Type::Text)};
    for (auto& o : k.outputs) o.list = true;
    k.run = [](RunArgs& a, std::string& error) {
        if (!a.ctx.model) return error = tr("There is no model to read."), false;
        const Document& d = *a.ctx.model;
        const std::string key = words(a.in[0]), want = words(a.in[1]), layer = words(a.in[2]);
        if (key.empty()) return error = tr("Key: the user text key to look for."), false;
        const bool hidden = yes(a.in[3]);
        for (const Object& o : d.objects()) {
            if (!o.geometry || o.space != ON_nil_uuid) continue;
            if (!hidden && (o.hidden || !d.layerShown(o.layer))) continue;
            const std::string path = model::layerPath(d, o.layer);
            if (!model::wildcard(layer, path) && !model::wildcard(layer, d.layers()[size_t(o.layer)].name)) continue;
            const std::pair<std::string, std::string>* hit = nullptr;
            for (const auto& kv : o.userStrings)
                if (model::wildcard(key, kv.first) && model::wildcard(want, kv.second)) {
                    hit = &kv;
                    break;
                }
            if (!hit) continue;
            a.out[0].push_back(model::objectValue(d, o));
            a.out[1].push_back(Value::text(hit->second));
            a.out[2].push_back(Value::text(objectUuidText(o)));
        }
        if (a.out[0].empty()) a.warnings.push_back(tr("No objects in the model have that key and value."));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "The model's objects whose user text has Key with a Value matching (* and ? allowed in both), on Layer: objects referenced by their data (a panel's type, a room's use, a part number), carrying their attributes. Values gives each one's value"));
    return k;
}

NodeKind bakeFileKind()
{
    NodeKind k = kind("model.bake_file", "Bake to File", "Model");
    k.inputs = {whole("Objects", Type::Geometry), in("File", Type::Text, text("")), in("Write", Type::Boolean, boolean(false))};
    k.outputs = {out("File", Type::Text), out("Written", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string path = words(a.in[1]);
        a.out[0].push_back(Value::text(path));
        if (!yes(a.in[2])) {
            a.out[1].push_back(Value::integer(0));
            a.warnings.push_back(tr("Nothing written: switch Write on to write the file."));
            return true;
        }
        if (path.empty() || !std::filesystem::path(path).is_absolute()) return error = tr("Give the whole path of the file to write."), false;
        Document out;
        long long n = 0;
        for (const Value& v : a.in[0])
            if (const ON_Geometry* g = geometryOf(v); g && !model::contentOf(v))
                if (model::addWithAttrs(out, *g)) ++n;
        if (n == 0) return error = tr("Objects: nothing to write."), false;
        std::string why;
        if (!write3dm(out, path, &why)) return error = tr("Cannot write %1: %2", path, why), false;
        a.out[1].push_back(Value::integer(n));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Writes the objects, with the attributes they carry (layer, name, colour, user text ... from Model Object and User Text), to a 3dm file of their own when Write is on, instead of the open model: a part list, a drawing set, a file for others to link as a block"));
    return k;
}

// ---------------------------------------------------------------- equal distance (docs/commands/equal_distance.md)

NodeKind equalDistanceKind()
{
    NodeKind k = kind("gen.equal_distance", "Equal Distance", kGen);
    k.inputs = {in("Object", Type::Geometry), maybe(whole("Starts", Type::Point)), maybe(whole("Curves", Type::Geometry)),
                in("Edges", Type::Boolean, boolean(false)), in("Spacing", Type::Number, num(0)), in("Count", Type::Integer, integer(20)),
                choicePort("Output", "Strips", {"Lines", "Strips", "Relief"}), in("Band Width", Type::Number, num(0)),
                in("Height", Type::Number, num(0)), in("Thickness", Type::Number, num(0)),
                choicePort("Profile", "Square", {"Square", "Round"}), in("Smooth", Type::Number, num(0))};
    k.outputs = {out("Result", Type::Geometry), out("Bands", Type::Integer), out("Spacing", Type::Number), out("Farthest", Type::Number)};
    k.outputs[0].list = k.outputs[1].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Object: a surface, polysurface, SubD or mesh."), false;
        EqualDistanceStarts s;
        for (const Value& v : a.in[1])
            if (const ON_3dPoint p = pointOf(Data{v}); p.IsValid()) s.starts.push_back({p});
        for (const Value& v : a.in[2])
            if (const ON_Curve* c = ON_Curve::Cast(geometryOf(v))) {
                std::vector<ON_3dPoint> pts;
                const int n = std::clamp(c->SpanCount() * 24, 64, 4000);
                for (int i = 0; i <= n; ++i) pts.push_back(c->PointAt(c->Domain().ParameterAt(double(i) / n)));
                s.starts.push_back(std::move(pts));
            }
        s.edges = yes(a.in[3]);
        EqualDistanceOptions o;
        o.spacing = number(a.in[4]);
        if (!(o.spacing >= 0)) return error = tr("Spacing cannot be below 0 (0: from Count)."), false;
        if (!countIn(a.in[5], 1, 1000, o.count, "Count", error)) return false;
        const std::string output = lower(words(a.in[6])), profile = lower(words(a.in[10]));
        if (output != "lines" && output != "strips" && output != "relief" && !output.empty()) return error = tr("Output is Lines, Strips or Relief."), false;
        if (profile != "square" && profile != "round" && !profile.empty()) return error = tr("Profile is Square or Round."), false;
        if (const double w = number(a.in[7]); w > 0) o.stripWidth = o.reliefWidth = std::min(w, 100.0);
        o.height = number(a.in[8]), o.thickness = std::max(0.0, number(a.in[9]));
        o.profile = profile == "round" ? EqualDistanceProfile::Round : EqualDistanceProfile::Square;
        o.smooth = std::clamp(number(a.in[11]), 0.0, 100.0);
        const EqualDistanceBase b = equalDistanceBase(std::shared_ptr<const ON_Geometry>(g->Duplicate()), o.spacing, &error);
        if (b.empty()) return false;
        const EqualDistanceField f = equalDistanceField(b, s, o.smooth, &error);
        if (f.empty()) return false;
        const double d = equalDistanceSpacing(f, o);
        if (d < f.farthest / 1000) return error = tr("Spacing is too small for this object (at least %1).", std::to_string(f.farthest / 1000)), false;
        if (output == "lines") {
            for (const auto& l : equalDistanceLines(f, d))
                if (auto c = equalDistanceCurve(l, b)) a.out[0].push_back(geometry(std::move(c))), a.out[1].push_back(Value::integer(l.level));
        } else if (output == "relief") {
            a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(equalDistanceRelief(f, o))));
            a.out[1].push_back(Value::integer(0));
        } else {
            for (auto& x : equalDistanceStrips(f, o)) a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(std::move(x.mesh)))), a.out[1].push_back(Value::integer(x.band));
        }
        a.out[2].push_back(Value::number(d));
        a.out[3].push_back(Value::number(f.farthest));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Divides a surface, polysurface, SubD or mesh by the distance along it from start points, curves or its open edges: equal-distance lines, separate strips between them, or the whole surface with every second band raised (or sunk: Height below 0). Spacing 0 takes Count bands; Band Width is a percentage (0: 100 for strips, 50 for a relief)"));
    return k;
}

// ---------------------------------------------------------------- membrane (docs/commands/membrane.md)

NodeKind membraneKind()
{
    NodeKind k = kind("gen.membrane", "Membrane", kGen);
    k.inputs = {in("Object", Type::Geometry), maybe(whole("Anchors", Type::Point)), maybe(whole("Places", Type::Point)),
                in("Corners", Type::Boolean, boolean(true)), maybe(whole("Held Edges", Type::Point)), maybe(whole("Holes", Type::Point)),
                in("Hole Size", Type::Number, num(60)), in("Cells", Type::Integer, integer(4)), in("Density", Type::Integer, integer(8)),
                in("Elasticity", Type::Number, num(40)), in("Edge Tightness", Type::Number, num(0)), in("Minimum Neck", Type::Number, num(20)),
                choicePort("Output", "SubD", {"SubD", "Mesh"}), in("Thickness", Type::Number, num(0)), in("At Crossings", Type::Boolean, boolean(true)), in("Result Density", Type::Integer, integer(2))};
    k.outputs = {out("Membrane", Type::Geometry), out("Anchors", Type::Point)};
    k.outputs[1].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Object: a coarse mesh, a SubD or a surface."), false;
        int cells = 4, density = 8;
        if (!countIn(a.in[7], 1, 64, cells, "Cells", error) || !countIn(a.in[8], 1, 32, density, "Density", error)) return false;
        MembraneModel m = membraneOf(*g, cells, &error);
        if (m.empty()) return false;
        int even = 1;  // the nearest of 1, 2, 4 ... 32
        while (even * 3 <= density * 2) even *= 2;
        m.s.density = std::min(even, 32);
        if (m.faces.size() * size_t(m.s.density) * size_t(m.s.density) > 400000) return error = tr("That would make more than 400000 faces: use a lower Density."), false;
        m.s.elasticity = std::clamp(number(a.in[9]), 0.0, 100.0);
        m.s.tightness = std::clamp(number(a.in[10]), 0.0, 100.0);
        m.s.neck = std::clamp(number(a.in[11]), 0.0, 100.0);
        const std::string output = lower(words(a.in[12]));
        if (output != "subd" && output != "mesh" && !output.empty()) return error = tr("Output is SubD or Mesh."), false;
        const double thickness = std::max(0.0, number(a.in[13]));

        auto points = [](const auto& list) {
            std::vector<ON_3dPoint> p;
            for (const Value& v : list)
                if (const ON_3dPoint q = pointOf(Data{v}); q.IsValid()) p.push_back(q);
            return p;
        };
        const auto anchors = points(a.in[1]), places = points(a.in[2]);
        if (!places.empty() && places.size() != anchors.size()) return error = tr("Places: as many points as Anchors, or none."), false;
        if (yes(a.in[3])) anchorCorners(m);
        // Two anchors on one corner or place: the given one stays.
        auto where = [&](const MembraneAnchor& x) {
            const auto& f = m.faces[size_t(x.face)];
            auto at = [&](int i) { return m.points[size_t(f[size_t(i)])]; };
            return (1 - x.u) * (1 - x.v) * at(0) + x.u * (1 - x.v) * at(1) + x.u * x.v * at(2) + (1 - x.u) * x.v * at(3);
        };
        const double same = 1e-6 * g->BoundingBox().Diagonal().Length();
        for (size_t i = 0; i < anchors.size(); ++i) {
            MembraneAnchor x = membranePlace(m, places.empty() ? anchors[i] : places[i], anchors[i]);
            if (yes(a.in[14])) x.u = std::round(x.u), x.v = std::round(x.v);  // the coarse net's crossing nearest
            std::erase_if(m.anchors, [&](const MembraneAnchor& o) { return where(o).DistanceTo(where(x)) <= same; });
            m.anchors.push_back(x);
        }
        for (const ON_3dPoint& p : points(a.in[4])) {  // the open edge nearest, to its corners
            double best = 1e300;
            std::pair<int, int> edge{-1, -1};
            std::map<std::pair<int, int>, int> uses;
            for (const auto& f : m.faces)
                for (size_t i = 0; i < 4; ++i)
                    if (f[i] != f[(i + 1) % 4]) ++uses[MembraneModel::key(f[i], f[(i + 1) % 4])];
            for (const auto& [e, n] : uses) {
                if (n != 1) continue;
                const double d = ON_Line(m.points[size_t(e.first)], m.points[size_t(e.second)]).MinimumDistanceTo(p);
                if (d < best) best = d, edge = e;
            }
            if (edge.first < 0) return error = tr("Held Edges: the object has no open edge."), false;
            EdgeChain c = membraneEdgeChain(m, edge.first, edge.second);
            if (c.closed && !c.pts.empty()) c.pts.push_back(c.pts.front());
            for (size_t i = 0; i + 1 < c.pts.size(); ++i) {
                const auto e = MembraneModel::key(c.pts[i], c.pts[i + 1]);
                // Its ends where their anchors are.
                auto moved = [&](int v) {
                    for (const MembraneAnchor& x : m.anchors)
                        if (where(x).DistanceTo(m.points[size_t(v)]) <= same) return x.at - m.points[size_t(v)];
                    return ON_3dVector::ZeroVector;
                };
                const ON_3dVector from = moved(c.pts.front()), to = moved(c.pts.back());
                const double n = double(c.pts.size() - 1);
                const ON_3dVector d0 = (1 - i / n) * from + (i / n) * to, d1 = (1 - (i + 1) / n) * from + ((i + 1) / n) * to;
                m.fixedEdges[e] = c.pts[i] < c.pts[i + 1] ? std::make_pair(d0, d1) : std::make_pair(d1, d0);
            }
        }
        const double hole = std::clamp(number(a.in[6]), 5.0, 100.0);
        for (const ON_3dPoint& p : points(a.in[5])) m.holes[membranePlace(m, p, p).face] = hole;
        if (m.anchors.empty() && m.fixedEdges.empty()) return error = tr("Nothing holds the membrane: give Anchors or Held Edges, or turn Corners on."), false;

        const MembraneShape s = relaxMembrane(m);
        if (s.empty()) return error = tr("Nothing is left of the membrane."), false;
        if (output == "mesh") a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(membraneMesh(s, thickness))));
        else {
            int result = 2;
            if (!countIn(a.in[15], 1, 32, result, "Result Density", error)) return false;
            auto d = membraneSubD(membraneResult(m, s, result), thickness, &error);
            if (!d) return false;
            a.out[0].push_back(geometry(std::move(d)));
        }
        for (const MembraneAnchor& x : m.anchors) a.out[1].push_back(Value::point(x.at));
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "A stretched elastic cloth held at anchors, from a coarse mesh, a SubD or a surface (Cells each way): it hangs in smooth hollow curves between them. Each anchor takes the place of the object nearest to it, or nearest to the point in Places; At Crossings moves that place to the nearest crossing of the coarse net; Corners holds the object's corners too; Held Edges and Holes are points near an open edge or in a face. Elasticity: how much it draws together"));
    return k;
}

// ---------------------------------------------------------------- flat panels (docs/commands/flat_panels.md)

NodeKind flatPanelsKind()
{
    NodeKind k = kind("gen.flat_panels", "Flat Panels", kGen);
    k.inputs = {in("Object", Type::Geometry), in("Size", Type::Number, num(0)), in("U Count", Type::Integer, integer(0)), in("V Count", Type::Integer, integer(0)),
                in("Types", Type::Integer, integer(8)), in("Gap", Type::Number, num(-1)), in("Thickness", Type::Number, num(0)),
                in("Panel Frame", Type::Boolean, boolean(false)), in("Cover Strips", Type::Boolean, boolean(false)), in("Fixings", Type::Boolean, boolean(false)),
                in("Frame Width", Type::Number, num(0)), in("Strip Width", Type::Number, num(0)), in("Strip Lining", Type::Boolean, boolean(true)), in("Edge Band", Type::Boolean, boolean(true))};
    k.outputs = {out("Panels", Type::Geometry), out("Type", Type::Integer), out("Edge Pieces", Type::Geometry), out("Outlines", Type::Geometry), out("Type Counts", Type::Integer),
                 out("Widest Gap", Type::Number), out("Smallest Gap", Type::Number), out("Tight Joints", Type::Integer),
                 out("Panel Frame", Type::Geometry), out("Cover Strips", Type::Geometry), out("Fixings", Type::Geometry), out("Bare Sides", Type::Integer)};
    for (size_t i = 0; i < 6; ++i) k.outputs[i].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Object: a surface, polysurface or SubD."), false;
        FlatPanelOptions o;
        o.size = number(a.in[1]), o.gap = number(a.in[5]), o.thickness = std::max(0.0, number(a.in[6]));
        if (!(o.size >= 0)) return error = tr("Size cannot be below 0 (0: about 300 panels)."), false;
        if (!countIn(a.in[2], 0, 2000, o.u, "U Count", error) || !countIn(a.in[3], 0, 2000, o.v, "V Count", error) || !countIn(a.in[4], 1, 500, o.types, "Types", error)) return false;
        ON_BoundingBox box = g->BoundingBox();
        const double tol = std::min(0.001, 1e-5 * box.Diagonal().Length());
        const FlatPanelBase b = flatPanelBase(std::shared_ptr<const ON_Geometry>(g->Duplicate()), tol, &error);
        if (b.empty()) return false;
        const FlatPanelResult r = flatPanels(b, o);
        if (!r.error.empty()) return error = r.error, false;
        for (const auto& p : r.panels)
            if (auto x = flatPanelBrep(p, o.thickness)) {
                a.out[0].push_back(geometry(std::move(x)));
                a.out[1].push_back(Value::integer(p.type));
                a.out[5].push_back(Value::number(p.gapMost));
            }
        for (const auto& p : r.pieces)
            if (auto x = flatPanelBrep(p, o.thickness, tol)) a.out[2].push_back(geometry(std::move(x)));
        for (const auto& t : r.types) {
            ON_3dPointArray p;
            for (size_t i = 0; i < 5; ++i) p.Append(ON_3dPoint(t.outline[i % 4].x, t.outline[i % 4].y, 0));
            a.out[3].push_back(geometry(std::make_unique<ON_PolylineCurve>(p)));
            a.out[4].push_back(Value::integer(t.count));
        }
        a.out[6].push_back(Value::number(r.gapLeast));
        a.out[7].push_back(Value::integer(r.tight));
        FlatFrameOptions f;
        f.frame = yes(a.in[7]), f.covers = yes(a.in[8]), f.fixings = yes(a.in[9]);
        f.frameWidth = std::max(0.0, number(a.in[10])), f.coverWidth = std::max(0.0, number(a.in[11]));
        f.lining = yes(a.in[12]), f.edge = yes(a.in[13]);
        if (f.any()) {
            const FlatFrameResult x = flatFrame(r, o, f);
            for (const auto& [m, i] : {std::pair(x.frame, 8), std::pair(x.covers, 9), std::pair(x.fixings, 10)})
                if (m) a.out[size_t(i)].push_back(geometry(std::make_unique<ON_Mesh>(*m)));
            a.out[11].push_back(Value::integer(x.bare));
        }
        return true;
    };
    describe(k.key, QT_TRANSLATE_NOOP("DNURBS", "Covers a surface, polysurface or SubD with flat four-sided panels of only a few shapes: all panels of a type are the same piece, the gaps take up what it does not fit. Size 0 makes about 300 panels; U Count and V Count are for a single surface; Gap is the smallest joint wanted (below 0: a twentieth of the size). Type is each panel's shape from 0, the most used first; Outlines and Type Counts are the shapes flat and how many of each; Edge Pieces are cut by trimmed edges, each of its own shape. Panel Frame, Cover Strips and Fixings add a frame under the joints, strips over them, and the pads and clips between; a width of 0 is worked out: the least that reaches every panel. Bare Sides: panel sides the strips do not reach"));
    return k;
}

std::vector<NodeKind> generativeKinds()
{
    return {aggregateKind(),       phyllotaxisKind(), ifsKind(),        attractorKind(), flockKind(),     crawlKind(),
            bundleKind(),          conformalLatticeKind(), tpmsInfillKind(), tweenCurvesKind(), tweenMeshesKind(), tweenValuesKind(),
            rectAreaKind(),        ellipseAreaKind(), shareKind(),      roundToKind(),   objectsByKeyKind(), bakeFileKind(), equalDistanceKind(), membraneKind(), flatPanelsKind()};
}

const bool added = addKindSource([] { return generativeKinds(); });

}  // namespace

// The words the 72H nodes' names, ports and choices use (for tools/i18n; the editor translates each).
const std::vector<std::string>& generativeWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Generative"),
        QT_TRANSLATE_NOOP("DNURBS", "Aggregate Parts"),
        QT_TRANSLATE_NOOP("DNURBS", "Phyllotaxis"),
        QT_TRANSLATE_NOOP("DNURBS", "Equal Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Membrane"),
        QT_TRANSLATE_NOOP("DNURBS", "Flat Panels"),
        QT_TRANSLATE_NOOP("DNURBS", "Edge Pieces"),
        QT_TRANSLATE_NOOP("DNURBS", "Outlines"),
        QT_TRANSLATE_NOOP("DNURBS", "Type Counts"),
        QT_TRANSLATE_NOOP("DNURBS", "Widest Gap"),
        QT_TRANSLATE_NOOP("DNURBS", "Smallest Gap"),
        QT_TRANSLATE_NOOP("DNURBS", "Tight Joints"),
        QT_TRANSLATE_NOOP("DNURBS", "U Count"),
        QT_TRANSLATE_NOOP("DNURBS", "V Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Places"),
        QT_TRANSLATE_NOOP("DNURBS", "Held Edges"),
        QT_TRANSLATE_NOOP("DNURBS", "Holes"),
        QT_TRANSLATE_NOOP("DNURBS", "Hole Size"),
        QT_TRANSLATE_NOOP("DNURBS", "Cells"),
        QT_TRANSLATE_NOOP("DNURBS", "Edge Tightness"),
        QT_TRANSLATE_NOOP("DNURBS", "Minimum Neck"),
        QT_TRANSLATE_NOOP("DNURBS", "At Crossings"),
        QT_TRANSLATE_NOOP("DNURBS", "Starts"),
        QT_TRANSLATE_NOOP("DNURBS", "Bands"),
        QT_TRANSLATE_NOOP("DNURBS", "Farthest"),
        QT_TRANSLATE_NOOP("DNURBS", "Band Width"),
        QT_TRANSLATE_NOOP("DNURBS", "Profile"),
        QT_TRANSLATE_NOOP("DNURBS", "Relief"),
        QT_TRANSLATE_NOOP("DNURBS", "Strips"),
        QT_TRANSLATE_NOOP("DNURBS", "Smooth"),
        QT_TRANSLATE_NOOP("DNURBS", "Iterated Function System"),
        QT_TRANSLATE_NOOP("DNURBS", "Strange Attractor"),
        QT_TRANSLATE_NOOP("DNURBS", "Flock"),
        QT_TRANSLATE_NOOP("DNURBS", "Trail Crawlers"),
        QT_TRANSLATE_NOOP("DNURBS", "Bundle Lines"),
        QT_TRANSLATE_NOOP("DNURBS", "Conformal Lattice"),
        QT_TRANSLATE_NOOP("DNURBS", "SDF TPMS Infill"),
        QT_TRANSLATE_NOOP("DNURBS", "Tween through Curves"),
        QT_TRANSLATE_NOOP("DNURBS", "Tween Meshes"),
        QT_TRANSLATE_NOOP("DNURBS", "Tween Values"),
        QT_TRANSLATE_NOOP("DNURBS", "Rectangle of Area"),
        QT_TRANSLATE_NOOP("DNURBS", "Ellipse of Area"),
        QT_TRANSLATE_NOOP("DNURBS", "Share by Weights"),
        QT_TRANSLATE_NOOP("DNURBS", "Round to Multiple"),
        QT_TRANSLATE_NOOP("DNURBS", "Query Objects by Key"),
        QT_TRANSLATE_NOOP("DNURBS", "Bake to File"),
        QT_TRANSLATE_NOOP("DNURBS", "Parts"),
        QT_TRANSLATE_NOOP("DNURBS", "Names"),
        QT_TRANSLATE_NOOP("DNURBS", "Connectors"),
        QT_TRANSLATE_NOOP("DNURBS", "Connector Parts"),
        QT_TRANSLATE_NOOP("DNURBS", "Rules"),
        QT_TRANSLATE_NOOP("DNURBS", "Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Turns"),
        QT_TRANSLATE_NOOP("DNURBS", "Seed"),
        QT_TRANSLATE_NOOP("DNURBS", "Attractors"),
        QT_TRANSLATE_NOOP("DNURBS", "Boundary"),
        QT_TRANSLATE_NOOP("DNURBS", "Collide"),
        QT_TRANSLATE_NOOP("DNURBS", "Start"),
        QT_TRANSLATE_NOOP("DNURBS", "Frames"),
        QT_TRANSLATE_NOOP("DNURBS", "Links"),
        QT_TRANSLATE_NOOP("DNURBS", "Open Connectors"),
        QT_TRANSLATE_NOOP("DNURBS", "Report"),
        QT_TRANSLATE_NOOP("DNURBS", "Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Spacing"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Height"),
        QT_TRANSLATE_NOOP("DNURBS", "Surface"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane"),
        QT_TRANSLATE_NOOP("DNURBS", "Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Normals"),
        QT_TRANSLATE_NOOP("DNURBS", "Sizes"),
        QT_TRANSLATE_NOOP("DNURBS", "Spirals"),
        QT_TRANSLATE_NOOP("DNURBS", "Families"),
        QT_TRANSLATE_NOOP("DNURBS", "Iterations"),
        QT_TRANSLATE_NOOP("DNURBS", "Size"),
        QT_TRANSLATE_NOOP("DNURBS", "Maps"),
        QT_TRANSLATE_NOOP("DNURBS", "Cloud"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Steps"),
        QT_TRANSLATE_NOOP("DNURBS", "Step"),
        QT_TRANSLATE_NOOP("DNURBS", "Trails"),
        QT_TRANSLATE_NOOP("DNURBS", "Skip"),
        QT_TRANSLATE_NOOP("DNURBS", "Thickness"),
        QT_TRANSLATE_NOOP("DNURBS", "Curves"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Separation"),
        QT_TRANSLATE_NOOP("DNURBS", "Alignment"),
        QT_TRANSLATE_NOOP("DNURBS", "Cohesion"),
        QT_TRANSLATE_NOOP("DNURBS", "Speed"),
        QT_TRANSLATE_NOOP("DNURBS", "Bounds"),
        QT_TRANSLATE_NOOP("DNURBS", "Attraction"),
        QT_TRANSLATE_NOOP("DNURBS", "Centre"),
        QT_TRANSLATE_NOOP("DNURBS", "Headings"),
        QT_TRANSLATE_NOOP("DNURBS", "Step Length"),
        QT_TRANSLATE_NOOP("DNURBS", "Sensor Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Sensor Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Turn Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Decay"),
        QT_TRANSLATE_NOOP("DNURBS", "Wander"),
        QT_TRANSLATE_NOOP("DNURBS", "Starts"),
        QT_TRANSLATE_NOOP("DNURBS", "Down"),
        QT_TRANSLATE_NOOP("DNURBS", "Density"),
        QT_TRANSLATE_NOOP("DNURBS", "Density Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Cycles"),
        QT_TRANSLATE_NOOP("DNURBS", "Stiffness"),
        QT_TRANSLATE_NOOP("DNURBS", "Compatibility"),
        QT_TRANSLATE_NOOP("DNURBS", "Smooth"),
        QT_TRANSLATE_NOOP("DNURBS", "Solid"),
        QT_TRANSLATE_NOOP("DNURBS", "Cell"),
        QT_TRANSLATE_NOOP("DNURBS", "Layers"),
        QT_TRANSLATE_NOOP("DNURBS", "Grade"),
        QT_TRANSLATE_NOOP("DNURBS", "Inner Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Reach"),
        QT_TRANSLATE_NOOP("DNURBS", "Remesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Struts"),
        QT_TRANSLATE_NOOP("DNURBS", "Nodes"),
        QT_TRANSLATE_NOOP("DNURBS", "Skin"),
        QT_TRANSLATE_NOOP("DNURBS", "Depth"),
        QT_TRANSLATE_NOOP("DNURBS", "Inner Cell"),
        QT_TRANSLATE_NOOP("DNURBS", "Inner Thickness"),
        QT_TRANSLATE_NOOP("DNURBS", "Resolution"),
        QT_TRANSLATE_NOOP("DNURBS", "SDF"),
        QT_TRANSLATE_NOOP("DNURBS", "Ends"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh A"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh B"),
        QT_TRANSLATE_NOOP("DNURBS", "Meshes"),
        QT_TRANSLATE_NOOP("DNURBS", "A"),
        QT_TRANSLATE_NOOP("DNURBS", "B"),
        QT_TRANSLATE_NOOP("DNURBS", "Values"),
        QT_TRANSLATE_NOOP("DNURBS", "Area"),
        QT_TRANSLATE_NOOP("DNURBS", "Ratio"),
        QT_TRANSLATE_NOOP("DNURBS", "Width"),
        QT_TRANSLATE_NOOP("DNURBS", "Centred"),
        QT_TRANSLATE_NOOP("DNURBS", "Rectangle"),
        QT_TRANSLATE_NOOP("DNURBS", "Ellipse"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius A"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius B"),
        QT_TRANSLATE_NOOP("DNURBS", "Total"),
        QT_TRANSLATE_NOOP("DNURBS", "Weights"),
        QT_TRANSLATE_NOOP("DNURBS", "Multiple"),
        QT_TRANSLATE_NOOP("DNURBS", "Shares"),
        QT_TRANSLATE_NOOP("DNURBS", "Left Over"),
        QT_TRANSLATE_NOOP("DNURBS", "Number"),
        QT_TRANSLATE_NOOP("DNURBS", "Key"),
        QT_TRANSLATE_NOOP("DNURBS", "Value"),
        QT_TRANSLATE_NOOP("DNURBS", "Layer"),
        QT_TRANSLATE_NOOP("DNURBS", "Hidden"),
        QT_TRANSLATE_NOOP("DNURBS", "Objects"),
        QT_TRANSLATE_NOOP("DNURBS", "IDs"),
        QT_TRANSLATE_NOOP("DNURBS", "File"),
        QT_TRANSLATE_NOOP("DNURBS", "Write"),
        QT_TRANSLATE_NOOP("DNURBS", "Written"),
        QT_TRANSLATE_NOOP("DNURBS", "Mode"),
        QT_TRANSLATE_NOOP("DNURBS", "Random"),
        QT_TRANSLATE_NOOP("DNURBS", "Grammar"),
        QT_TRANSLATE_NOOP("DNURBS", "Field"),
        QT_TRANSLATE_NOOP("DNURBS", "Shape"),
        QT_TRANSLATE_NOOP("DNURBS", "Disc"),
        QT_TRANSLATE_NOOP("DNURBS", "Sphere"),
        QT_TRANSLATE_NOOP("DNURBS", "Cylinder"),
        QT_TRANSLATE_NOOP("DNURBS", "Cone"),
        QT_TRANSLATE_NOOP("DNURBS", "Preset"),
        QT_TRANSLATE_NOOP("DNURBS", "Fern"),
        QT_TRANSLATE_NOOP("DNURBS", "Sierpinski"),
        QT_TRANSLATE_NOOP("DNURBS", "Carpet"),
        QT_TRANSLATE_NOOP("DNURBS", "Tree"),
        QT_TRANSLATE_NOOP("DNURBS", "Maple"),
        QT_TRANSLATE_NOOP("DNURBS", "Custom"),
        QT_TRANSLATE_NOOP("DNURBS", "Dragon"),
        QT_TRANSLATE_NOOP("DNURBS", "Levy"),
        QT_TRANSLATE_NOOP("DNURBS", "Koch"),
        QT_TRANSLATE_NOOP("DNURBS", "Arrowhead"),
        QT_TRANSLATE_NOOP("DNURBS", "Type"),
        QT_TRANSLATE_NOOP("DNURBS", "Lorenz"),
        QT_TRANSLATE_NOOP("DNURBS", "Rossler"),
        QT_TRANSLATE_NOOP("DNURBS", "Aizawa"),
        QT_TRANSLATE_NOOP("DNURBS", "Thomas"),
        QT_TRANSLATE_NOOP("DNURBS", "Halvorsen"),
        QT_TRANSLATE_NOOP("DNURBS", "Chen"),
        QT_TRANSLATE_NOOP("DNURBS", "Dadras"),
        QT_TRANSLATE_NOOP("DNURBS", "Follow"),
        QT_TRANSLATE_NOOP("DNURBS", "Trail"),
        QT_TRANSLATE_NOOP("DNURBS", "Slope"),
        QT_TRANSLATE_NOOP("DNURBS", "Pattern"),
        QT_TRANSLATE_NOOP("DNURBS", "Vertical"),
        QT_TRANSLATE_NOOP("DNURBS", "Crossed"),
        QT_TRANSLATE_NOOP("DNURBS", "Pyramid"),
        QT_TRANSLATE_NOOP("DNURBS", "Octet"),
        QT_TRANSLATE_NOOP("DNURBS", "Gyroid"),
        QT_TRANSLATE_NOOP("DNURBS", "Schwarz P"),
        QT_TRANSLATE_NOOP("DNURBS", "Diamond"),
        QT_TRANSLATE_NOOP("DNURBS", "Neovius"),
        QT_TRANSLATE_NOOP("DNURBS", "Ease"),
        QT_TRANSLATE_NOOP("DNURBS", "Linear"),
        QT_TRANSLATE_NOOP("DNURBS", "In"),
        QT_TRANSLATE_NOOP("DNURBS", "Out"),
        QT_TRANSLATE_NOOP("DNURBS", "Nearest"),
        QT_TRANSLATE_NOOP("DNURBS", "Up"),
        QT_TRANSLATE_NOOP("DNURBS", "Structure"),
        QT_TRANSLATE_NOOP("DNURBS", "Morph"),
        QT_TRANSLATE_NOOP("DNURBS", "Math"),
        QT_TRANSLATE_NOOP("DNURBS", "Model"),
        QT_TRANSLATE_NOOP("DNURBS", "Link"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
