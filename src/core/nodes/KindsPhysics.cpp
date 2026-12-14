// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Physics nodes (docs/commands/physics_nodes.md; batch 23 card B): goals, the Solver that runs them to rest, the Live
// Solver that steps them a little each frame while it plays, Mesh Springs and Show. The goals and the solver are in
// Physics.h; this file only reads the inputs and hands values on. Added with addKindSource (never during static set-up).
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Physics.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace ph = dn::nodes::physics;

Value goalValue(ph::GoalPtr g) { return geometry(new ph::GoalObject(std::move(g))); }

std::shared_ptr<const ON_Geometry> shared(const Data& d)
{
    if (d.empty()) return nullptr;
    const auto* g = d[0].asGeometry();
    return g ? *g : nullptr;
}

std::shared_ptr<const ON_Mesh> meshOf(const Data& d)
{
    auto g = shared(d);
    const ON_Mesh* m = ON_Mesh::Cast(g.get());
    return m ? std::shared_ptr<const ON_Mesh>(g, m) : nullptr;
}

std::shared_ptr<const ON_Mesh> needMesh(const Data& d, std::string& error)
{
    auto m = meshOf(d);
    if (!m || m->m_F.Count() == 0) error = tr("Mesh takes a mesh.");
    return m;
}

// The two ends of a line (a curve's start and end), false when it is not a curve.
bool lineOf(const Data& d, ON_Line& line)
{
    const ON_Curve* c = curveOf(d);
    if (!c) return false;
    line = ON_Line(c->PointAtStart(), c->PointAtEnd());
    return true;
}

// Points from an input: a point (or point object), a point cloud, a mesh's vertices, a curve's points.
std::vector<ON_3dPoint> pointsIn(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d) {
        if (const ON_3dPoint* p = v.asPoint()) out.push_back(*p);
        else if (const ON_Geometry* g = geometryOf(v)) {
            const auto ps = ph::pointsOf(*g);
            out.insert(out.end(), ps.begin(), ps.end());
        }
    }
    return out;
}

double degreesOr(const Data& d, double fallback)
{
    if (d.empty()) return fallback;
    return number(d) * ON_PI / 180.0;
}

// Card 77J: the Method input (Average or Gauss-Seidel), the choices it offers.
std::vector<std::pair<std::string, std::string>> methodChoices()
{
    return {{"Average", "Average"}, {"Gauss-Seidel", "Gauss-Seidel"}};
}
ph::Method methodOf(const Data& d)
{
    std::string w = words(d);
    for (char& c : w) c = char(std::tolower(static_cast<unsigned char>(c)));
    return w.find("gauss") != std::string::npos || w == "gs" || w == "seidel" ? ph::Method::GaussSeidel : ph::Method::Average;
}
Port methodPort()
{
    Port p = whole("Method", Type::Text, text("Average"));
    p.choices = [] { return methodChoices(); };
    return p;
}

ph::Settings settingsOf(RunArgs& a, size_t threshold, size_t tolerance)
{
    ph::Settings s;
    s.threshold = std::max(number(a.in[threshold]), 0.0);
    s.tolerance = number(a.in[tolerance]) > 0 ? number(a.in[tolerance]) : kindlib::tolerance(a.ctx);
    return s;
}

// The goals of the solver's four Goals inputs together.
std::vector<ph::GoalPtr> goalsIn(RunArgs& a, std::vector<std::string>& warnings, int item, std::vector<size_t>* perInput = nullptr)
{
    std::vector<ph::GoalPtr> out;
    int others = 0;
    if (perInput) perInput->assign(4, 0);
    for (size_t i = 0; i < 4; ++i)
        for (const Value& v : a.in[i]) {
            if (auto g = ph::goalOf(geometryOf(v))) {
                // Goals the solver drops (no points) are not counted, so the counts follow the solver's own goals.
                if (!g->start.empty() && perInput) ++(*perInput)[i];
                out.push_back(std::move(g));
            } else ++others;
        }
    if (others && item == 0) warnings.push_back(tr("%1 inputs to Goals are not goals; left out.", others));
    return out;
}

// A residual as short text: 3 significant figures.
std::string residualText(double r)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", r);
    return b;
}

// What both solvers give: the shapes the goals came from, rebuilt where the particles are now (the goals' lines are not
// given: they would be drawn and baked by the hundred), the iterations and the energy.
//
// Card N-C (docs/commands/node_editor_gh.md): also whether it came to rest (Converged); the particles themselves (Points)
// when no goal has a shape to give back (points, loads and anchors alone), so a particle system shows without a Show node
// and its shapes are never doubled by their own points; and, when the goals came in through more than one Goals input,
// each input's shapes in a branch of their own ({path;input}), so a result can be taken goal by goal.
void solverOutputs(RunArgs& a, const ph::Solver& s, const std::vector<size_t>& perInput, const std::string& stoppedBy)
{
    // Card 72D: each kind of goal's residual (how far from met, in its own measure) and why the run stopped.
    for (const ph::Residual& r : s.residuals())
        a.out[5].push_back(Value::text(r.kind + ": " + std::to_string(r.goals) + (r.goals == 1 ? " goal" : " goals") + ", max " + residualText(r.max) +
                                       ", mean " + residualText(r.mean)));
    a.out[6].push_back(Value::text(stoppedBy));
    const auto shapes = s.shapes();
    for (const auto& g : shapes) a.out[0].push_back(Value::geometry(g));
    a.out[1].push_back(Value::integer(s.iterations()));
    a.out[2].push_back(Value::number(s.energy()));
    a.out[3].push_back(Value::boolean(s.atRest()));
    if (shapes.empty())
        for (const ON_3dPoint& p : s.positions()) a.out[4].push_back(Value::point(p));
    // Which input each shape came from: shapes come one per source, in the order the goals first give them.
    std::vector<size_t> sizes(perInput.size(), 0);
    std::set<const ON_Geometry*> seen;
    size_t gi = 0, used = 0;
    for (size_t in = 0; in < perInput.size(); ++in)
        for (size_t k = 0; k < perInput[in] && gi < s.goals().size(); ++k, ++gi)
            if (const auto* src = s.goals()[gi]->source.get(); src && seen.insert(src).second) ++sizes[in];
    for (size_t n : sizes) used += n ? 1 : 0;
    while (!sizes.empty() && sizes.back() == 0) sizes.pop_back();  // no empty branches for the inputs left unused at the end
    if (used > 1 && !a.joinRuns && seen.size() == shapes.size()) a.group(0, sizes);
}

// Card N-C: an anchor whose point no other goal holds holds nothing (its point was typed a little off, or is not one of
// the shape's points): said once.
void warnLoneAnchors(RunArgs& a, const ph::Solver& s)
{
    std::vector<int> uses(s.positions().size(), 0);
    for (size_t g = 0; g < s.goals().size(); ++g)
        for (int i : s.indices(g)) ++uses[size_t(i)];
    int lone = 0;
    for (size_t g = 0; g < s.goals().size(); ++g) {
        const std::string& k = s.goals()[g]->kind;
        if (k != "Anchor" && k != "Anchor XYZ") continue;
        for (int i : s.indices(g))
            if (uses[size_t(i)] == 1) ++lone;
    }
    if (lone)
        a.warnings.push_back(tr("%1 anchors hold no point of the other goals (no point within Tolerance of theirs): they hold nothing. Anchor the shape's own points (Mesh Springs' Naked or Corners, a curve's ends).",
                                lone));
}

std::vector<Port> goalInputs()
{
    return {whole("Goals", Type::Geometry), maybe(whole("Goals 2", Type::Geometry)), maybe(whole("Goals 3", Type::Geometry)),
            maybe(whole("Goals 4", Type::Geometry))};
}

std::vector<Port> solverOuts()
{
    // Card 72D: Residuals and Stopped By at the end (graphs saved before keep their links by name).
    return {out("Geometry", Type::Geometry), out("Iterations", Type::Integer), out("Energy", Type::Number), out("Converged", Type::Boolean),
            out("Points", Type::Point), out("Residuals", Type::Text), out("Stopped By", Type::Text)};
}

NodeKind goalKind(const char* key, const char* name)
{
    NodeKind k = kind(key, name, "Physics");
    k.outputs = {out("Goal", Type::Geometry)};
    return k;
}

void describe(const char* key, const char* text) { addKindDescription(key, text); }

std::vector<NodeKind> physicsKinds()
{
    std::vector<NodeKind> ks;
    // ---- goals on single points
    {
        NodeKind k = goalKind("phys.anchor", "Anchor");
        k.inputs = {in("Point", Type::Point), maybe(in("Target", Type::Point)), in("Strength", Type::Number, num(10000)),
                    in("Hard", Type::Boolean, boolean(false))};
        k.run = [](RunArgs& a, std::string&) {
            const ON_3dPoint p = pointOf(a.in[0]);
            a.out[0].push_back(goalValue(ph::anchor(p, a.in[1].empty() ? p : pointOf(a.in[1]), number(a.in[2]), yes(a.in[3]))));
            return true;
        };
        describe("phys.anchor", QT_TRANSLATE_NOOP("DNURBS", "Holds a point where it is (or pulls it to Target)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.anchor.xyz", "Anchor XYZ");
        k.inputs = {in("Point", Type::Point), in("X", Type::Boolean, boolean(true)), in("Y", Type::Boolean, boolean(true)),
                    in("Z", Type::Boolean, boolean(true)), in("Strength", Type::Number, num(10000)), in("Hard", Type::Boolean, boolean(false))};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(goalValue(ph::anchorXYZ(pointOf(a.in[0]), yes(a.in[1]), yes(a.in[2]), yes(a.in[3]), number(a.in[4]), yes(a.in[5]))));
            return true;
        };
        describe("phys.anchor.xyz", QT_TRANSLATE_NOOP("DNURBS", "Holds only the chosen coordinates of a point; it slides along the others"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.load", "Load");
        k.inputs = {in("Points", Type::Geometry), in("Force", Type::Vector, vector(0, 0, -0.01)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            const auto pts = pointsIn(a.in[0]);
            if (pts.empty()) {
                error = tr("Points takes points, a mesh or a curve.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::load(pts, vectorOf(a.in[1]), number(a.in[2]))));
            return true;
        };
        describe("phys.load", QT_TRANSLATE_NOOP("DNURBS", "A force on points (a mesh's vertices, a curve's points): down for a hanging net, up for a vault. The force is per point, so the rise depends on the mesh's density as well as the load; with springs of rest length 0 the rise is proportional to the load"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.ground", "Ground");
        k.inputs = {in("Points", Type::Geometry), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Strength", Type::Number, num(1)),
                    in("Hard", Type::Boolean, boolean(false))};
        k.run = [](RunArgs& a, std::string& error) {
            const auto pts = pointsIn(a.in[0]);
            if (pts.empty()) {
                error = tr("Points takes points, a mesh or a curve.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::floorGoal(pts, planeOf(a.in[1]), number(a.in[2]), yes(a.in[3]))));
            return true;
        };
        describe("phys.ground", QT_TRANSLATE_NOOP("DNURBS", "Keeps points on the plane's front side"));
        ks.push_back(std::move(k));
    }
    // ---- lengths and angles
    {
        NodeKind k = goalKind("phys.length", "Length");
        // Card N-C: Rest left empty keeps the line's own length; 0 is a real 0 (the ends pulled together).
        k.inputs = {in("Line", Type::Geometry), maybe(in("Rest", Type::Number)), in("Min", Type::Number, num(0)), in("Max", Type::Number, num(0)),
                    in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line l;
            if (!lineOf(a.in[0], l)) {
                error = tr("Line takes a line or a curve (its two ends).");
                return false;
            }
            const double rest = a.in[1].empty() ? -1 : number(a.in[1]);
            if (!a.in[1].empty() && rest < 0) {
                error = tr("Rest must not be negative (leave it empty to keep the line's length).");
                return false;
            }
            a.out[0].push_back(goalValue(ph::length(l, rest, number(a.in[2]), number(a.in[3]), number(a.in[4]), shared(a.in[0]))));
            return true;
        };
        describe("phys.length", QT_TRANSLATE_NOOP("DNURBS", "A spring: the line wants its Rest length (empty: as it is; 0 pulls its ends together); with Max above Min it only keeps the length between them"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.length.equal", "Equal Length");
        k.inputs = {whole("Lines", Type::Geometry), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_Line> lines;
            for (const Value& v : a.in[0]) {
                ON_Line l;
                if (lineOf({v}, l)) lines.push_back(l);
            }
            if (lines.size() < 2) {
                error = tr("Equal Length takes two lines or more.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::equalLength(lines, number(a.in[1]))));
            return true;
        };
        describe("phys.length.equal", QT_TRANSLATE_NOOP("DNURBS", "Lines that all want the same length (their average)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.angle", "Angle");
        k.inputs = {in("Line A", Type::Geometry), in("Line B", Type::Geometry), maybe(in("Angle", Type::Number)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line la, lb;
            if (!lineOf(a.in[0], la) || !lineOf(a.in[1], lb)) {
                error = tr("Line A and Line B take lines.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::angle(la, lb, degreesOr(a.in[2], -1), number(a.in[3]))));
            return true;
        };
        describe("phys.angle", QT_TRANSLATE_NOOP("DNURBS", "Two lines that want to meet at an angle in degrees (empty: the angle they make now)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.rod", "Rod");
        k.inputs = {in("Polyline", Type::Geometry), in("Strength", Type::Number, num(1))};
        k.outputs = {out("Goals", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto src = shared(a.in[0]);
            const ON_Curve* c = ON_Curve::Cast(src.get());
            const auto pts = c ? ph::pointsOf(*c) : std::vector<ON_3dPoint>{};
            if (pts.size() < 3) {
                error = tr("Polyline takes a polyline of three points or more.");
                return false;
            }
            for (size_t i = 0; i + 2 < pts.size(); ++i) a.out[0].push_back(goalValue(ph::rod({pts[i], pts[i + 1], pts[i + 2]}, number(a.in[1]), src)));
            if (c->IsClosed() && pts.size() >= 3) {  // a closed one bends round its seam too
                const size_t n = pts.size();
                a.out[0].push_back(goalValue(ph::rod({pts[n - 2], pts[n - 1], pts[0]}, number(a.in[1]), src)));
                a.out[0].push_back(goalValue(ph::rod({pts[n - 1], pts[0], pts[1]}, number(a.in[1]), src)));
            }
            return true;
        };
        describe("phys.rod", QT_TRANSLATE_NOOP("DNURBS", "Bending stiffness along a polyline: each run of three points wants to be straight"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.hinge", "Hinge");
        k.inputs = {in("A", Type::Point), in("B", Type::Point), in("C", Type::Point), in("D", Type::Point), maybe(in("Angle", Type::Number)),
                    in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(goalValue(ph::hinge(pointOf(a.in[0]), pointOf(a.in[1]), pointOf(a.in[2]), pointOf(a.in[3]), degreesOr(a.in[4], -1),
                                                   number(a.in[5]))));
            return true;
        };
        describe("phys.hinge", QT_TRANSLATE_NOOP("DNURBS", "Two triangles on the edge A-B with tips C and D: the fold between them wants an angle in degrees (0: flat; empty: as it is)"));
        ks.push_back(std::move(k));
    }
    // ---- meshes
    struct MeshKind {
        const char *key, *name, *what, *line;
    };
    for (const MeshKind& mk : {MeshKind{"phys.planarize", "Planarize", "Planarize", QT_TRANSLATE_NOOP("DNURBS", "Each quad of a mesh wants to be flat")},
                               MeshKind{"phys.smooth", "Smooth", "Smooth", QT_TRANSLATE_NOOP("DNURBS", "Each inner vertex of a mesh wants to sit in the middle of its neighbours")},
                               MeshKind{"phys.soapfilm", "Soap Film", "Soap Film", QT_TRANSLATE_NOOP("DNURBS", "A mesh that wants the least area its edges allow (a minimal surface; hold its edges)")}}) {
        NodeKind k = goalKind(mk.key, mk.name);
        k.inputs = {in("Mesh", Type::Geometry), in("Strength", Type::Number, num(1))};
        k.outputs = {out("Goals", Type::Geometry)};
        const std::string what = mk.what;
        k.run = [what](RunArgs& a, std::string& error) {
            auto m = needMesh(a.in[0], error);
            if (!error.empty()) return false;
            for (auto& g : ph::meshGoals(what, m, 0, number(a.in[1]))) a.out[0].push_back(goalValue(std::move(g)));
            if (a.out[0].empty()) a.warnings.push_back(tr("Nothing to do on this mesh."));
            return true;
        };
        describe(mk.key, mk.line);
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.pressure", "Pressure");
        k.inputs = {in("Mesh", Type::Geometry), in("Pressure", Type::Number, num(0.1)), in("Strength", Type::Number, num(1))};
        k.outputs = {out("Goals", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = needMesh(a.in[0], error);
            if (!error.empty()) return false;
            for (auto& g : ph::meshGoals("Pressure", m, number(a.in[1]), number(a.in[2]))) a.out[0].push_back(goalValue(std::move(g)));
            return true;
        };
        describe("phys.pressure", QT_TRANSLATE_NOOP("DNURBS", "Pushes each face of a mesh along its normal, by its area times Pressure (inflates a closed mesh)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.wind", "Wind");
        k.inputs = {in("Mesh", Type::Geometry), in("Wind", Type::Vector, vector(0.01, 0, 0)), in("Strength", Type::Number, num(1))};
        k.outputs = {out("Goals", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = needMesh(a.in[0], error);
            if (!error.empty()) return false;
            for (auto& g : ph::windGoals(m, vectorOf(a.in[1]), number(a.in[2]))) a.out[0].push_back(goalValue(std::move(g)));
            return true;
        };
        describe("phys.wind", QT_TRANSLATE_NOOP("DNURBS", "Wind on a mesh: each face pushed along its normal by the part of the Wind vector across it, times its area (a sail, a membrane)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.volume", "Volume");
        k.inputs = {in("Mesh", Type::Geometry), maybe(in("Volume", Type::Number)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = needMesh(a.in[0], error);
            if (!error.empty()) return false;
            if (!m->IsClosed() && a.item == 0) a.warnings.push_back(tr("The mesh is open: its volume is only a guess."));
            a.out[0].push_back(goalValue(ph::volume(m, a.in[1].empty() ? 0 : number(a.in[1]), number(a.in[2]))));
            return true;
        };
        describe("phys.volume", QT_TRANSLATE_NOOP("DNURBS", "A closed mesh that wants a volume (empty: the one it has now)"));
        ks.push_back(std::move(k));
    }
    // ---- fits
    struct FitKind {
        const char *key, *name, *line;
        int min;
        ph::GoalPtr (*make)(const std::vector<ON_3dPoint>&, double);
    };
    for (const FitKind& fk : {FitKind{"phys.coplanar", "Co-planar", QT_TRANSLATE_NOOP("DNURBS", "Points that want to lie in one plane"), 4, &ph::coplanar},
                              FitKind{"phys.colinear", "Co-linear", QT_TRANSLATE_NOOP("DNURBS", "Points that want to lie on one line"), 3, &ph::colinear},
                              FitKind{"phys.cocircular", "Co-circular", QT_TRANSLATE_NOOP("DNURBS", "Points that want to lie on one circle"), 4, &ph::cocircular}}) {
        NodeKind k = goalKind(fk.key, fk.name);
        k.inputs = {whole("Points", Type::Geometry), in("Strength", Type::Number, num(1))};
        const int min = fk.min;
        const auto make = fk.make;
        k.run = [min, make](RunArgs& a, std::string& error) {
            const auto pts = pointsIn(a.in[0]);
            if (int(pts.size()) < min) {
                error = tr("Points takes %1 points or more.", min);
                return false;
            }
            a.out[0].push_back(goalValue(make(pts, number(a.in[1]))));
            return true;
        };
        describe(fk.key, fk.line);
        ks.push_back(std::move(k));
    }
    // ---- points on things
    {
        NodeKind k = goalKind("phys.oncurve", "On Curve");
        k.inputs = {in("Point", Type::Point), in("Curve", Type::Geometry), in("Strength", Type::Number, num(1)), in("Hard", Type::Boolean, boolean(false))};
        k.run = [](RunArgs& a, std::string& error) {
            auto g = shared(a.in[1]);
            const ON_Curve* c = ON_Curve::Cast(g.get());
            if (!c) {
                error = tr("Curve takes a curve.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::onCurve(pointOf(a.in[0]), std::shared_ptr<const ON_Curve>(g, c), number(a.in[2]), yes(a.in[3]))));
            return true;
        };
        describe("phys.oncurve", QT_TRANSLATE_NOOP("DNURBS", "A point that wants to be on a curve (it may slide along it)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.onplane", "On Plane");
        k.inputs = {in("Point", Type::Point), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Strength", Type::Number, num(1)),
                    in("Hard", Type::Boolean, boolean(false))};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(goalValue(ph::onPlane(pointOf(a.in[0]), planeOf(a.in[1]), number(a.in[2]), yes(a.in[3]))));
            return true;
        };
        describe("phys.onplane", QT_TRANSLATE_NOOP("DNURBS", "A point that wants to be on a plane"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.onmesh", "On Mesh");
        k.inputs = {in("Point", Type::Point), in("Mesh", Type::Geometry), in("Strength", Type::Number, num(1)), in("Hard", Type::Boolean, boolean(false))};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = needMesh(a.in[1], error);
            if (!error.empty()) return false;
            a.out[0].push_back(goalValue(ph::onMesh(pointOf(a.in[0]), m, number(a.in[2]), yes(a.in[3]))));
            return true;
        };
        describe("phys.onmesh", QT_TRANSLATE_NOOP("DNURBS", "A point that wants to be on a mesh"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.collide", "Sphere Collide");
        k.inputs = {whole("Points", Type::Geometry), in("Radius", Type::Number, num(0.5)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            const auto pts = pointsIn(a.in[0]);
            if (pts.size() < 2 || number(a.in[1]) <= 0) {
                error = tr("Sphere Collide takes two points or more and a Radius above zero.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::sphereCollide(pts, number(a.in[1]), number(a.in[2]))));
            return true;
        };
        describe("phys.collide", QT_TRANSLATE_NOOP("DNURBS", "Spheres of a radius round the points push each other apart where they overlap"));
        ks.push_back(std::move(k));
    }
    // ---- helpers
    {
        NodeKind k = kind("phys.meshsprings", "Mesh Springs", "Physics");
        k.inputs = {in("Mesh", Type::Geometry), in("Factor", Type::Number, num(1)), in("Strength", Type::Number, num(1))};
        k.outputs = {out("Goals", Type::Geometry), out("Lines", Type::Geometry), out("Naked", Type::Point), out("Corners", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = needMesh(a.in[0], error);
            if (!error.empty()) return false;
            const ph::MeshSprings s = ph::meshSprings(m, number(a.in[1]), number(a.in[2]));
            for (const auto& g : s.goals) a.out[0].push_back(goalValue(g));
            for (const ON_Line& l : s.lines) a.out[1].push_back(geometry(new ON_LineCurve(l)));
            for (const ON_3dPoint& p : s.naked) a.out[2].push_back(Value::point(p));
            for (const ON_3dPoint& p : s.corners) a.out[3].push_back(Value::point(p));
            return true;
        };
        describe("phys.meshsprings", QT_TRANSLATE_NOOP("DNURBS", "A Length goal for every edge of a mesh (rest = edge length × Factor; 0 pulls every edge short, for a hanging or relaxed net), with its naked and corner vertices"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.show", "Show");
        k.inputs = {in("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto g = shared(a.in[0]);
            if (!g || ph::goalOf(g.get()) || ph::pointsOf(*g).empty()) {
                error = tr("Show takes points, curves or meshes.");
                return false;
            }
            a.out[0].push_back(goalValue(ph::showGoal(g)));
            return true;
        };
        describe("phys.show", QT_TRANSLATE_NOOP("DNURBS", "Hands a shape to the solver unchanged: it comes out of Geometry with its points moved"));
        ks.push_back(std::move(k));
    }
    // ---- solvers
    {
        NodeKind k = kind("phys.solver", "Solver", "Physics");
        k.inputs = goalInputs();
        // Card N-C: 100,000 iterations by default (a hanging chain needs some 50,000 to settle; it stops as soon as it is at
        // rest, so a quick one costs no more), with Converged saying whether it got there.
        for (Port p : {whole("Iterations", Type::Integer, integer(100000)), whole("Threshold", Type::Number, num(1e-7)), whole("Momentum", Type::Number, num(0.9)),
                       whole("Tolerance", Type::Number, num(0)), whole("Max Seconds", Type::Number, num(0)), methodPort()})
            k.inputs.push_back(p);
        k.outputs = solverOuts();
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<size_t> perInput;
            auto goals = goalsIn(a, a.warnings, a.item, &perInput);
            if (goals.empty()) {
                error = tr("Goals takes goals (from the Physics nodes).");
                return false;
            }
            ph::Settings s = settingsOf(a, 5, 7);
            s.momentum = std::clamp(number(a.in[6]), 0.0, 0.99);
            if (a.in.size() > 9) s.method = methodOf(a.in[9]);  // card 77J
            ph::Solver solver;
            solver.setup(std::move(goals), s);
            const long long most = std::clamp<long long>(integerOf(a.in[4]), 1, 1000000);
            // Card 72D: the shared run with its limits (Iterations, Max Seconds, the editor's Stop through progress).
            ph::RunLimit limit;
            limit.steps = most;
            limit.seconds = std::max(number(a.in[8]), 0.0);
            limit.stop = [&] { return a.ctx.progress && !a.ctx.progress("Solver", double(solver.iterations()) / double(most)); };
            const ph::RunReport rep = solver.solve(limit);
            // Card N-A (docs/commands/node_editor_gh.md): flown off: an error, not an empty or absurd result.
            if (rep.stoppedBy == "diverged") {
                error = tr("The solver diverged after %1 iterations: the points flew off (a pressure, load or strength too large for the "
                           "others). Lower it, or raise the strengths that hold the shape.",
                           solver.iterations());
                return false;
            }
            if (rep.stoppedBy == "time") a.warnings.push_back(tr("Stopped by Max Seconds after %1 iterations (Converged is false).", solver.iterations()));
            else if (!solver.atRest()) a.warnings.push_back(tr("Not at rest after %1 iterations (Converged is false): raise Iterations.", solver.iterations()));
            warnLoneAnchors(a, solver);
            solverOutputs(a, solver, perInput, rep.stoppedBy + ": after " + std::to_string(rep.iterations) + " iterations");
            return true;
        };
        describe("phys.solver", QT_TRANSLATE_NOOP("DNURBS", "Moves the goals' points until they come to rest (or Iterations run out)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("phys.live", "Live Solver", "Physics");
        k.inputs = goalInputs();
        for (Port p : {whole("Play", Type::Boolean, boolean(false)), whole("Bouncy", Type::Boolean, boolean(false)), whole("Steps", Type::Integer, integer(10)),
                       whole("Threshold", Type::Number, num(1e-7)), whole("Tolerance", Type::Number, num(0)), methodPort()})
            k.inputs.push_back(p);
        k.outputs = solverOuts();
        // Its solver state lives in ph::lives(), which the window also reads (Play, Reset, Grab): on the window's thread
        // since batch 23's background computing (card G).
        k.mainThread = true;
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<size_t> perInput;
            auto goals = goalsIn(a, a.warnings, a.item, &perInput);
            if (goals.empty()) {
                error = tr("Goals takes goals (from the Physics nodes).");
                return false;
            }
            ph::Settings s = settingsOf(a, 7, 8);
            s.momentum = yes(a.in[5]) ? 0.95 : 0.9;
            if (a.in.size() > 9) s.method = methodOf(a.in[9]);  // card 77J
            // One live solver per node (and per branch, when Goals has several).
            ph::Live& live = ph::live(ph::liveKey(a.node.id, a.item));
            // The same goals as the last frame (only this node was marked to step again): keep going as it is.
            const bool same = goals.size() == live.solver.goals().size() && std::equal(goals.begin(), goals.end(), live.solver.goals().begin());
            if (same) live.solver.settings() = s;
            else {
                ph::Solver next;
                next.setup(std::move(goals), s, &live.solver);
                live.solver = std::move(next);
            }
            live.playing = yes(a.in[4]);
            if (live.playing && !live.solver.atRest()) live.solver.run(int(std::clamp<long long>(integerOf(a.in[6]), 1, 10000)));
            if (live.solver.diverged()) {  // card N-A
                live.playing = false;
                error = tr("The solver diverged after %1 iterations: the points flew off (a pressure, load or strength too large for the "
                           "others). Lower it, or raise the strengths that hold the shape; Reset starts again.",
                           live.solver.iterations());
                return false;
            }
            if (!same) warnLoneAnchors(a, live.solver);
            solverOutputs(a, live.solver, perInput, live.solver.atRest() ? "rest" : live.playing ? "playing" : "paused");
            return true;
        };
        describe("phys.live", QT_TRANSLATE_NOOP("DNURBS", "Steps the goals a little each frame while Play is on, so you watch them move; Reset starts again"));
        ks.push_back(std::move(k));
    }
    return ks;
}

const bool added = addKindSource([] { return physicsKinds(); });

}  // namespace

const std::vector<std::string>& physicsGoalWords();  // card 72D: KindsPhysicsGoals.cpp

// The words the Physics nodes' names, ports and category use (for tools/i18n; the editor translates each).
const std::vector<std::string>& physicsWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Physics"),     QT_TRANSLATE_NOOP("DNURBS", "Anchor"),        QT_TRANSLATE_NOOP("DNURBS", "Anchor XYZ"),
        QT_TRANSLATE_NOOP("DNURBS", "Load"),        QT_TRANSLATE_NOOP("DNURBS", "Ground"),        QT_TRANSLATE_NOOP("DNURBS", "Length"),
        QT_TRANSLATE_NOOP("DNURBS", "Equal Length"), QT_TRANSLATE_NOOP("DNURBS", "Angle"),        QT_TRANSLATE_NOOP("DNURBS", "Rod"),
        QT_TRANSLATE_NOOP("DNURBS", "Hinge"),       QT_TRANSLATE_NOOP("DNURBS", "Planarize"),     QT_TRANSLATE_NOOP("DNURBS", "Smooth"),
        QT_TRANSLATE_NOOP("DNURBS", "Soap Film"),   QT_TRANSLATE_NOOP("DNURBS", "Pressure"),      QT_TRANSLATE_NOOP("DNURBS", "Volume"),
        QT_TRANSLATE_NOOP("DNURBS", "Co-planar"),   QT_TRANSLATE_NOOP("DNURBS", "Co-linear"),     QT_TRANSLATE_NOOP("DNURBS", "Co-circular"),
        QT_TRANSLATE_NOOP("DNURBS", "On Curve"),    QT_TRANSLATE_NOOP("DNURBS", "On Plane"),      QT_TRANSLATE_NOOP("DNURBS", "On Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Sphere Collide"), QT_TRANSLATE_NOOP("DNURBS", "Mesh Springs"), QT_TRANSLATE_NOOP("DNURBS", "Show"),
        QT_TRANSLATE_NOOP("DNURBS", "Solver"),      QT_TRANSLATE_NOOP("DNURBS", "Live Solver"),   QT_TRANSLATE_NOOP("DNURBS", "Goal"),
        QT_TRANSLATE_NOOP("DNURBS", "Goals"),       QT_TRANSLATE_NOOP("DNURBS", "Goals 2"),       QT_TRANSLATE_NOOP("DNURBS", "Goals 3"),
        QT_TRANSLATE_NOOP("DNURBS", "Goals 4"),       QT_TRANSLATE_NOOP("DNURBS", "Target"),        QT_TRANSLATE_NOOP("DNURBS", "Strength"),
        QT_TRANSLATE_NOOP("DNURBS", "Hard"),        QT_TRANSLATE_NOOP("DNURBS", "Force"),         QT_TRANSLATE_NOOP("DNURBS", "Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Line"),        QT_TRANSLATE_NOOP("DNURBS", "Lines"),         QT_TRANSLATE_NOOP("DNURBS", "Rest"),
        QT_TRANSLATE_NOOP("DNURBS", "Min"),         QT_TRANSLATE_NOOP("DNURBS", "Max"),           QT_TRANSLATE_NOOP("DNURBS", "Line A"),
        QT_TRANSLATE_NOOP("DNURBS", "Line B"),      QT_TRANSLATE_NOOP("DNURBS", "Polyline"),      QT_TRANSLATE_NOOP("DNURBS", "Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve"),       QT_TRANSLATE_NOOP("DNURBS", "Radius"),        QT_TRANSLATE_NOOP("DNURBS", "Factor"),
        QT_TRANSLATE_NOOP("DNURBS", "Naked"),       QT_TRANSLATE_NOOP("DNURBS", "Corners"),       QT_TRANSLATE_NOOP("DNURBS", "Geometry"),
        QT_TRANSLATE_NOOP("DNURBS", "Iterations"),  QT_TRANSLATE_NOOP("DNURBS", "Threshold"),     QT_TRANSLATE_NOOP("DNURBS", "Momentum"),
        QT_TRANSLATE_NOOP("DNURBS", "Method"),      QT_TRANSLATE_NOOP("DNURBS", "Average"),       QT_TRANSLATE_NOOP("DNURBS", "Gauss-Seidel"),
        QT_TRANSLATE_NOOP("DNURBS", "Tolerance"),   QT_TRANSLATE_NOOP("DNURBS", "Energy"),        QT_TRANSLATE_NOOP("DNURBS", "Play"),
        QT_TRANSLATE_NOOP("DNURBS", "Bouncy"),      QT_TRANSLATE_NOOP("DNURBS", "Steps"),         QT_TRANSLATE_NOOP("DNURBS", "Point"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane"),       QT_TRANSLATE_NOOP("DNURBS", "X"),             QT_TRANSLATE_NOOP("DNURBS", "Y"),
        QT_TRANSLATE_NOOP("DNURBS", "Z"),           QT_TRANSLATE_NOOP("DNURBS", "A"),             QT_TRANSLATE_NOOP("DNURBS", "B"),
        QT_TRANSLATE_NOOP("DNURBS", "C"),           QT_TRANSLATE_NOOP("DNURBS", "D"),
        QT_TRANSLATE_NOOP("DNURBS", "Wind"),        QT_TRANSLATE_NOOP("DNURBS", "Converged"),     QT_TRANSLATE_NOOP("DNURBS", "Radians"),
        QT_TRANSLATE_NOOP("DNURBS", "Residuals"),   QT_TRANSLATE_NOOP("DNURBS", "Stopped By"),    QT_TRANSLATE_NOOP("DNURBS", "Max Seconds"),
    };
    // Card 72D: and the goal library's (KindsPhysicsGoals.cpp).
    static const std::vector<std::string> all = [] {
        std::vector<std::string> x = w;
        x.insert(x.end(), physicsGoalWords().begin(), physicsGoalWords().end());
        return x;
    }();
    return all;
}

}  // namespace dn::nodes::kindlib
