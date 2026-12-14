// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72D (docs/commands/batch72_node_ecosystem.md, 72D 物理目标库): the goal nodes added to the Physics category. The
// goals are in PhysicsGoals.h; this file only reads the inputs and hands the goals on. Added with addKindSource.
#include <algorithm>
#include <cmath>

#include "core/MoreIntersect.h"
#include "core/SubD.h"
#include "core/Tr.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/PhysicsGoals.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace ph = dn::nodes::physics;

Value goalValue(ph::GoalPtr g) { return geometry(new ph::GoalObject(std::move(g))); }

std::shared_ptr<const ON_Geometry> sharedOf(const Data& d)
{
    if (d.empty()) return nullptr;
    const auto* g = d[0].asGeometry();
    return g ? *g : nullptr;
}

std::shared_ptr<const ON_Mesh> meshIn(const Data& d, std::string& error)
{
    auto g = sharedOf(d);
    std::shared_ptr<const ON_Mesh> m = g ? dn::meshOfObject(g) : nullptr;
    if (!m || m->m_F.Count() == 0) error = tr("Mesh takes a mesh.");
    return m;
}

bool lineIn(const Data& d, ON_Line& line)
{
    const ON_Curve* c = curveOf(d);
    if (!c) return false;
    line = ON_Line(c->PointAtStart(), c->PointAtEnd());
    return true;
}

std::vector<ON_3dPoint> pointsOfValue(const Value& v)
{
    if (const ON_3dPoint* p = v.asPoint()) return {*p};
    if (const ON_Geometry* g = geometryOf(v)) return ph::pointsOf(*g);
    return {};
}

std::vector<ON_3dPoint> pointsIn(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d) {
        const auto ps = pointsOfValue(v);
        out.insert(out.end(), ps.begin(), ps.end());
    }
    return out;
}

double degrees(const Data& d, double fallback) { return d.empty() ? fallback : number(d) * ON_PI / 180.0; }

NodeKind goalKind(const char* key, const char* name, bool many = false)
{
    NodeKind k = kind(key, name, "Physics");
    k.outputs = {out(many ? "Goals" : "Goal", Type::Geometry)};
    return k;
}

bool emit(RunArgs& a, ph::GoalPtr g, std::string& error, const std::string& why)
{
    if (!g) {
        error = why;
        return false;
    }
    a.out[0].push_back(goalValue(std::move(g)));
    return true;
}

bool emitAll(RunArgs& a, const std::vector<ph::GoalPtr>& gs, std::string& error, const std::string& why)
{
    if (gs.empty()) {
        error = why;
        return false;
    }
    for (const auto& g : gs) a.out[0].push_back(goalValue(g));
    return true;
}

// A solid to collide with: a sphere exactly, other surfaces and polysurfaces by their mesh, meshes and SubD as they are.
ph::BodyPtr bodyOf(const Data& d, double tol)
{
    auto g = sharedOf(d);
    if (!g) return nullptr;
    if (auto m = dn::meshOfObject(g)) return ph::meshBody(m);
    std::shared_ptr<const ON_Brep> keep;
    const ON_Brep* b = brepOf(d, keep);
    if (!b) return nullptr;
    if (b->m_F.Count() == 1) {
        ON_Sphere s;
        if (const ON_Surface* srf = b->m_F[0].SurfaceOf(); srf && srf->IsSphere(&s, std::max(tol, 1e-9))) return ph::sphereBody(s.Center(), s.Radius());
    }
    std::unique_ptr<ON_Mesh> m = dn::meshOfBrep(*b, tol);
    return m ? ph::meshBody(std::shared_ptr<const ON_Mesh>(std::move(m))) : nullptr;
}

ON_Color heat(double t)
{
    // 0 green, 0.5 yellow, 1 red.
    t = std::clamp(t, 0.0, 1.0);
    return t < 0.5 ? ON_Color(int(60 + 390 * t), 190, 80) : ON_Color(255, int(190 - 300 * (t - 0.5)), int(80 - 100 * (t - 0.5)));
}

void describe(const char* key, const char* text) { addKindDescription(key, text); }

std::vector<NodeKind> goalKinds()
{
    std::vector<NodeKind> ks;
    // ---- lengths and angles
    {
        NodeKind k = goalKind("phys.length.snap", "Length Snap");
        k.inputs = {in("Line", Type::Geometry), whole("Values", Type::Number), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line l;
            if (!lineIn(a.in[0], l)) {
                error = tr("Line takes a line or a curve (its two ends).");
                return false;
            }
            std::vector<double> v;
            for (const Value& x : a.in[1])
                if (const auto c = convert(x, Type::Number); c && c->asNumber()) v.push_back(*c->asNumber());
            return emit(a, ph::lengthSnap(l, v, number(a.in[2])), error, tr("Values takes lengths of 0 or more."));
        };
        describe("phys.length.snap", QT_TRANSLATE_NOOP("DNURBS", "A spring whose rest length is the nearest of a set of Values (rods cut to a few stock lengths)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.angle.clamp", "Angle Clamp");
        k.inputs = {in("Line A", Type::Geometry), in("Line B", Type::Geometry), in("Min", Type::Number, num(0)), in("Max", Type::Number, num(180)),
                    in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line la, lb;
            if (!lineIn(a.in[0], la) || !lineIn(a.in[1], lb)) {
                error = tr("Line A and Line B take lines.");
                return false;
            }
            return emit(a, ph::angleClamp(la, lb, degrees(a.in[2], 0), degrees(a.in[3], ON_PI), number(a.in[4])), error, "");
        };
        describe("phys.angle.clamp", QT_TRANSLATE_NOOP("DNURBS", "Two lines whose angle (degrees) is kept between Min and Max; it acts only outside them"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.g2", "G2 Joint", true);
        k.inputs = {in("Curve A", Type::Geometry), in("Curve B", Type::Geometry), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = curveOf(a.in[0]);
            const ON_Curve* cb = curveOf(a.in[1]);
            std::vector<ON_3dPoint> pa = ca ? ph::pointsOf(*ca) : std::vector<ON_3dPoint>{}, pb = cb ? ph::pointsOf(*cb) : std::vector<ON_3dPoint>{};
            if (pa.size() < 3 || pb.size() < 3) {
                error = tr("Curve A and Curve B take polylines or curves of three points (control points) or more.");
                return false;
            }
            // The ends that meet: A's end at B's start, turning either round as needed.
            double best = ON_DBL_MAX;
            int how = 0;
            for (int h = 0; h < 4; ++h) {
                const ON_3dPoint ea = (h & 1) ? pa.front() : pa.back(), eb = (h & 2) ? pb.back() : pb.front();
                if (const double d = ea.DistanceTo(eb); d < best) best = d, how = h;
            }
            if (how & 1) std::reverse(pa.begin(), pa.end());
            if (how & 2) std::reverse(pb.begin(), pb.end());
            const double tol = tolerance(a.ctx);
            if (best > std::max(tol, 1e-9)) {
                error = tr("Curve A and Curve B do not meet (their nearest ends are %1 apart).", std::to_string(best));
                return false;
            }
            int degree = 0;
            if (const auto* n = ON_NurbsCurve::Cast(ca)) degree = n->Degree();
            else if (!ON_PolylineCurve::Cast(ca) && !ON_LineCurve::Cast(ca)) degree = ca->Degree();
            const size_t n = pa.size();
            return emitAll(a, ph::g2({pa[n - 3], pa[n - 2], pa[n - 1], pb[1], pb[2]}, degree, number(a.in[2])), error, "");
        };
        describe("phys.g2", QT_TRANSLATE_NOOP("DNURBS", "Where two polylines (or curves, by their control points) meet: the same tangent, osculating plane and curvature on both sides"));
        ks.push_back(std::move(k));
    }
    // ---- shapes of point sets
    {
        NodeKind k = goalKind("phys.align", "Align Faces");
        k.inputs = {whole("Points A", Type::Geometry), whole("Points B", Type::Geometry), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            return emit(a, ph::alignFaces(pointsIn(a.in[0]), pointsIn(a.in[1]), number(a.in[2])), error,
                        tr("Points A and Points B take three points (a face) or more each."));
        };
        describe("phys.align", QT_TRANSLATE_NOOP("DNURBS", "Two faces (point sets) that want to be flat and parallel"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.concentric", "Concentric");
        k.inputs = {whole("Curves", Type::Geometry), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::vector<ON_3dPoint>> sets;
            for (const Value& v : a.in[0]) sets.push_back(pointsOfValue(v));
            return emit(a, ph::concentric(sets, number(a.in[1])), error, tr("Curves takes two circles (closed polylines of three points or more) or more."));
        };
        describe("phys.concentric", QT_TRANSLATE_NOOP("DNURBS", "Circles (closed polylines) that want one centre, each staying round"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.rigid", "Rigid Body");
        k.inputs = {in("Shape", Type::Geometry), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            auto g = sharedOf(a.in[0]);
            const auto pts = pointsIn(a.in[0]);
            return emit(a, ph::rigid(pts, number(a.in[1]), g && !a.in[0].empty() && !a.in[0][0].asPoint() ? g : nullptr), error,
                        tr("Shape takes a mesh, a polyline or points (two or more)."));
        };
        describe("phys.rigid", QT_TRANSLATE_NOOP("DNURBS", "A shape whose points move as one rigid piece: it keeps its shape and only moves and turns"));
        ks.push_back(std::move(k));
    }
    // ---- onto
    {
        NodeKind k = goalKind("phys.onsurface", "On Surface");
        k.inputs = {in("Point", Type::Point), in("Surface", Type::Geometry), in("Strength", Type::Number, num(1)), in("Hard", Type::Boolean, boolean(false))};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[1], keep);
            const ON_Surface* s = b && b->m_F.Count() ? b->m_F[0].SurfaceOf() : nullptr;
            if (!s) {
                error = tr("Surface takes a surface.");
                return false;
            }
            std::shared_ptr<const ON_Surface> srf(s->DuplicateSurface());
            return emit(a, ph::onSurface(pointOf(a.in[0]), srf, number(a.in[2]), yes(a.in[3])), error, "");
        };
        describe("phys.onsurface", QT_TRANSLATE_NOOP("DNURBS", "A point that wants to be on a surface (it may slide over it)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.snap", "Snap to Points");
        k.inputs = {in("Point", Type::Point), whole("Targets", Type::Point), in("Radius", Type::Number, num(0)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            return emit(a, ph::snapToPoints(pointOf(a.in[0]), pointsIn(a.in[1]), number(a.in[2]), number(a.in[3])), error, tr("Targets takes points."));
        };
        describe("phys.snap", QT_TRANSLATE_NOOP("DNURBS", "A point pulled to the nearest of the Targets (within Radius; 0: any distance)"));
        ks.push_back(std::move(k));
    }
    // ---- collisions
    {
        NodeKind k = goalKind("phys.collide.plane", "Planar Collide");
        k.inputs = {whole("Points", Type::Geometry), in("Radius", Type::Number, num(0.5)), in("Plane", Type::Plane, plane(ON_Plane::World_xy)),
                    in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            return emit(a, ph::collidePlanar(pointsIn(a.in[0]), number(a.in[1]), planeOf(a.in[2]), number(a.in[3])), error, tr("Points takes points, a mesh or a curve."));
        };
        describe("phys.collide.plane", QT_TRANSLATE_NOOP("DNURBS", "Discs of a radius round points, kept in a plane and pushed apart where they overlap (circle packing)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.collide.curve", "Curve Collide");
        k.inputs = {whole("Points", Type::Geometry), in("Curve", Type::Geometry), in("Radius", Type::Number, num(0.5)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            auto g = sharedOf(a.in[1]);
            const ON_Curve* c = ON_Curve::Cast(g.get());
            if (!c) {
                error = tr("Curve takes a curve.");
                return false;
            }
            return emit(a, ph::collideCurve(pointsIn(a.in[0]), std::shared_ptr<const ON_Curve>(g, c), number(a.in[2]), number(a.in[3])), error,
                        tr("Points takes points, a mesh or a curve."));
        };
        describe("phys.collide.curve", QT_TRANSLATE_NOOP("DNURBS", "Points kept at least Radius away from a curve"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.collide.solid", "Solid Collide");
        k.inputs = {whole("Points", Type::Geometry), in("Solid", Type::Geometry), in("Gap", Type::Number, num(0)), in("Strength", Type::Number, num(10))};
        k.run = [](RunArgs& a, std::string& error) {
            auto body = bodyOf(a.in[1], tolerance(a.ctx));
            if (!body) {
                error = tr("Solid takes a closed mesh, polysurface, SubD or sphere.");
                return false;
            }
            return emit(a, ph::collideBody(pointsIn(a.in[0]), body, number(a.in[2]), number(a.in[3])), error, tr("Points takes points, a mesh or a curve."));
        };
        describe("phys.collide.solid", QT_TRANSLATE_NOOP("DNURBS", "Points kept outside a solid (a sphere exactly; meshes, polysurfaces and SubD by their faces), Gap off its surface"));
        ks.push_back(std::move(k));
    }
    // ---- mesh goals
    struct MeshKind {
        const char* key;
        const char* name;
        const char* text;
        std::vector<ph::GoalPtr> (*make)(std::shared_ptr<const ON_Mesh>, double);
    };
    for (const MeshKind& mk :
         {MeshKind{"phys.developable", "Developable", QT_TRANSLATE_NOOP("DNURBS", "Each inner vertex of a mesh wants its angles to add up to 360 degrees, so the mesh unrolls flat without stretching (bent from sheet)"), &ph::meshDevelopable},
          MeshKind{"phys.conical", "Conical", QT_TRANSLATE_NOOP("DNURBS", "At each inner vertex of four quads the alternate angles add up the same (a conical mesh; with Planarize the panels offset cleanly)"), &ph::meshConical},
          MeshKind{"phys.isothermal", "Isothermal", QT_TRANSLATE_NOOP("DNURBS", "Each quad of a mesh wants to be a square of its own size (an even, conformal grid)"), &ph::meshIsothermal}}) {
        NodeKind k = goalKind(mk.key, mk.name, true);
        k.inputs = {in("Mesh", Type::Geometry), in("Strength", Type::Number, num(1))};
        auto make = mk.make;
        k.run = [make](RunArgs& a, std::string& error) {
            auto m = meshIn(a.in[0], error);
            if (!m) return false;
            return emitAll(a, make(m, number(a.in[1])), error, tr("The mesh has no inner vertex or quad this goal works on."));
        };
        describe(mk.key, mk.text);
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.nofold", "No Fold", true);
        k.inputs = {in("Mesh", Type::Geometry), in("Max Fold", Type::Number, num(150)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = meshIn(a.in[0], error);
            if (!m) return false;
            return emitAll(a, ph::meshNoFold(m, degrees(a.in[1], ON_PI * 150 / 180), number(a.in[2])), error, tr("The mesh has no inner edge."));
        };
        describe("phys.nofold", QT_TRANSLATE_NOOP("DNURBS", "Across each inner edge of a mesh the faces fold at most Max Fold degrees, so they never fold over each other"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.hinges", "Mesh Hinges", true);
        k.inputs = {in("Mesh", Type::Geometry), maybe(whole("Edges", Type::Geometry)), maybe(whole("Angles", Type::Number)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = meshIn(a.in[0], error);
            if (!m) return false;
            std::vector<ON_Line> edges;
            for (const Value& v : a.in[1]) {
                ON_Line l;
                if (lineIn({v}, l)) edges.push_back(l);
            }
            std::vector<double> angles;
            for (const Value& v : a.in[2])
                if (const auto c = convert(v, Type::Number); c && c->asNumber()) angles.push_back(*c->asNumber() * ON_PI / 180);
            if (angles.size() > 1 && angles.size() != edges.size()) {
                error = tr("Angles takes one angle, or one per edge in Edges.");
                return false;
            }
            return emitAll(a, ph::meshHinges(m, edges, angles, number(a.in[3]), tolerance(a.ctx)), error, tr("No inner edge of the mesh is along Edges."));
        };
        describe("phys.hinges", QT_TRANSLATE_NOOP("DNURBS", "A hinge on every inner edge of a mesh (or those along Edges): the fold wants Angles in degrees (+ one way, - the other; empty: as it is). Bending stiffness, or creases folding a plate"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = goalKind("phys.area", "Polygon Area");
        k.inputs = {in("Polygon", Type::Geometry), maybe(in("Target Area", Type::Number)), in("Strength", Type::Number, num(1))};
        k.run = [](RunArgs& a, std::string& error) {
            const auto pts = pointsIn(a.in[0]);
            return emit(a, ph::polygonArea(pts, a.in[1].empty() ? -1 : std::max(number(a.in[1]), 0.0), number(a.in[2])), error,
                        tr("Polygon takes a closed polyline of three points or more."));
        };
        describe("phys.area", QT_TRANSLATE_NOOP("DNURBS", "A closed polyline that wants an area (empty: the one it has now)"));
        ks.push_back(std::move(k));
    }
    // ---- measuring a mesh
    {
        NodeKind k = kind("phys.mesh.check", "Mesh Check", "Physics");
        k.inputs = {in("Mesh", Type::Geometry), in("Tolerance", Type::Number, num(0))};
        k.outputs = {out("Planarity", Type::Number), out("Worst Planarity", Type::Number), out("Angle Defect", Type::Number), out("Worst Defect", Type::Number),
                     out("Coloured Faces", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto m = meshIn(a.in[0], error);
            if (!m) return false;
            const double tol = number(a.in[1]) > 0 ? number(a.in[1]) : 0.001 * m->BoundingBox().Diagonal().Length();
            const auto plan = ph::facePlanarity(*m);
            double worst = 0;
            for (double d : plan) a.out[0].push_back(Value::number(d)), worst = std::max(worst, d);
            a.out[1].push_back(Value::number(worst));
            double wd = 0;
            for (double d : ph::angleDefects(*m)) a.out[2].push_back(Value::number(d * 180 / ON_PI)), wd = std::max(wd, std::fabs(d) * 180 / ON_PI);
            a.out[3].push_back(Value::number(wd));
            // Each face its own mesh, coloured: green within Tolerance of flat, yellow at 5 times, red from 10 times.
            for (int f = 0; f < m->m_F.Count(); ++f) {
                auto face = std::make_unique<ON_Mesh>();
                const ON_MeshFace& F = m->m_F[f];
                const int n = F.IsQuad() ? 4 : 3;
                for (int i = 0; i < n; ++i) face->SetVertex(i, m->Vertex(F.vi[i]));
                if (n == 4) face->SetQuad(0, 0, 1, 2, 3);
                else face->SetTriangle(0, 0, 1, 2);
                face->ComputeFaceNormals();
                face->ComputeVertexNormals();
                const double t = plan[size_t(f)] <= tol ? 0 : std::min(1.0, plan[size_t(f)] / (10 * tol));
                display::setColour(*face, heat(t));
                a.out[4].push_back(geometry(std::move(face)));
            }
            return true;
        };
        describe("phys.mesh.check", QT_TRANSLATE_NOOP("DNURBS", "How far a mesh is from flat panels and from developable: each face's corners' distance from their plane, each inner vertex's angle defect in degrees, and the faces coloured green (flat within Tolerance) to red (10 times it)"));
        ks.push_back(std::move(k));
    }
    return ks;
}

const bool added = addKindSource([] { return goalKinds(); });

}  // namespace

// The words the 72D goal nodes' names and ports use (for tools/i18n; the editor translates each).
const std::vector<std::string>& physicsGoalWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Length Snap"),   QT_TRANSLATE_NOOP("DNURBS", "Angle Clamp"),    QT_TRANSLATE_NOOP("DNURBS", "G2 Joint"),
        QT_TRANSLATE_NOOP("DNURBS", "Align Faces"),   QT_TRANSLATE_NOOP("DNURBS", "Concentric"),     QT_TRANSLATE_NOOP("DNURBS", "Rigid Body"),
        QT_TRANSLATE_NOOP("DNURBS", "On Surface"),    QT_TRANSLATE_NOOP("DNURBS", "Snap to Points"), QT_TRANSLATE_NOOP("DNURBS", "Planar Collide"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Collide"), QT_TRANSLATE_NOOP("DNURBS", "Solid Collide"),  QT_TRANSLATE_NOOP("DNURBS", "Developable"),
        QT_TRANSLATE_NOOP("DNURBS", "Conical"),       QT_TRANSLATE_NOOP("DNURBS", "Isothermal"),     QT_TRANSLATE_NOOP("DNURBS", "No Fold"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh Hinges"),   QT_TRANSLATE_NOOP("DNURBS", "Polygon Area"),   QT_TRANSLATE_NOOP("DNURBS", "Mesh Check"),
        QT_TRANSLATE_NOOP("DNURBS", "Values"),        QT_TRANSLATE_NOOP("DNURBS", "Curve A"),        QT_TRANSLATE_NOOP("DNURBS", "Curve B"),
        QT_TRANSLATE_NOOP("DNURBS", "Points A"),      QT_TRANSLATE_NOOP("DNURBS", "Points B"),       QT_TRANSLATE_NOOP("DNURBS", "Curves"),
        QT_TRANSLATE_NOOP("DNURBS", "Shape"),         QT_TRANSLATE_NOOP("DNURBS", "Surface"),        QT_TRANSLATE_NOOP("DNURBS", "Targets"),
        QT_TRANSLATE_NOOP("DNURBS", "Solid"),         QT_TRANSLATE_NOOP("DNURBS", "Gap"),         QT_TRANSLATE_NOOP("DNURBS", "Max Fold"),
        QT_TRANSLATE_NOOP("DNURBS", "Edges"),         QT_TRANSLATE_NOOP("DNURBS", "Angles"),         QT_TRANSLATE_NOOP("DNURBS", "Polygon"),
        QT_TRANSLATE_NOOP("DNURBS", "Target Area"),          QT_TRANSLATE_NOOP("DNURBS", "Planarity"),      QT_TRANSLATE_NOOP("DNURBS", "Worst Planarity"),
        QT_TRANSLATE_NOOP("DNURBS", "Angle Defect"),  QT_TRANSLATE_NOOP("DNURBS", "Worst Defect"),   QT_TRANSLATE_NOOP("DNURBS", "Coloured Faces"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
