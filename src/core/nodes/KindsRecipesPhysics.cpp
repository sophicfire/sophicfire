// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): physics recipes in one node each, built on the
// batch-23 goals and solver (core/nodes/Physics.h), Architecture category, group Recipes:
//  - Tensile Canopy: a membrane between masts, corners alternately high and low, its edges held by cables. Every edge of
//    the membrane pulls like a cable of no rest length (a force density: the membrane's tension), the edge cables pull
//    harder; with the corners anchored the net settles into the saddle such canopies take, the edges curving in between
//    the corners. Masts, back stays and plates added.
//  - Inflatable Pavilion: a lobed outline held to the ground, a membrane that resists stretching, pressure inside; the
//    entrances are lengths of the edge held up on arches, so the membrane lifts over doorways.
//  - Kinetic Facade: hinge, slider and spring presets. fold: an accordion screen of panels hinged edge to edge, every
//    other hinge running in the track (Opening sets the fold); slide: stacking shutters on their own tracks, each
//    dragging the next when it reaches it; spring: a grid of flaps hinged at the top, held shut by springs, the wind
//    pushing them open (a gust varying across the facade by Seed).
// Our own design and code; the method (goals averaged by a projection solver) is batch 23's.
#include <algorithm>
#include <cmath>

#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/Physics.h"
#include "core/nodes/RecipeMesh.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace ph = dn::nodes::physics;
using namespace dn::nodes::attr;
using dn::nodes::recipe::MeshBuilder;

constexpr const char* kCat = "Architecture";
constexpr const char* kGroup = "Recipes";

Port listPort(const char* name, Type t)
{
    Port p = out(name, t);
    p.list = true;
    return p;
}

bool finiteAll(RunArgs& a, std::initializer_list<std::pair<size_t, const char*>> inputs, std::string& error)
{
    for (const auto& [i, name] : inputs)
        for (const Value& v : a.in[i])
            if (const double* d = v.asNumber(); d && (!std::isfinite(*d) || std::fabs(*d) > 1e9)) {
                error = tr("%1 must be a finite number.", name);
                return false;
            }
    return true;
}

// A disc-like mesh: a centre point and `rings` rings, ring m the outline scaled by m / rings; quads between rings,
// triangles round the centre, faces turning anticlockwise seen from above (normals up).
struct PolarMesh {
    std::shared_ptr<ON_Mesh> mesh;
    int perRing = 0, rings = 0;
    int boundary(int k) const { return 1 + (rings - 1) * perRing + (k % perRing); }
};
PolarMesh polarMesh(const std::vector<ON_2dPoint>& outline, int rings, double z = 0)
{
    PolarMesh pm;
    pm.perRing = int(outline.size()), pm.rings = rings;
    auto m = std::make_shared<ON_Mesh>();
    m->m_V.Append(ON_3fPoint(0, 0, float(z)));
    for (int r = 1; r <= rings; ++r)
        for (const ON_2dPoint& p : outline) {
            const double s = double(r) / rings;
            m->m_V.Append(ON_3fPoint(float(p.x * s), float(p.y * s), float(z)));
        }
    const int n = pm.perRing;
    for (int k = 0; k < n; ++k) m->SetTriangle(m->m_F.Count(), 0, 1 + k, 1 + (k + 1) % n);
    for (int r = 1; r < rings; ++r)
        for (int k = 0; k < n; ++k) {
            const int a = 1 + (r - 1) * n + k, b = 1 + (r - 1) * n + (k + 1) % n;
            const int c = 1 + r * n + (k + 1) % n, d = 1 + r * n + k;
            m->SetQuad(m->m_F.Count(), a, d, c, b);
        }
    // SetQuad(a, d, c, b): a (inner, k) -> d (outer, k) -> c (outer, k+1) -> b (inner, k+1): anticlockwise from above.
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    pm.mesh = m;
    return pm;
}

std::shared_ptr<ON_Mesh> meshBack(const ph::Solver& s, size_t vertices)
{
    for (const auto& g : s.shapes())
        if (auto* m = ON_Mesh::Cast(g.get()); m && size_t(m->m_V.Count()) == vertices) {
            auto out = std::make_shared<ON_Mesh>(*m);
            out->ComputeFaceNormals();
            out->ComputeVertexNormals();
            return out;
        }
    return nullptr;
}

void paint(ON_Mesh& m, const ON_Color& c)
{
    m.m_C.SetCount(0);
    for (int i = 0; i < m.m_V.Count(); ++i) m.m_C.Append(c);
}

Value meshValue(std::shared_ptr<ON_Mesh> m) { return Value::geometry(std::shared_ptr<const ON_Geometry>(std::move(m))); }

std::shared_ptr<ON_Mesh> builtMesh(MeshBuilder& mb, const char* attrName = "part")
{
    if (mb.mesh.m_F.Count() == 0) return nullptr;
    mb.finish();
    (void)attrName;
    return std::make_shared<ON_Mesh>(std::move(mb.mesh));
}

Value withParts(std::shared_ptr<ON_Mesh> m, const std::vector<std::string>& parts)
{
    auto col = makeColumn("part", Domain::Face, AType::Text, parts.size());
    col->txt = parts;
    std::shared_ptr<const Attributes> a = std::make_shared<Attributes>();
    a = a->with(col);
    return Value::geometry(withAttributes(GeomPtr(std::move(m)), a));
}

void report(RunArgs& a, const ph::Solver& s, size_t itersOut)
{
    a.out[itersOut].push_back(Value::integer(s.iterations()));
    if (s.diverged()) a.warnings.push_back(tr("The solver flew apart: lower the pressure or the loads."));
    else if (!s.atRest()) a.warnings.push_back(tr("Not quite at rest after %1 iterations.", std::to_string(s.iterations())));
}

// ---------------------------------------------------------------- tensile canopy
NodeKind tensileCanopy()
{
    NodeKind k = kind("recipe.canopy", "Tensile Canopy", kCat);
    k.group = kGroup;
    k.inputs = {in("Corners", Type::Integer, integer(4)), in("Span", Type::Number, num(14)), in("High", Type::Number, num(6)),
                in("Low", Type::Number, num(2.6)),       in("Cable", Type::Number, num(6)), in("Density", Type::Integer, integer(16)),
                maybe(in("Plane", Type::Plane))};
    k.outputs = {out("Membrane", Type::Geometry), listPort("Cables", Type::Geometry), out("Masts", Type::Geometry),
                 listPort("Stays", Type::Geometry), out("Iterations", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!finiteAll(a, {{1, "Span"}, {2, "High"}, {3, "Low"}, {4, "Cable"}}, error)) return false;
        const long long n = integerOf(a.in[0]);
        if (n < 3 || n > 8) return error = tr("Corners is 3 to 8."), false;
        const double span = number(a.in[1]), high = number(a.in[2]), low = number(a.in[3]), cable = number(a.in[4]);
        if (!(span > 0) || !(high > 0) || !(low >= 0)) return error = tr("Span and High must be more than 0, Low 0 or more."), false;
        if (!(cable > 0)) return error = tr("Cable must be more than 0 (how hard the edge cables pull against the membrane)."), false;
        const int density = int(std::clamp<long long>(integerOf(a.in[5]), 4, 48));
        const ON_Plane plane = a.in[6].empty() ? ON_Plane::World_xy : planeOf(a.in[6]);
        ON_Xform toPlane;
        toPlane.ChangeBasis(plane, ON_Plane::World_xy);

        // The outline: a regular polygon, `density` points along each side.
        const double R = span / 2 / std::cos(ON_PI / double(n)) * (n == 4 ? 1.0 : 1.0);
        const double turn = ON_PI / 2 - ON_PI / double(n);
        std::vector<ON_2dPoint> corners, outline;
        for (int c = 0; c < n; ++c) corners.emplace_back(R * std::cos(turn + 2 * ON_PI * c / n), R * std::sin(turn + 2 * ON_PI * c / n));
        for (int c = 0; c < n; ++c)
            for (int s = 0; s < density; ++s) outline.push_back(corners[size_t(c)] + (corners[size_t((c + 1) % n)] - corners[size_t(c)]) * (double(s) / density));
        const double mean = (high + low) / 2;
        PolarMesh pm = polarMesh(outline, density, mean);

        std::vector<ph::GoalPtr> goals;
        // The membrane: every edge a zero-length spring (its tension), plus a little smoothing of the inner points.
        auto springs = ph::meshSprings(pm.mesh, 0, 1);
        goals.insert(goals.end(), springs.goals.begin(), springs.goals.end());
        // The edge cables: the boundary edges pull `cable` times as hard.
        ON_3dPointArray ring;
        for (int i = 0; i <= pm.perRing; ++i) ring.Append(ON_3dPoint(pm.mesh->m_V[pm.boundary(i)]));
        auto ringCurve = std::make_shared<ON_PolylineCurve>(ring);
        for (int i = 0; i < pm.perRing; ++i)
            goals.push_back(ph::length(ON_Line(ring[i], ring[i + 1]), 0, -1, -1, cable, ringCurve));
        // The corners on their masts and plates, alternately high and low.
        std::vector<ON_3dPoint> tops;
        for (int c = 0; c < n; ++c) {
            const ON_3dPoint p(pm.mesh->m_V[pm.boundary(c * density)]);
            const bool up = c % 2 == 0;
            const ON_3dPoint t(p.x, p.y, up ? high : low);
            tops.push_back(t);
            goals.push_back(ph::anchor(p, t, 1e4, true));
        }
        goals.push_back(ph::showGoal(pm.mesh));
        ph::Solver solver;
        ph::Settings st;
        st.iterations = 6000, st.threshold = span * 1e-6, st.tolerance = span * 1e-7;
        solver.setup(goals, st);
        solver.run(st.iterations);
        auto membrane = meshBack(solver, size_t(pm.mesh->m_V.Count()));
        if (!membrane) return error = tr("The membrane did not come back from the solver."), false;
        paint(*membrane, ON_Color(250, 250, 247));
        membrane->Transform(toPlane);
        a.out[0].push_back(meshValue(membrane));
        for (const auto& g : solver.shapes())
            if (auto* c = ON_PolylineCurve::Cast(g.get())) {
                auto copy = std::make_unique<ON_PolylineCurve>(*c);
                copy->Transform(toPlane);
                a.out[1].push_back(geometry(std::move(copy)));
            }
        // Masts leaning out a little at the high corners, posts at the low ones, back stays to the ground.
        MeshBuilder mb;
        const ON_Xform id = toPlane;
        const ON_Color steel(84, 88, 92);
        // Card 45G: the steel's sizes were metres (a 0.11 radius) whatever the model's unit, so in a millimetre model
        // (Span 20000) the masts were hairlines. Sized with the canopy instead: the same at the default 14 m span.
        const double k = span / 14.0;
        for (int c = 0; c < n; ++c) {
            const ON_3dPoint t = tops[size_t(c)];
            ON_3dVector outward(t.x, t.y, 0);
            outward.Unitize();
            const bool up = c % 2 == 0;
            const ON_3dPoint foot = t + outward * (up ? 0.12 * high : 0.0) - ON_3dVector(0, 0, t.z);
            const ON_3dPoint head = t + outward * (0.15 * k) + ON_3dVector(0, 0, 0.35 * k);
            // a mast as a slim prism from foot to head
            const ON_3dVector axis = head - foot;
            ON_Plane mp(foot, axis);
            ON_Xform mx;
            mx.ChangeBasis(mp, ON_Plane::World_xy);
            mb.current = up ? "mast" : "post";
            mb.post(id * mx, 0, 0, (up ? 0.11 : 0.08) * k, 0, axis.Length(), 10, steel);
            mb.current = "plate";
            mb.box(id, ON_3dPoint(foot.x - 0.35 * k, foot.y - 0.35 * k, 0), ON_3dPoint(foot.x + 0.35 * k, foot.y + 0.35 * k, 0.12 * k), ON_Color(150, 150, 146));
            if (up) {
                const ON_3dPoint ground = foot + outward * (0.55 * high);
                for (double side : {-0.35, 0.35}) {
                    ON_3dVector across(-outward.y, outward.x, 0);
                    ON_Line stay(head, ground + across * (side * high));
                    stay.Transform(toPlane);
                    a.out[3].push_back(geometry(new ON_LineCurve(stay)));
                }
            }
        }
        auto masts = builtMesh(mb);
        if (masts) a.out[2].push_back(withParts(masts, mb.part));
        report(a, solver, 4);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "A tensile canopy in one node: a membrane on Corners masts and posts, alternately High and Low, its edges held by cables (Cable: how hard they pull against the membrane: more, straighter edges), found by the physics solver; with masts, plates and back stays"));
    withLengths(k, {LengthMode::WorkInMetres, {{"Span", 14, 1, 1, 500, "a canopy"}, {"High", 6, 1, 0.5, 200, "a mast"}, {"Low", 2.6}}, {}, {}});  // card 46A
    return k;
}

// ---------------------------------------------------------------- inflatable pavilion
NodeKind inflatablePavilion()
{
    NodeKind k = kind("recipe.pillow", "Inflatable Pavilion", kCat);
    k.group = kGroup;
    k.inputs = {in("Size", Type::Number, num(18)),       in("Lobes", Type::Integer, integer(3)), in("Entrances", Type::Integer, integer(3)),
                in("Pressure", Type::Number, num(1)),    in("Density", Type::Integer, integer(18)), maybe(in("Plane", Type::Plane))};
    k.outputs = {out("Membrane", Type::Geometry), listPort("Edges", Type::Geometry), out("Height", Type::Number), out("Iterations", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!finiteAll(a, {{0, "Size"}, {3, "Pressure"}}, error)) return false;
        const double size = number(a.in[0]), pressure = number(a.in[3]);
        const long long lobes = integerOf(a.in[1]), doors = integerOf(a.in[2]);
        if (!(size > 0)) return error = tr("Size must be more than 0."), false;
        if (lobes < 0 || lobes > 8 || doors < 0 || doors > 6) return error = tr("Lobes is 0 to 8, Entrances 0 to 6."), false;
        if (!(pressure > 0) || pressure > 1.5) return error = tr("Pressure is more than 0, at most 1.5."), false;
        const int density = int(std::clamp<long long>(integerOf(a.in[4]), 6, 40));
        const ON_Plane plane = a.in[5].empty() ? ON_Plane::World_xy : planeOf(a.in[5]);
        ON_Xform toPlane;
        toPlane.ChangeBasis(plane, ON_Plane::World_xy);

        const int per = density * 6;
        const double R = size / 2;
        std::vector<ON_2dPoint> outline;
        for (int i = 0; i < per; ++i) {
            const double t = 2 * ON_PI * i / per;
            const double r = R * (lobes > 0 ? (1 + 0.16 * std::cos(double(lobes) * t)) / 1.16 : 1.0);
            outline.emplace_back(r * std::cos(t), r * std::sin(t));
        }
        PolarMesh pm = polarMesh(outline, density, 0);
        // Which outline points are entrances: arcs centred between lobes (or evenly round), a fifth of a lobe wide.
        std::vector<char> door(size_t(per), 0);
        const int d = int(doors);
        for (int e = 0; e < d; ++e) {
            const double centre = lobes > 0 ? (2 * ON_PI * (e % lobes)) / lobes + (d > lobes ? ON_PI / lobes : 0) : 2 * ON_PI * e / std::max(d, 1);
            const double half = ON_PI * 0.09 * (lobes > 0 ? 3.0 / std::max<long long>(lobes, 3) : 1.0);
            for (int i = 0; i < per; ++i) {
                double dt = std::fabs(std::remainder(2 * ON_PI * i / per - centre, 2 * ON_PI));
                if (dt < half) door[size_t(i)] = 1;
            }
        }
        std::vector<ph::GoalPtr> goals;
        // The membrane resists stretching (springs at their flat lengths): pressure stretches it into a taut cushion.
        // (A fuller cut lets it rise with less pressure but folds near the ground ring; a smoothing goal fights the
        // pressure: both tried and left out.)
        auto springs = ph::meshSprings(pm.mesh, 1.0, 1);
        goals.insert(goals.end(), springs.goals.begin(), springs.goals.end());
        const double p = 0.9 * pressure / size;  // scaled so the default reads the same at any size (18 across: about 5.5 high)
        auto press = ph::meshGoals("Pressure", pm.mesh, p, 1);
        goals.insert(goals.end(), press.begin(), press.end());
        // The ground ring held; at each entrance the edge is held on an arch (an entrance frame, a round-headed opening
        // about a seventh of Size high at its crown, at least door height), so the membrane lifts over it.
        const double crown = std::max(size / 7, 2.4 * size / 18);
        for (int i = 0; i < per; ++i) {
            const ON_3dPoint q(pm.mesh->m_V[pm.boundary(i)]);
            if (!door[size_t(i)]) {
                goals.push_back(ph::anchor(q, q, 1e4, true));
                continue;
            }
            // where along its run of entrance points this one lies (0..1)
            int back = 0, ahead = 0;
            while (back < per && door[size_t((i - back - 1 + per) % per)]) ++back;
            while (ahead < per && door[size_t((i + ahead + 1) % per)]) ++ahead;
            const double t = double(back + 1) / double(back + ahead + 2);
            goals.push_back(ph::anchor(q, q + ON_3dVector(0, 0, crown * std::sqrt(std::sin(ON_PI * t))), 1e4, true));
        }
        goals.push_back(ph::showGoal(pm.mesh));
        ph::Solver solver;
        ph::Settings st;
        st.iterations = 40000, st.threshold = size * 1e-5, st.tolerance = size * 1e-7;
        solver.setup(goals, st);
        solver.run(st.iterations);
        auto membrane = meshBack(solver, size_t(pm.mesh->m_V.Count()));
        if (!membrane) return error = tr("The membrane did not come back from the solver."), false;
        double top = 0;
        for (int i = 0; i < membrane->m_V.Count(); ++i) top = std::max(top, double(membrane->m_V[i].z));
        paint(*membrane, ON_Color(236, 242, 246));
        // The edge: the ground ring and the entrance arches, as one closed polyline.
        ON_3dPointArray edge;
        for (int i = 0; i <= per; ++i) edge.Append(ON_3dPoint(membrane->m_V[pm.boundary(i)]));
        membrane->Transform(toPlane);
        a.out[0].push_back(meshValue(membrane));
        auto ec = std::make_unique<ON_PolylineCurve>(edge);
        ec->Transform(toPlane);
        a.out[1].push_back(geometry(std::move(ec)));
        a.out[2].push_back(Value::number(top));
        report(a, solver, 3);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "An inflatable pavilion in one node: a membrane over a round or lobed outline (Lobes), held to the ground and inflated by Pressure (found by the physics solver); Entrances are lengths of the edge held up on arches, so the membrane lifts over doorways. Height gives the top"));
    withLengths(k, {LengthMode::WorkInMetres, {{"Size", 18, 1, 1, 500, "a pavilion"}}, {}, {{"Height", 1}}});  // card 46A
    return k;
}

// ---------------------------------------------------------------- kinetic facade presets
NodeKind kineticFacade()
{
    NodeKind k = kind("recipe.kinetic", "Kinetic Facade", kCat);
    k.group = kGroup;
    k.inputs = {in("Preset", Type::Text, text("fold")), in("Opening", Type::Number, num(0.5)), in("Width", Type::Number, num(12)),
                in("Height", Type::Number, num(3.2)),   in("Panels", Type::Integer, integer(8)), in("Seed", Type::Integer, integer(1)),
                maybe(in("Plane", Type::Plane))};
    k.outputs = {out("Panels", Type::Geometry), listPort("Lines", Type::Geometry), out("Iterations", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!finiteAll(a, {{1, "Opening"}, {2, "Width"}, {3, "Height"}}, error)) return false;
        std::string preset = words(a.in[0]);
        for (char& c : preset) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (preset == "hinge" || preset == "accordion") preset = "fold";
        if (preset == "slider" || preset == "sliding") preset = "slide";
        if (preset == "springs" || preset == "flaps" || preset == "wind") preset = "spring";
        if (preset != "fold" && preset != "slide" && preset != "spring") return error = tr("Preset is fold (hinges), slide (sliders) or spring (springs)."), false;
        const double open = std::clamp(number(a.in[1]), 0.0, 1.0), W = number(a.in[2]), H = number(a.in[3]);
        if (!(W > 0) || !(H > 0)) return error = tr("Width and Height must be more than 0."), false;
        const int P = int(std::clamp<long long>(integerOf(a.in[4]), 2, 60));
        const unsigned seed = unsigned(integerOf(a.in[5]));
        // The facade's plane: x along it, y up, its normal outwards (default: the world XZ plane, facing -Y).
        const ON_Plane plane = a.in[6].empty() ? ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis) : planeOf(a.in[6]);
        // Local: x along, y into the wall (negative y: out toward the street), z up.
        ON_Xform toPlane(1);
        for (int r = 0; r < 3; ++r)
            toPlane.m_xform[r][0] = plane.xaxis[r], toPlane.m_xform[r][1] = -plane.zaxis[r], toPlane.m_xform[r][2] = plane.yaxis[r],
            toPlane.m_xform[r][3] = plane.origin[r];
        std::vector<ph::GoalPtr> goals;
        ph::Settings st;
        st.iterations = 12000, st.threshold = W * 1e-7, st.tolerance = W * 1e-7;
        MeshBuilder mb;
        const ON_Color panelCol(206, 176, 128), railCol(70, 70, 72);
        auto line = [&](const ON_3dPoint& p, const ON_3dPoint& q) {
            ON_Line l(toPlane * p, toPlane * q);
            a.out[1].push_back(geometry(new ON_LineCurve(l)));
        };
        ph::Solver solver;
        if (preset == "fold") {
            // Points along the bottom and top: b_k, t_k (k = 0..P). Panel k between k and k+1, a diagonal keeping it
            // rigid; a hinge at every inner k, its angle alternately + and - (a zigzag).
            const double pw = W / P, tilt = open * ON_PI * 0.44, angle = 2 * tilt;  // each panel turned tilt off the track
            std::vector<ON_3dPoint> b, t;
            // the free hinge lines start a hair out of the track, so every fold goes the same way
            for (int i = 0; i <= P; ++i) {
                const double y = i % 2 ? 0.02 * pw : 0.0;  // the way these hinges fold; mirrored outwards below
                b.emplace_back(i * pw, y, 0), t.emplace_back(i * pw, y, H);
            }
            for (int i = 0; i < P; ++i) {
                for (const ON_Line& l : {ON_Line(b[i], b[i + 1]), ON_Line(t[i], t[i + 1]), ON_Line(b[i], t[i]), ON_Line(b[i], t[i + 1])})
                    goals.push_back(ph::length(l, -1, -1, -1, 200));
            }
            goals.push_back(ph::length(ON_Line(b[P], t[P]), -1, -1, -1, 200));
            // Each hinge's tips are the panels' far edges: at a hinge in the track they are the free lines, which it turns.
            for (int i = 1; i < P; ++i) goals.push_back(ph::hinge(b[i], t[i], b[i - 1], t[i + 1], (i % 2 ? -1 : 1) * angle, 20));
            // The opening drives it: the hinge lines in the track drawn together (a slider in the track pulling the
            // screen shut), two panels' widths times the cosine of the tilt apart.
            for (int i = 0; i + 2 <= P; i += 2) {
                goals.push_back(ph::length(ON_Line(b[i], b[i + 2]), 2 * pw * std::cos(tilt), -1, -1, 200));
                goals.push_back(ph::length(ON_Line(t[i], t[i + 2]), 2 * pw * std::cos(tilt), -1, -1, 200));
            }
            // The first edge fixed in the frame; the edges at every other hinge run in the track (y = 0); all stay
            // level (bottom at 0, top at H).
            goals.push_back(ph::anchor(b[0], b[0], 1e4, true));
            goals.push_back(ph::anchor(t[0], t[0], 1e4, true));
            for (int i = 1; i <= P; ++i) {
                goals.push_back(ph::anchorXYZ(b[i], false, i % 2 == 0, true, 1e4, true));
                goals.push_back(ph::anchorXYZ(t[i], false, i % 2 == 0, true, 1e4, true));
            }
            solver.setup(goals, st);
            solver.run(st.iterations);
            // Read the points back through the goals: the anchors' particles.
            auto at = [&](const ON_3dPoint& p) {
                int best = -1;
                double bd = 1e300;
                for (size_t i = 0; i < solver.starts().size(); ++i)
                    if (double dd = solver.starts()[i].DistanceTo(p); dd < bd) bd = dd, best = int(i);
                return best >= 0 ? solver.positions()[size_t(best)] : p;
            };
            std::vector<ON_3dPoint> B, T;
            for (int i = 0; i <= P; ++i) B.push_back(at(b[i])), T.push_back(at(t[i]));
            // folded towards +y (into the wall): the same fold mirrored to stand out from it
            for (auto* v : {&B, &T})
                for (ON_3dPoint& q : *v) q.y = -q.y;
            for (int i = 0; i < P; ++i) {
                // the panel as a thin slab between its two hinge lines
                ON_3dVector along = B[i + 1] - B[i];
                const double len = along.Length();
                if (len < 1e-9) continue;
                ON_3dVector x = along / len, z(0, 0, 1), y = ON_CrossProduct(z, x);
                ON_Xform f(1);
                for (int r = 0; r < 3; ++r) f.m_xform[r][0] = x[r], f.m_xform[r][1] = y[r], f.m_xform[r][2] = z[r], f.m_xform[r][3] = B[i][r];
                mb.current = "panel";
                mb.box(toPlane * f, {0.02, -0.02, 0.0}, {len - 0.02, 0.02, H}, panelCol);
                // slats: horizontal fins on each panel
                for (double zz = H * 0.1; zz < H * 0.95; zz += H / 9) mb.box(toPlane * f, {0.04, -0.05, zz}, {len - 0.04, 0.0, zz + 0.04}, ON_Color(184, 152, 106));
            }
            line(ON_3dPoint(0, 0, H + 0.05), ON_3dPoint(W, 0, H + 0.05));
            line(ON_3dPoint(0, 0, -0.05), ON_3dPoint(W, 0, -0.05));
            for (int i = 1; i < P; ++i) line(B[i], T[i]);  // the hinges
        } else if (preset == "slide") {
            // P shutters on P tracks one behind the other; each drags the next when it reaches it (a length that only
            // acts outside [overlap, width]); the last is pulled to where Opening puts it, the first stays.
            const double pw = W / P * 1.04;
            std::vector<ON_3dPoint> L, Rr;
            for (int i = 0; i < P; ++i) {
                const double y = 0.09 * i;
                L.emplace_back(i * (W / P), y, 0), Rr.emplace_back(i * (W / P) + pw, y, 0);
                goals.push_back(ph::length(ON_Line(L.back(), Rr.back()), -1, -1, -1, 500));
                goals.push_back(ph::anchorXYZ(L.back(), false, true, true, 1e4, true));
                goals.push_back(ph::anchorXYZ(Rr.back(), false, true, true, 1e4, true));
            }
            goals.push_back(ph::anchor(L[0], L[0], 1e4, true));
            // the catches: neighbours (one track apart) no nearer than a stack's step, no further than a panel's width
            const double step = 0.06 * pw;
            for (int i = 0; i + 1 < P; ++i)
                goals.push_back(ph::length(ON_Line(L[size_t(i)], L[size_t(i + 1)]), -1, std::hypot(step, 0.09), std::hypot(W / P, 0.09), 100));
            const ON_3dPoint last = L[size_t(P - 1)];
            const ON_3dPoint to(last.x * (1 - open) + step * (P - 1) * open, last.y, 0);
            // The last shutter is moved there a little at a time (each step shorter than a catch's slack), the solver
            // settling after each, so shutters push and drag one another instead of passing through.
            const int moves = std::clamp(int(std::ceil(last.DistanceTo(to) / (0.4 * step))) + 1, 1, 400);
            ph::Solver previous;
            for (int k = 1; k <= moves; ++k) {
                std::vector<ph::GoalPtr> now = goals;
                now.push_back(ph::anchor(last, last + (to - last) * (double(k) / moves), 1e4, true));
                solver.setup(now, st, k > 1 ? &previous : nullptr);
                solver.run(k == moves ? st.iterations : 400);  // with 60 the shutters fell behind and stood half closed
                previous = solver;
            }
            auto at = [&](const ON_3dPoint& p) {
                for (size_t i = 0; i < solver.starts().size(); ++i)
                    if (solver.starts()[i].DistanceTo(p) < 1e-9) return solver.positions()[i];
                return p;
            };
            for (int i = 0; i < P; ++i) {
                const ON_3dPoint l = at(L[size_t(i)]);
                mb.current = "shutter";
                mb.box(toPlane, {l.x + 0.01, l.y - 0.025, 0.05}, {l.x + pw - 0.01, l.y + 0.025, H - 0.05}, panelCol);
                // vertical battens: a screen, not a door
                for (double x = 0.06; x < pw - 0.05; x += 0.12)
                    mb.box(toPlane, {l.x + x, l.y - 0.045, 0.1}, {l.x + x + 0.05, l.y - 0.025, H - 0.1}, ON_Color(176, 144, 98));
            }
            for (int i = 0; i < P; ++i) {
                const double y = 0.09 * i;
                line(ON_3dPoint(0, y, H), ON_3dPoint(W + pw, y, H));
                line(ON_3dPoint(0, y, 0), ON_3dPoint(W + pw, y, 0));
            }
        } else {
            // spring: C x R flaps, about square, hinged at the top, held shut by a spring at the bottom corners, the
            // wind (Opening its strength) pushing out, a gust that varies across the facade.
            const int C = P, Rw = std::max(1, int(std::lround(H / (W / P))));
            const double fw = W / C, fh = H / Rw;
            auto gust = [&](int i, int j) {
                const double ph1 = double(seed % 97) * 0.37;
                return 0.55 + 0.45 * std::sin(i * 0.7 + ph1) * std::cos(j * 0.9 - ph1 * 0.5) * 0.8 + 0.2 * std::sin(i * 1.9 + j * 1.3 + ph1);
            };
            struct Flap { ON_3dPoint a, b, c, d; };  // top left, top right, bottom right, bottom left
            std::vector<Flap> flaps;
            for (int j = 0; j < Rw; ++j)
                for (int i = 0; i < C; ++i) {
                    const double x0 = i * fw + 0.03, x1 = (i + 1) * fw - 0.03, z1 = (j + 1) * fh - 0.03, z0 = j * fh + 0.03;
                    Flap f{ON_3dPoint(x0, 0, z1), ON_3dPoint(x1, 0, z1), ON_3dPoint(x1, 0, z0), ON_3dPoint(x0, 0, z0)};
                    flaps.push_back(f);
                    goals.push_back(ph::anchor(f.a, f.a, 1e4, true));
                    goals.push_back(ph::anchor(f.b, f.b, 1e4, true));
                    for (const ON_Line& l : {ON_Line(f.b, f.c), ON_Line(f.c, f.d), ON_Line(f.d, f.a), ON_Line(f.a, f.c)})
                        goals.push_back(ph::length(l, -1, -1, -1, 300));
                    // the springs: the bottom corners pulled back to shut
                    goals.push_back(ph::anchor(f.c, f.c, 1, false));
                    goals.push_back(ph::anchor(f.d, f.d, 1, false));
                    const double g = std::clamp(gust(i, j), 0.0, 1.2);
                    goals.push_back(ph::load({f.c, f.d}, ON_3dVector(0, -open * g * fh * 1.2, 0), 1));
                }
            solver.setup(goals, st);
            solver.run(st.iterations);
            auto at = [&](const ON_3dPoint& p) {
                for (size_t i = 0; i < solver.starts().size(); ++i)
                    if (solver.starts()[i].DistanceTo(p) < 1e-9) return solver.positions()[i];
                return p;
            };
            for (const Flap& f : flaps) {
                const ON_3dPoint A = f.a, Bp = f.b, Cp = at(f.c), D = at(f.d);
                mb.current = "flap";
                mb.quad(toPlane * D, toPlane * Cp, toPlane * Bp, toPlane * A, ON_Color(196, 206, 212));
                mb.quad(toPlane * A, toPlane * Bp, toPlane * Cp, toPlane * D, ON_Color(150, 162, 170));
            }
            for (int j = 0; j <= Rw; ++j) line(ON_3dPoint(0, -0.02, j * fh), ON_3dPoint(W, -0.02, j * fh));
            for (int i = 0; i <= C; ++i) line(ON_3dPoint(i * fw, -0.02, 0), ON_3dPoint(i * fw, -0.02, H));
        }
        (void)railCol;
        auto m = builtMesh(mb);
        if (m) a.out[0].push_back(withParts(m, mb.part));
        report(a, solver, 2);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
        "Kinetic facade presets solved by physics: fold (an accordion screen of panels on hinges, every other hinge in the track), slide (stacking shutters on sliders, each dragging the next) or spring (flaps hinged at the top, held by springs, opened by a gusting wind); Opening 0 to 1 moves them"));
    withLengths(k, {LengthMode::WorkInMetres, {{"Width", 12, 1, 0.5, 500, "a facade"}, {"Height", 3.2, 1, 0.5, 100, "a facade"}}, {}, {}});  // card 46A
    return k;
}

std::vector<NodeKind> physicsRecipeKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(tensileCanopy());
    ks.push_back(inflatablePavilion());
    ks.push_back(kineticFacade());
    return ks;
}

}  // namespace

[[maybe_unused]] const bool physicsRecipeKindsAdded = addKindSource([] { return physicsRecipeKinds(); });

}  // namespace dn::nodes::kindlib
